#include "panel_service.h"
#include "display.h"
#include "panel_logs.h"
#include "panel_network.h"
#include "panel_ota.h"
#include "panel_protocol.h"
#include "panel_storage.h"
#include "ui.h"

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"
#include <cstdio>
#include <cstring>

namespace {
const char *tag = "panel_svc";
constexpr int64_t poll_interval_us = 5000000;
constexpr size_t response_capacity = 32768;

enum class CommandType : uint8_t {
    ScanWifi,
    SubmitWifi,
    SubmitLogin,
    ChooseProfile,
    WizardBack,
    Action,
    ActionRgb,
    RoomAction,
    RoomActionRgb,
    FetchRooms,
    FetchRoomDetail,
    FetchSecurity,
    AlarmCommand,
    FetchCameras,
    FetchCameraSnap,
    SetRotation,
    SetBrightness,
    SetIdleTimeout,
    SetTimezone,
    SetEnergyPeriod,
    FetchMediaCatalog,
    PlayMedia,
    ToggleRadioFav,
    Refresh,
    CheckOta,
    StartOta,
    ResetSetup,
};

constexpr size_t art_slots_max = 32;
constexpr uint16_t art_dim = 80;
constexpr size_t art_byte_size = static_cast<size_t>(art_dim) * art_dim * 2;

constexpr size_t cam_slots_max = 4;
constexpr uint16_t cam_snap_w = 320;
constexpr uint16_t cam_snap_h = 180;
constexpr size_t cam_snap_bytes = static_cast<size_t>(cam_snap_w) * cam_snap_h * 2;

struct CamSlot {
    char id[129];
    bool ready;
    uint32_t last_used;
    uint8_t pixels[cam_snap_bytes];
};

enum class ArtState : uint8_t { Empty, Queued, Ready, Failed };
struct ArtSlot {
    char key[16];
    ArtState state;
    uint32_t last_used;
    uint8_t pixels[art_byte_size];
};

struct Command {
    CommandType type;
    char arg1[193];
    char arg2[193];
    char arg3[97];
    char arg4[65];
    int value;
    uint8_t rgb[3];
};

SemaphoreHandle_t state_mutex;
QueueHandle_t command_queue;
PanelSnapshot *shared_snapshot_ptr;
PanelSnapshot *scratch_snapshot_ptr;
ArtSlot *art_cache;
CamSlot *cam_cache;
uint32_t cam_use_clock;
uint32_t art_use_clock;
PanelCredentials active_creds{};
char pending_session[97]{};
char active_energy_period[10] = "day";
char *http_buffer;
uint8_t applied_brightness = 100;
bool remote_rot_initialized = false;
int last_remote_rotation = 0;
bool ota_boot_confirmed = false;
char last_failed_ota_sha[65]{};
uint8_t last_reported_ota_pct = 0;

#define shared_snapshot (*shared_snapshot_ptr)
#define scratch_snapshot (*scratch_snapshot_ptr)

/** Copy a bounded C-string into a fixed-size character array. */
template <size_t Size>
void copy_str(char (&dst)[Size], const char *src) {
    if (!src) {
        dst[0] = '\0';
        return;
    }
    const size_t len = strnlen(src, Size - 1);
    std::memcpy(dst, src, len);
    dst[len] = '\0';
}

/** Send live OTA status/progress back to Home Assistant so the HA Sidebar shows progress. */
void report_ota_status_to_ha(const char *status, uint8_t progress, const char *message) {
    if (!active_creds.origin[0] || !active_creds.token[0] || !panel_wifi_is_connected()) return;
    cJSON *body = cJSON_CreateObject();
    if (!body) return;
    cJSON_AddStringToObject(body, "entity_id", "ota");
    cJSON_AddStringToObject(body, "action", "ota_status");
    cJSON_AddStringToObject(body, "status", status ? status : "downloading");
    cJSON_AddNumberToObject(body, "progress", progress);
    if (message && message[0]) cJSON_AddStringToObject(body, "message", message);
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!json) return;
    panel_http_request(active_creds.origin, "/api/home_control_center/action",
                       json, active_creds.token, http_buffer, response_capacity,
                       active_creds.verify_tls);
    cJSON_free(json);
}

/** Progress callback invoked by panel_ota_perform() during streaming download. */
void on_ota_progress(const char *status, uint8_t progress_pct, const char *message) {
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.ota_active = true;
    shared_snapshot.ota_progress = progress_pct;
    if (message && message[0]) copy_str(shared_snapshot.ota_message, message);
    // Intentionally do NOT bump revision on every tick: ui_timer() updates the OTA bar in-place
    // so LVGL never clears/flashes the MIPI-DSI framebuffer blue during flash erase/write!
    xSemaphoreGive(state_mutex);

    const bool milestone =
        std::strcmp(status, "verifying") == 0 ||
        std::strcmp(status, "rebooting") == 0 ||
        progress_pct == 1 ||
        progress_pct >= last_reported_ota_pct + 20;
    if (milestone) {
        last_reported_ota_pct = progress_pct;
        report_ota_status_to_ha(status, progress_pct, message);
    }
}

/** Execute a queued OTA update directive safely with SHA-256 verification and automatic rollback on bad boot. */
void run_ota_directive(const PanelOtaDirective &ota) {
    if (!ota.pending || !ota.sha256[0] || !ota.url[0]) return;
    if (std::strcmp(ota.sha256, last_failed_ota_sha) == 0) return;

    ESP_LOGI(tag, "event=ota_start version=%s size=%zu sha256=%.12s",
             ota.version, ota.size, ota.sha256);
    last_reported_ota_pct = 0;
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.ota_active = true;
    shared_snapshot.ota_progress = 0;
    copy_str(shared_snapshot.ota_version, ota.version);
    copy_str(shared_snapshot.ota_message, "Firmware-update voorbereiden...");
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);

    char err_msg[129]{};
    const bool ok = panel_ota_perform(active_creds.origin, ota.url, active_creds.token,
                                      active_creds.verify_tls, ota.sha256, ota.size,
                                      on_ota_progress, err_msg, sizeof(err_msg));
    if (ok) {
        vTaskDelay(pdMS_TO_TICKS(600));
        esp_restart();
        return;
    }

    ESP_LOGE(tag, "event=ota_failed version=%s err=%s", ota.version, err_msg);
    copy_str(last_failed_ota_sha, ota.sha256);
    report_ota_status_to_ha("failed", 0, err_msg[0] ? err_msg : "OTA-update mislukt.");
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.ota_active = false;
    shared_snapshot.ota_progress = 0;
    copy_str(shared_snapshot.ota_message, err_msg);
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
}

/** Check whether a parsed dashboard matches the currently published snapshot. */
bool dashboard_matches(const PanelSnapshot &current, const PanelSnapshot &parsed, bool wifi_up) {
    if (current.stale || current.wifi_connected != wifi_up ||
        current.has_media_player != parsed.has_media_player ||
        current.entity_count != parsed.entity_count ||
        current.brightness_pct != parsed.brightness_pct ||
        current.idle_timeout_s != parsed.idle_timeout_s ||
        std::strcmp(current.timezone, parsed.timezone) != 0 ||
        std::memcmp(&current.ambient, &parsed.ambient, sizeof(PanelAmbientContext)) != 0 ||
        current.ota_update_available != parsed.ota_update_available ||
        std::strcmp(current.ota_latest_version, parsed.ota_latest_version) != 0) {
        return false;
    }
    if (std::strcmp(current.display_name, parsed.display_name) != 0 ||
        std::strcmp(current.area, parsed.area) != 0) {
        return false;
    }
    if (current.has_media_player &&
        std::memcmp(&current.media_player, &parsed.media_player, sizeof(PanelMediaPlayer)) != 0) {
        return false;
    }
    for (size_t i = 0; i < current.entity_count; ++i) {
        if (current.groups[i] != parsed.groups[i] ||
            std::memcmp(&current.entities[i], &parsed.entities[i], sizeof(PanelEntity)) != 0) {
            return false;
        }
    }
    if (std::memcmp(&current.energy, &parsed.energy, sizeof(PanelEnergy)) != 0) {
        return false;
    }
    if (current.has_active_media != parsed.has_active_media ||
        current.media_player_count != parsed.media_player_count ||
        current.spotify_ready != parsed.spotify_ready ||
        std::strcmp(current.spotify_message, parsed.spotify_message) != 0) {
        return false;
    }
    if (current.has_active_media &&
        std::memcmp(&current.active_media, &parsed.active_media, sizeof(PanelMediaPlayer)) != 0) {
        return false;
    }
    for (size_t i = 0; i < current.media_player_count; ++i) {
        if (std::memcmp(&current.media_players[i], &parsed.media_players[i], sizeof(PanelMediaPlayer)) != 0) {
            return false;
        }
    }
    return true;
}

/** Update wizard stage and user-facing message atomically. */
void set_stage(PanelStage stage, const char *message) {
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.stage = stage;
    copy_str(shared_snapshot.message, message);
    copy_str(shared_snapshot.origin, active_creds.origin);
    copy_str(shared_snapshot.wifi_ssid, active_creds.ssid);
    shared_snapshot.wifi_connected = panel_wifi_is_connected();
    shared_snapshot.verify_tls = active_creds.verify_tls;
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
}

/** Commit a refreshed dashboard snapshot in-place (never allocating PanelSnapshot on the stack). */
void apply_dashboard(const PanelSnapshot &parsed, bool force_ready) {
    const bool wifi_up = panel_wifi_is_connected();
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    const bool changed = force_ready || shared_snapshot.stage != PanelStage::Ready ||
                         !dashboard_matches(shared_snapshot, parsed, wifi_up);
    shared_snapshot.stage = PanelStage::Ready;
    shared_snapshot.stale = false;
    shared_snapshot.wifi_connected = wifi_up;
    copy_str(shared_snapshot.origin, active_creds.origin);
    copy_str(shared_snapshot.wifi_ssid, active_creds.ssid);
    copy_str(shared_snapshot.display_name, parsed.display_name);
    copy_str(shared_snapshot.area, parsed.area);
    shared_snapshot.has_media_player = parsed.has_media_player;
    shared_snapshot.media_player = parsed.media_player;
    shared_snapshot.has_active_media = parsed.has_active_media;
    shared_snapshot.active_media = parsed.active_media;
    shared_snapshot.media_player_count = parsed.media_player_count;
    for (size_t i = 0; i < parsed.media_player_count && i < 16; ++i) {
        shared_snapshot.media_players[i] = parsed.media_players[i];
    }
    shared_snapshot.spotify_ready = parsed.spotify_ready;
    copy_str(shared_snapshot.spotify_message, parsed.spotify_message);
    shared_snapshot.entity_count = parsed.entity_count;
    for (size_t i = 0; i < parsed.entity_count && i < 72; ++i) {
        shared_snapshot.entities[i] = parsed.entities[i];
        shared_snapshot.groups[i] = parsed.groups[i];
    }
    shared_snapshot.energy = parsed.energy;
    shared_snapshot.ambient = parsed.ambient;
    if (parsed.timezone[0]) copy_str(shared_snapshot.timezone, parsed.timezone);
    copy_str(shared_snapshot.ota_latest_version, parsed.ota_latest_version);
    shared_snapshot.ota_update_available = parsed.ota_update_available;
    bool need_rotation_reboot = false;
    int next_rotation = shared_snapshot.rotation_degrees;
    uint8_t next_brightness = shared_snapshot.brightness_pct;
    if (parsed.has_remote_display) {
        shared_snapshot.has_remote_display = true;
        shared_snapshot.remote_rotation_degrees = parsed.remote_rotation_degrees;
        shared_snapshot.brightness_pct = parsed.brightness_pct;
        shared_snapshot.idle_timeout_s = parsed.idle_timeout_s;
        next_brightness = parsed.brightness_pct;
        // Apply rotation synced from HA Sidebar: reboot when HA explicitly changed rotation
        // OR when HA already differs from local after initial sync.
        if (!remote_rot_initialized) {
            remote_rot_initialized = true;
            last_remote_rotation = parsed.remote_rotation_degrees;
            if (parsed.remote_rotation_degrees != shared_snapshot.rotation_degrees) {
                need_rotation_reboot = true;
                next_rotation = parsed.remote_rotation_degrees;
            }
        } else if (parsed.remote_rotation_degrees != last_remote_rotation) {
            last_remote_rotation = parsed.remote_rotation_degrees;
            if (parsed.remote_rotation_degrees != shared_snapshot.rotation_degrees) {
                need_rotation_reboot = true;
                next_rotation = parsed.remote_rotation_degrees;
            }
        }
    }
    if (changed) {
        ++shared_snapshot.revision;
        ESP_LOGI(tag, "event=dashboard_updated display=%s area=%s entities=%zu media=%d bri=%u idle=%us int=%zu psram=%zu reset=%s",
                 shared_snapshot.display_name, shared_snapshot.area,
                 shared_snapshot.entity_count, shared_snapshot.has_media_player ? 1 : 0,
                 static_cast<unsigned>(shared_snapshot.brightness_pct),
                 static_cast<unsigned>(shared_snapshot.idle_timeout_s),
                 heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 panel_logs_reset_reason());
    }
    xSemaphoreGive(state_mutex);

    if (next_brightness >= 10 && next_brightness <= 100 && next_brightness != applied_brightness) {
        applied_brightness = next_brightness;
        display_set_brightness(next_brightness);
    }
    if (need_rotation_reboot && panel_storage_save_rotation(next_rotation)) {
        ESP_LOGI(tag, "event=remote_rotation_applied degrees=%d rebooting=1", next_rotation);
        vTaskDelay(pdMS_TO_TICKS(150));
        esp_restart();
    }
}

/** Mark the active dashboard stale when Home Assistant or Wi-Fi is temporarily unreachable. */
void mark_stale(const char *message) {
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    const bool changed = !shared_snapshot.stale ||
                         shared_snapshot.wifi_connected != panel_wifi_is_connected() ||
                         std::strcmp(shared_snapshot.message, message) != 0;
    shared_snapshot.stale = true;
    shared_snapshot.wifi_connected = panel_wifi_is_connected();
    copy_str(shared_snapshot.message, message);
    if (changed) ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
}

/** Transition back to HA pairing when a device token is rejected (HTTP 401). */
void handle_revoked_token() {
    ESP_LOGW(tag, "event=token_revoked");
    mbedtls_platform_zeroize(active_creds.token, sizeof(active_creds.token));
    mbedtls_platform_zeroize(pending_session, sizeof(pending_session));
    panel_storage_clear();
    set_stage(PanelStage::HaLogin,
              "Koppeling ingetrokken in Home Assistant. Maak een nieuwe koppelcode aan.");
}

/** Fetch the latest room dashboard from Home Assistant. */
bool fetch_dashboard(bool force_ready) {
    if (!active_creds.origin[0] || !active_creds.token[0]) return false;
    if (!panel_wifi_reconnect()) {
        mark_stale("Geen wifi-verbinding. Opnieuw proberen...");
        return false;
    }
    char path[64];
    std::snprintf(path, sizeof(path), "/api/home_control_center/dashboard?period=%s",
                  active_energy_period[0] ? active_energy_period : "day");
    const int status = panel_http_request(active_creds.origin, path,
                                          nullptr, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    if (status == 401) {
        handle_revoked_token();
        return false;
    }
    if (status != 200) {
        ESP_LOGW(tag, "event=dashboard_fetch_failed http=%d", status);
        mark_stale("Home Assistant niet bereikbaar. Gegevens zijn mogelijk verouderd.");
        return false;
    }
    scratch_snapshot = {};
    if (!panel_parse_dashboard(http_buffer, scratch_snapshot)) {
        ESP_LOGW(tag, "event=dashboard_parse_failed");
        mark_stale("Ongeldig antwoord van Home Assistant.");
        return false;
    }
    apply_dashboard(scratch_snapshot, force_ready);
    if (!ota_boot_confirmed) {
        ota_boot_confirmed = true;
        panel_ota_confirm_valid_boot();
    }
    if (scratch_snapshot.ota.pending) {
        const PanelOtaDirective pending_copy = scratch_snapshot.ota;
        run_ota_directive(pending_copy);
    }
    if (scratch_snapshot.capture_screenshot) {
        uint8_t *jpeg_buf = nullptr;
        size_t jpeg_len = 0;
        int w = 0, h = 0;
        char page_name[32]{};
        if (ui_capture_screenshot_jpeg(&jpeg_buf, &jpeg_len, &w, &h, page_name, sizeof(page_name)) && jpeg_buf && jpeg_len > 0) {
            char shot_route[160];
            std::snprintf(shot_route, sizeof(shot_route),
                          "/api/home_control_center/screenshot?w=%d&h=%d&page=%s",
                          w, h, page_name[0] ? page_name : "unknown");
            const int shot_status = panel_http_post_binary(
                active_creds.origin, shot_route, active_creds.token,
                "image/jpeg", jpeg_buf, jpeg_len, active_creds.verify_tls);
            ESP_LOGI(tag, "event=screenshot_upload status=%d bytes=%zu page=%s", shot_status, jpeg_len, page_name);
            heap_caps_free(jpeg_buf);
        } else {
            ESP_LOGW(tag, "event=screenshot_capture_failed");
        }
    }
    if (scratch_snapshot.upload_logs) {
        static char log_upload_buf[16384];
        const size_t n = panel_logs_copy(log_upload_buf, sizeof(log_upload_buf));
        if (n > 0) {
            char log_route[128];
            std::snprintf(log_route, sizeof(log_route),
                          "/api/home_control_center/logs?reset=%s", panel_logs_reset_reason());
            const int log_status = panel_http_post_binary(
                active_creds.origin, log_route, active_creds.token,
                "text/plain; charset=utf-8",
                reinterpret_cast<const uint8_t *>(log_upload_buf), n,
                active_creds.verify_tls);
            ESP_LOGI(tag, "event=logs_upload status=%d bytes=%zu", log_status, n);
        }
    }
    return true;
}

/** Fetch all alarm panels (Ring & Tuya) and open security sensors from Home Assistant. */
void handle_fetch_security() {
    if (!active_creds.origin[0] || !active_creds.token[0]) return;
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.security.loading = true;
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);

    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/security",
                                          nullptr, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    if (status == 401) {
        handle_revoked_token();
        return;
    }
    scratch_snapshot.security = {};
    const bool ok = (status == 200) && panel_parse_security(http_buffer, scratch_snapshot.security);
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.security.loading = false;
    if (ok) {
        const char prev_fb[129]{};
        (void)prev_fb;
        shared_snapshot.security = scratch_snapshot.security;
        ESP_LOGI(tag, "event=security_loaded panels=%zu open=%u users=%u",
                 shared_snapshot.security.panel_count,
                 static_cast<unsigned>(shared_snapshot.security.open_count),
                 static_cast<unsigned>(shared_snapshot.security.user_count));
    } else {
        copy_str(shared_snapshot.security.feedback, "Kon alarmstatus niet ophalen.");
        shared_snapshot.security.feedback_error = true;
    }
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
}

/** Execute a Ring/Tuya alarm command with mandatory 6-10 digit user PIN. */
void handle_alarm_command(const char *entity_id, const char *action, const char *pin_code) {
    if (!active_creds.origin[0] || !active_creds.token[0]) return;
    cJSON *body = cJSON_CreateObject();
    if (!body) return;
    cJSON_AddStringToObject(body, "entity_id", entity_id);
    cJSON_AddStringToObject(body, "action", action);
    cJSON_AddStringToObject(body, "code", pin_code);
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!json) return;

    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/action",
                                          json, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    mbedtls_platform_zeroize(json, std::strlen(json));
    cJSON_free(json);

    if (status == 401) {
        handle_revoked_token();
        return;
    }
    if (status == 200) {
        scratch_snapshot.security = {};
        if (panel_parse_security(http_buffer, scratch_snapshot.security)) {
            xSemaphoreTake(state_mutex, portMAX_DELAY);
            shared_snapshot.security = scratch_snapshot.security;
            shared_snapshot.security.feedback_error = false;
            if (!shared_snapshot.security.feedback[0]) {
                copy_str(shared_snapshot.security.feedback, "Alarmopdracht uitgevoerd.");
            }
            ++shared_snapshot.revision;
            xSemaphoreGive(state_mutex);
            return;
        }
    }
    char msg[129] = "Onjuiste code of opdracht geweigerd.";
    cJSON *err_root = cJSON_Parse(http_buffer);
    if (err_root) {
        const char *m = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(err_root, "message"));
        if (m && m[0]) copy_str(msg, m);
        cJSON_Delete(err_root);
    }
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    copy_str(shared_snapshot.security.feedback, msg);
    shared_snapshot.security.feedback_error = true;
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
}

/** Fetch the list of available cameras from Home Assistant. */
void handle_fetch_cameras() {
    if (!active_creds.origin[0] || !active_creds.token[0]) return;
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.cameras_loading = true;
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);

    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/cameras",
                                          nullptr, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    if (status == 401) {
        handle_revoked_token();
        return;
    }
    scratch_snapshot.camera_count = 0;
    const bool ok = (status == 200) && panel_parse_cameras(http_buffer, scratch_snapshot);
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.cameras_loading = false;
    if (ok) {
        shared_snapshot.cameras_loaded = true;
        shared_snapshot.camera_count = scratch_snapshot.camera_count;
        for (size_t i = 0; i < scratch_snapshot.camera_count && i < 8; ++i) {
            shared_snapshot.cameras[i] = scratch_snapshot.cameras[i];
        }
    }
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
}

void url_encode_query(const char *src, char *dst, size_t cap);

volatile bool cam_snap_busy = false;

/** Fetch a live 320x180 RGB565 camera snapshot into PSRAM cache. */
void handle_fetch_camera_snap(const char *entity_id) {
    if (!cam_cache || !active_creds.origin[0] || !active_creds.token[0] || !entity_id || !entity_id[0]) {
        cam_snap_busy = false;
        return;
    }
    char enc[160]{};
    url_encode_query(entity_id, enc, sizeof(enc));
    char route[240];
    std::snprintf(route, sizeof(route),
                  "/api/home_control_center/camera/snap?entity_id=%s&w=%u&h=%u&fmt=rgb565&live=1",
                  enc, static_cast<unsigned>(cam_snap_w), static_cast<unsigned>(cam_snap_h));

    // Fetch directly into a target PSRAM slot to avoid extra copy or internal RAM spike.
    int target = 0;
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    uint32_t lru = UINT32_MAX;
    for (size_t i = 0; i < cam_slots_max; ++i) {
        if (std::strcmp(cam_cache[i].id, entity_id) == 0) {
            target = static_cast<int>(i);
            break;
        }
        if (cam_cache[i].last_used < lru) {
            lru = cam_cache[i].last_used;
            target = static_cast<int>(i);
        }
    }
    xSemaphoreGive(state_mutex);

    size_t got = 0;
    const int status = panel_http_get_binary(active_creds.origin, route, active_creds.token,
                                             cam_cache[target].pixels, cam_snap_bytes, got,
                                             active_creds.verify_tls);
    if (status == 200 && got == cam_snap_bytes) {
        xSemaphoreTake(state_mutex, portMAX_DELAY);
        copy_str(cam_cache[target].id, entity_id);
        cam_cache[target].ready = true;
        cam_cache[target].last_used = ++cam_use_clock;
        ++shared_snapshot.camera_snap_rev;
        ++shared_snapshot.revision;
        xSemaphoreGive(state_mutex);
    } else {
        ESP_LOGW(tag, "event=cam_snap_failed entity=%s http=%d bytes=%zu", entity_id, status, got);
    }
    cam_snap_busy = false;
}

/** Sync display hardware settings (rotation, brightness, idle_timeout_s) back to Home Assistant. */
void sync_display_setting_to_ha(const char *field, int val) {
    if (!active_creds.origin[0] || !active_creds.token[0] || !panel_wifi_is_connected()) return;
    cJSON *body = cJSON_CreateObject();
    if (!body) return;
    cJSON_AddStringToObject(body, "entity_id", "display");
    cJSON_AddStringToObject(body, "action", "update_display_settings");
    cJSON_AddNumberToObject(body, field, val);
    cJSON_AddStringToObject(body, "period", active_energy_period[0] ? active_energy_period : "day");
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!json) return;
    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/action",
                                          json, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    cJSON_free(json);
    if (status == 200) {
        scratch_snapshot = {};
        if (panel_parse_dashboard(http_buffer, scratch_snapshot)) {
            apply_dashboard(scratch_snapshot, false);
        }
    }
}

/** Execute a user-initiated room control action and apply the confirmed HA response. */
void execute_action(const char *entity_id, const char *action, int value, const uint8_t *rgb = nullptr) {
    if (!active_creds.origin[0] || !active_creds.token[0]) return;
    cJSON *body = cJSON_CreateObject();
    if (!body) return;
    cJSON_AddStringToObject(body, "entity_id", entity_id);
    cJSON_AddStringToObject(body, "action", action);
    cJSON_AddStringToObject(body, "period", active_energy_period[0] ? active_energy_period : "day");
    if (value >= 0) cJSON_AddNumberToObject(body, "value", value);
    if (rgb) {
        cJSON *arr = cJSON_CreateArray();
        if (arr) {
            cJSON_AddItemToArray(arr, cJSON_CreateNumber(rgb[0]));
            cJSON_AddItemToArray(arr, cJSON_CreateNumber(rgb[1]));
            cJSON_AddItemToArray(arr, cJSON_CreateNumber(rgb[2]));
            cJSON_AddItemToObject(body, "rgb", arr);
        }
    }
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!json) return;

    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/action",
                                          json, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    cJSON_free(json);

    if (status == 401) {
        handle_revoked_token();
        return;
    }
    if (status != 200) {
        ESP_LOGW(tag, "event=action_failed entity=%s action=%s http=%d", entity_id, action, status);
        mark_stale("Actie niet bevestigd door Home Assistant.");
        return;
    }
    scratch_snapshot = {};
    if (panel_parse_dashboard(http_buffer, scratch_snapshot)) {
        apply_dashboard(scratch_snapshot, false);
        ESP_LOGI(tag, "event=action_confirmed entity=%s action=%s", entity_id, action);
        if (scratch_snapshot.ota.pending) {
            const PanelOtaDirective pending_copy = scratch_snapshot.ota;
            run_ota_directive(pending_copy);
        }
    }
}

/** Percent-encode a short search query for URL query parameters. */
void url_encode_query(const char *src, char *dst, size_t cap) {
    if (!dst || cap == 0) return;
    size_t pos = 0;
    for (const char *p = src ? src : ""; *p && pos + 4 < cap; ++p) {
        const auto c = static_cast<unsigned char>(*p);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            dst[pos++] = static_cast<char>(c);
        } else {
            pos += static_cast<size_t>(std::snprintf(dst + pos, cap - pos, "%%%02X", c));
        }
    }
    dst[pos] = '\0';
}

/** Fetch all Home Assistant floors and room summaries for the Kamers page. */
void handle_fetch_rooms() {
    if (!active_creds.origin[0] || !active_creds.token[0]) return;
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.floors_loading = true;
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);

    if (!panel_wifi_reconnect()) {
        xSemaphoreTake(state_mutex, portMAX_DELAY);
        shared_snapshot.floors_loading = false;
        ++shared_snapshot.revision;
        xSemaphoreGive(state_mutex);
        return;
    }

    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/rooms",
                                          nullptr, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    if (status == 401) {
        handle_revoked_token();
        return;
    }
    scratch_snapshot = {};
    const bool parsed = (status == 200) && panel_parse_floors_rooms(http_buffer, scratch_snapshot);
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.floors_loading = false;
    if (parsed) {
        shared_snapshot.floors_loaded = true;
        shared_snapshot.floor_count = scratch_snapshot.floor_count;
        for (size_t i = 0; i < scratch_snapshot.floor_count && i < 8; ++i) {
            shared_snapshot.floors[i] = scratch_snapshot.floors[i];
        }
        ESP_LOGI(tag, "event=rooms_loaded floors=%zu", shared_snapshot.floor_count);
    } else {
        ESP_LOGW(tag, "event=rooms_fetch_failed http=%d", status);
    }
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
}

/** Fetch full Home-style controls for a selected Home Assistant Area on the Kamers page. */
void handle_fetch_room_detail(const char *area_id) {
    if (!active_creds.origin[0] || !active_creds.token[0] || !area_id || !area_id[0]) return;
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    if (std::strcmp(shared_snapshot.room_view.area_id, area_id) != 0) {
        shared_snapshot.room_view = {};
        copy_str(shared_snapshot.room_view.area_id, area_id);
    }
    shared_snapshot.room_view.loading = true;
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);

    if (!panel_wifi_reconnect()) {
        xSemaphoreTake(state_mutex, portMAX_DELAY);
        shared_snapshot.room_view.loading = false;
        ++shared_snapshot.revision;
        xSemaphoreGive(state_mutex);
        return;
    }

    char enc[128]{};
    url_encode_query(area_id, enc, sizeof(enc));
    char path[200];
    std::snprintf(path, sizeof(path), "/api/home_control_center/room?area=%s", enc);
    const int status = panel_http_request(active_creds.origin, path,
                                          nullptr, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    if (status == 401) {
        handle_revoked_token();
        return;
    }
    scratch_snapshot.room_view = {};
    const bool parsed = (status == 200) && panel_parse_room_detail(http_buffer, scratch_snapshot.room_view);
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.room_view.loading = false;
    if (parsed) {
        shared_snapshot.room_view = scratch_snapshot.room_view;
        ESP_LOGI(tag, "event=room_loaded area=%s entities=%zu",
                 shared_snapshot.room_view.area_id, shared_snapshot.room_view.entity_count);
    } else {
        ESP_LOGW(tag, "event=room_fetch_failed area=%s http=%d", area_id, status);
    }
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
}

/** Execute a control action scoped to a specific HA Area (from Kamers) and apply the refreshed room payload. */
void execute_room_action(const char *area_id, const char *entity_id, const char *action,
                         int value, const uint8_t *rgb = nullptr) {
    if (!active_creds.origin[0] || !active_creds.token[0] || !area_id || !area_id[0]) return;
    cJSON *body = cJSON_CreateObject();
    if (!body) return;
    cJSON_AddStringToObject(body, "area_id", area_id);
    cJSON_AddStringToObject(body, "entity_id", entity_id);
    cJSON_AddStringToObject(body, "action", action);
    if (value >= 0) cJSON_AddNumberToObject(body, "value", value);
    if (rgb) {
        cJSON *arr = cJSON_CreateArray();
        if (arr) {
            cJSON_AddItemToArray(arr, cJSON_CreateNumber(rgb[0]));
            cJSON_AddItemToArray(arr, cJSON_CreateNumber(rgb[1]));
            cJSON_AddItemToArray(arr, cJSON_CreateNumber(rgb[2]));
            cJSON_AddItemToObject(body, "rgb", arr);
        }
    }
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!json) return;

    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/action",
                                          json, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    cJSON_free(json);
    if (status == 401) {
        handle_revoked_token();
        return;
    }
    if (status != 200) {
        ESP_LOGW(tag, "event=room_action_failed area=%s entity=%s action=%s http=%d",
                 area_id, entity_id, action, status);
        return;
    }
    scratch_snapshot.room_view = {};
    if (panel_parse_room_detail(http_buffer, scratch_snapshot.room_view)) {
        xSemaphoreTake(state_mutex, portMAX_DELAY);
        shared_snapshot.room_view = scratch_snapshot.room_view;
        ++shared_snapshot.revision;
        xSemaphoreGive(state_mutex);
        ESP_LOGI(tag, "event=room_action_confirmed area=%s entity=%s action=%s",
                 area_id, entity_id, action);
    }
}

/** Fetch paginated Radio Browser (by country/query) or Spotify catalog items asynchronously. */
void handle_fetch_media_catalog(const char *source, const char *filter, const char *country,
                                int page, const char *query) {
    if (!active_creds.origin[0] || !active_creds.token[0]) return;
    const char *ctry = (country && country[0]) ? country : "NL";
    const int req_page = page >= 1 ? page : 1;
    const char *q = query ? query : "";

    xSemaphoreTake(state_mutex, portMAX_DELAY);
    copy_str(shared_snapshot.media_catalog_source, source);
    copy_str(shared_snapshot.media_catalog_filter, filter);
    copy_str(shared_snapshot.media_catalog_country, ctry);
    copy_str(shared_snapshot.media_catalog_query, q);
    shared_snapshot.media_catalog_page = static_cast<uint16_t>(req_page);
    shared_snapshot.media_catalog_loading = true;
    shared_snapshot.media_toast[0] = '\0';
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);

    if (!panel_wifi_reconnect()) {
        xSemaphoreTake(state_mutex, portMAX_DELAY);
        shared_snapshot.media_catalog_loading = false;
        shared_snapshot.media_catalog_ready = false;
        copy_str(shared_snapshot.media_catalog_message, "Geen wifi-verbinding.");
        ++shared_snapshot.revision;
        xSemaphoreGive(state_mutex);
        return;
    }

    char q_enc[160]{};
    url_encode_query(q, q_enc, sizeof(q_enc));
    char path[320];
    if (q_enc[0]) {
        std::snprintf(path, sizeof(path),
                      "/api/home_control_center/media/catalog?source=%s&filter=%s&country=%s&page=%d&page_size=10&q=%s",
                      source, filter, ctry, req_page, q_enc);
    } else {
        std::snprintf(path, sizeof(path),
                      "/api/home_control_center/media/catalog?source=%s&filter=%s&country=%s&page=%d&page_size=10",
                      source, filter, ctry, req_page);
    }
    const int status = panel_http_request(active_creds.origin, path, nullptr, active_creds.token,
                                          http_buffer, response_capacity, active_creds.verify_tls);
    if (status == 401) {
        handle_revoked_token();
        return;
    }
    scratch_snapshot = {};
    const bool parsed = (status == 200) && panel_parse_media_catalog(http_buffer, scratch_snapshot);

    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.media_catalog_loading = false;
    if (parsed) {
        copy_str(shared_snapshot.media_catalog_source, scratch_snapshot.media_catalog_source);
        copy_str(shared_snapshot.media_catalog_filter, scratch_snapshot.media_catalog_filter);
        copy_str(shared_snapshot.media_catalog_country, scratch_snapshot.media_catalog_country);
        copy_str(shared_snapshot.media_catalog_query, scratch_snapshot.media_catalog_query);
        shared_snapshot.media_catalog_page = scratch_snapshot.media_catalog_page;
        shared_snapshot.media_catalog_total_pages = scratch_snapshot.media_catalog_total_pages;
        shared_snapshot.media_catalog_total_items = scratch_snapshot.media_catalog_total_items;
        shared_snapshot.media_catalog_ready = scratch_snapshot.media_catalog_ready;
        copy_str(shared_snapshot.media_catalog_message, scratch_snapshot.media_catalog_message);
        shared_snapshot.media_catalog_count = scratch_snapshot.media_catalog_count;
        for (size_t i = 0; i < scratch_snapshot.media_catalog_count && i < 24; ++i) {
            shared_snapshot.media_catalog[i] = scratch_snapshot.media_catalog[i];
        }
        ESP_LOGI(tag, "event=media_catalog_loaded src=%s filt=%s country=%s p=%u/%u total=%u int_free=%zu",
                 shared_snapshot.media_catalog_source, shared_snapshot.media_catalog_filter,
                 shared_snapshot.media_catalog_country, shared_snapshot.media_catalog_page,
                 shared_snapshot.media_catalog_total_pages, shared_snapshot.media_catalog_total_items,
                 heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    } else {
        shared_snapshot.media_catalog_ready = false;
        shared_snapshot.media_catalog_count = 0;
        copy_str(shared_snapshot.media_catalog_message,
                 status == 404 ? "Update Home Control Center in HACS naar v0.0.9 en herstart HA."
                               : "Mediacatalogus kon niet worden geladen.");
        ESP_LOGW(tag, "event=media_catalog_failed src=%s http=%d int_free=%zu",
                 source, status, heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    }
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
}

/** Play a Radio Browser or Spotify item on the chosen media_player, surfacing HA feedback if blocked. */
void handle_play_media(const char *player_id, const char *media_id, const char *media_type) {
    if (!active_creds.origin[0] || !active_creds.token[0]) return;
    cJSON *body = cJSON_CreateObject();
    if (!body) return;
    cJSON_AddStringToObject(body, "entity_id", player_id);
    cJSON_AddStringToObject(body, "action", "play_media");
    cJSON_AddStringToObject(body, "media_id", media_id);
    cJSON_AddStringToObject(body, "media_type", media_type && media_type[0] ? media_type : "music");
    cJSON_AddStringToObject(body, "period", active_energy_period[0] ? active_energy_period : "day");
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!json) return;

    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/action",
                                          json, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    cJSON_free(json);
    if (status == 401) {
        handle_revoked_token();
        return;
    }
    if (status == 200) {
        scratch_snapshot = {};
        if (panel_parse_dashboard(http_buffer, scratch_snapshot)) {
            xSemaphoreTake(state_mutex, portMAX_DELAY);
            shared_snapshot.media_toast[0] = '\0';
            xSemaphoreGive(state_mutex);
            apply_dashboard(scratch_snapshot, false);
        }
    } else {
        char msg[129] = "Afspelen mislukt. Controleer de gekozen speler.";
        cJSON *err_root = cJSON_Parse(http_buffer);
        if (err_root) {
            const char *m = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(err_root, "message"));
            if (m && m[0]) copy_str(msg, m);
            cJSON_Delete(err_root);
        }
        ESP_LOGW(tag, "event=play_media_failed player=%s http=%d msg=%s", player_id, status, msg);
        xSemaphoreTake(state_mutex, portMAX_DELAY);
        copy_str(shared_snapshot.media_toast, msg);
        ++shared_snapshot.revision;
        xSemaphoreGive(state_mutex);
    }
}

/** Toggle a Radio Browser station favorite and immediately refresh the visible radio list. */
void handle_toggle_radio_fav(const char *media_id, const char *name, const char *media_type, const char *art) {
    if (!active_creds.origin[0] || !active_creds.token[0]) return;
    cJSON *body = cJSON_CreateObject();
    if (!body) return;
    cJSON_AddStringToObject(body, "entity_id", "media_player.radio");
    cJSON_AddStringToObject(body, "action", "toggle_radio_favorite");
    cJSON_AddStringToObject(body, "media_id", media_id);
    cJSON_AddStringToObject(body, "name", name);
    cJSON_AddStringToObject(body, "media_type", media_type && media_type[0] ? media_type : "music");
    if (art && art[0]) cJSON_AddStringToObject(body, "art", art);
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!json) return;

    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/action",
                                          json, active_creds.token, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    cJSON_free(json);
    if (status == 401) {
        handle_revoked_token();
        return;
    }
    char cur_filt[12]{};
    char cur_ctry[12]{};
    char cur_q[65]{};
    int cur_page = 1;
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    copy_str(cur_filt, shared_snapshot.media_catalog_filter[0] ? shared_snapshot.media_catalog_filter : "all");
    copy_str(cur_ctry, shared_snapshot.media_catalog_country[0] ? shared_snapshot.media_catalog_country : "NL");
    copy_str(cur_q, shared_snapshot.media_catalog_query);
    cur_page = shared_snapshot.media_catalog_page >= 1 ? static_cast<int>(shared_snapshot.media_catalog_page) : 1;
    xSemaphoreGive(state_mutex);
    handle_fetch_media_catalog("radio", cur_filt, cur_ctry, cur_page, cur_q);
}

/** Fetch up to 3 queued 80x80 RGB565 cover art thumbnails into the PSRAM ring cache per idle pass. */
void fetch_one_pending_art() {
    if (!art_cache || !active_creds.origin[0] || !active_creds.token[0] || !panel_wifi_is_connected()) return;
    bool any_loaded = false;
    for (int batch = 0; batch < 3; ++batch) {
        if (uxQueueMessagesWaiting(command_queue) > 0) break;
        int slot_idx = -1;
        char key[16]{};
        xSemaphoreTake(state_mutex, portMAX_DELAY);
        for (size_t i = 0; i < art_slots_max; ++i) {
            if (art_cache[i].state == ArtState::Queued && art_cache[i].key[0]) {
                slot_idx = static_cast<int>(i);
                copy_str(key, art_cache[i].key);
                break;
            }
        }
        xSemaphoreGive(state_mutex);
        if (slot_idx < 0) break;

        char route[80];
        std::snprintf(route, sizeof(route), "/api/home_control_center/media/art?key=%s", key);
        size_t got = 0;
        const int status = panel_http_get_binary(active_creds.origin, route, active_creds.token,
                                                 reinterpret_cast<uint8_t *>(http_buffer),
                                                 art_byte_size, got, active_creds.verify_tls);
        ESP_LOGI(tag, "event=art_fetch key=%s http=%d bytes=%zu int_free=%zu",
                 key, status, got, heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        xSemaphoreTake(state_mutex, portMAX_DELAY);
        if (std::strcmp(art_cache[slot_idx].key, key) == 0) {
            if (status == 200 && got == art_byte_size) {
                std::memcpy(art_cache[slot_idx].pixels, http_buffer, art_byte_size);
                art_cache[slot_idx].state = ArtState::Ready;
                any_loaded = true;
            } else {
                art_cache[slot_idx].state = ArtState::Failed;
            }
        }
        xSemaphoreGive(state_mutex);
    }
    if (any_loaded) {
        xSemaphoreTake(state_mutex, portMAX_DELAY);
        ++shared_snapshot.revision;
        xSemaphoreGive(state_mutex);
    }
}

/** Scan nearby 2.4 GHz Wi-Fi networks and publish the list to the wizard UI. */
void handle_scan_wifi() {
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.wifi_scanning = true;
    copy_str(shared_snapshot.message, "Beschikbare wifi-netwerken zoeken...");
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);

    PanelWifiNetwork found_list[16]{};
    size_t found_count = 0;
    const esp_err_t err = panel_wifi_scan(found_list, 16, found_count);

    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.wifi_scanning = false;
    if (err == ESP_OK) {
        shared_snapshot.wifi_network_count = found_count;
        for (size_t i = 0; i < found_count; ++i) {
            shared_snapshot.wifi_networks[i] = found_list[i];
        }
        if (found_count > 0) {
            std::snprintf(shared_snapshot.message, sizeof(shared_snapshot.message),
                          "%zu wifi-netwerk(en) gevonden. Tik op je netwerk en vul het wachtwoord in.",
                          found_count);
        } else {
            copy_str(shared_snapshot.message,
                     "Geen 2,4 GHz wifi-netwerken gevonden. Controleer de router of vernieuw.");
        }
    } else {
        std::snprintf(shared_snapshot.message, sizeof(shared_snapshot.message),
                      "Wifi-scan mislukt (%s). Controleer C6-verbinding of probeer opnieuw.",
                      esp_err_to_name(err));
    }
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
}

/** Handle Wi-Fi connection submission from the first-boot wizard. */
void handle_submit_wifi(const Command &cmd) {
    if (!cmd.arg1[0]) {
        set_stage(PanelStage::WifiSetup, "Kies of vul een wifi-netwerknaam (SSID) in.");
        return;
    }
    copy_str(active_creds.ssid, cmd.arg1);
    copy_str(active_creds.password, cmd.arg2);
    set_stage(PanelStage::WifiConnecting, "Verbinden met wifi...");

    uint8_t reason = 0;
    const esp_err_t result = panel_wifi_connect(active_creds.ssid, active_creds.password, &reason);
    if (result == ESP_OK) {
        ESP_LOGI(tag, "event=wifi_connected");
        set_stage(PanelStage::HaLogin,
                  "Wifi verbonden. Vul het HA-adres en de eenmalige koppelcode in.");
    } else {
        ESP_LOGW(tag, "event=wifi_connect_failed error=%s reason=%u",
                 esp_err_to_name(result), static_cast<unsigned>(reason));
        char msg[161];
        if (reason == 201) {
            std::snprintf(msg, sizeof(msg),
                          "Netwerk '%s' niet gevonden (2,4 GHz vereist). Kies uit de lijst.",
                          active_creds.ssid);
        } else if (reason == 202 || reason == 15 || reason == 204 || reason == 2) {
            std::snprintf(msg, sizeof(msg),
                          "Verbinding geweigerd (code %u). Controleer het wifi-wachtwoord.",
                          static_cast<unsigned>(reason));
        } else if (reason != 0) {
            std::snprintf(msg, sizeof(msg),
                          "Wifi-verbinding mislukt (fout %s, reden %u).",
                          esp_err_to_name(result), static_cast<unsigned>(reason));
        } else {
            std::snprintf(msg, sizeof(msg),
                          "Wifi-verbinding mislukt (%s). Controleer netwerk en wachtwoord.",
                          esp_err_to_name(result));
        }
        set_stage(PanelStage::WifiSetup, msg);
    }
}

/** Handle Home Assistant URL + pairing code submission. */
void handle_submit_login(const Command &cmd) {
    char normalized_origin[sizeof(active_creds.origin)]{};
    char normalized_code[16]{};
    if (!panel_normalize_origin(cmd.arg1, normalized_origin, sizeof(normalized_origin))) {
        set_stage(PanelStage::HaLogin,
                  "Ongeldig adres. Gebruik bijv. http://192.168.1.10:8123 of https://ha.domein.nl");
        return;
    }
    if (!panel_normalize_pairing_code(cmd.arg2, normalized_code, sizeof(normalized_code))) {
        set_stage(PanelStage::HaLogin,
                  "Ongeldige koppelcode. Gebruik de 8-tekens code uit Home Assistant (XXXX-XXXX).");
        return;
    }

    copy_str(active_creds.origin, normalized_origin);
    active_creds.verify_tls = (cmd.value != 0);
    set_stage(PanelStage::HaConnecting, "Koppelcode controleren bij Home Assistant...");

    if (!panel_wifi_reconnect()) {
        set_stage(PanelStage::WifiSetup, "Wifi-verbinding verbroken. Verbind opnieuw met wifi.");
        return;
    }

    char payload[64];
    std::snprintf(payload, sizeof(payload), "{\"code\":\"%s\"}", normalized_code);
    mbedtls_platform_zeroize(normalized_code, sizeof(normalized_code));

    char err_detail[112]{};
    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/pair/session",
                                          payload, nullptr, http_buffer, response_capacity,
                                          active_creds.verify_tls,
                                          err_detail, sizeof(err_detail));
    mbedtls_platform_zeroize(payload, sizeof(payload));

    if (status == 401) {
        set_stage(PanelStage::HaLogin,
                  "Koppelcode ongeldig of verlopen. Maak een nieuwe code aan in Home Assistant.");
        return;
    }
    if (status != 200) {
        ESP_LOGW(tag, "event=pair_session_failed http=%d detail=%s", status, err_detail);
        char msg[161];
        std::snprintf(msg, sizeof(msg), "HA niet bereikbaar: %s",
                      err_detail[0] ? err_detail : "controleer adres en netwerk");
        set_stage(PanelStage::HaLogin, msg);
        return;
    }

    scratch_snapshot = {};
    if (!panel_parse_profiles(http_buffer, pending_session, sizeof(pending_session), scratch_snapshot)) {
        set_stage(PanelStage::HaLogin, "Onverwacht antwoord van Home Assistant.");
        return;
    }

    xSemaphoreTake(state_mutex, portMAX_DELAY);
    shared_snapshot.stage = PanelStage::ProfileSelect;
    shared_snapshot.profile_count = scratch_snapshot.profile_count;
    for (size_t i = 0; i < scratch_snapshot.profile_count && i < 16; ++i) {
        shared_snapshot.profiles[i] = scratch_snapshot.profiles[i];
    }
    copy_str(shared_snapshot.message,
             scratch_snapshot.profile_count > 0
                 ? "Kies welk ingesteld scherm uit Home Assistant dit apparaat is."
                 : "Geen ongekoppelde schermen gevonden. Voeg eerst een scherm toe in HA.");
    ++shared_snapshot.revision;
    xSemaphoreGive(state_mutex);
    ESP_LOGI(tag, "event=pair_profiles_loaded count=%zu", scratch_snapshot.profile_count);
}

/** Claim the chosen display profile, save credentials, and load Home. */
void handle_choose_profile(const Command &cmd) {
    if (!pending_session[0] || !panel_valid_secret(cmd.arg1, 1, 64)) {
        set_stage(PanelStage::HaLogin, "Koppelsessie verlopen. Voer een nieuwe koppelcode in.");
        return;
    }
    set_stage(PanelStage::Claiming, "Schermprofiel koppelen...");

    cJSON *body = cJSON_CreateObject();
    if (!body) {
        set_stage(PanelStage::ProfileSelect, "Geheugenfout bij koppelen.");
        return;
    }
    cJSON_AddStringToObject(body, "session", pending_session);
    cJSON_AddStringToObject(body, "profile_id", cmd.arg1);
    char *json = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!json) {
        set_stage(PanelStage::ProfileSelect, "Geheugenfout bij koppelen.");
        return;
    }

    const int status = panel_http_request(active_creds.origin, "/api/home_control_center/pair/claim",
                                          json, nullptr, http_buffer, response_capacity,
                                          active_creds.verify_tls);
    mbedtls_platform_zeroize(json, std::strlen(json));
    cJSON_free(json);

    if (status == 401) {
        mbedtls_platform_zeroize(pending_session, sizeof(pending_session));
        set_stage(PanelStage::HaLogin, "Koppelsessie verlopen. Maak een nieuwe koppelcode aan in HA.");
        return;
    }
    if (status != 200 || !panel_parse_token(http_buffer, active_creds.token, sizeof(active_creds.token))) {
        ESP_LOGW(tag, "event=pair_claim_failed http=%d", status);
        set_stage(PanelStage::ProfileSelect,
                  "Kon dit scherm niet koppelen. Controleer of het profiel nog beschikbaar is.");
        return;
    }

    mbedtls_platform_zeroize(pending_session, sizeof(pending_session));
    if (!panel_storage_save(active_creds)) {
        ESP_LOGW(tag, "event=storage_save_failed");
    } else {
        ESP_LOGI(tag, "event=credentials_saved encrypted=%d", panel_storage_is_encrypted() ? 1 : 0);
    }

    if (!fetch_dashboard(true)) {
        // Still enter Ready so user lands on Home and periodic refresh will recover.
        set_stage(PanelStage::Ready, "Gekoppeld, gegevens worden opgehaald...");
    }
}

/** Forget all credentials and return to step 1 of the setup wizard. */
void handle_reset_setup() {
    panel_storage_clear();
    panel_wifi_disconnect();
    mbedtls_platform_zeroize(&active_creds, sizeof(active_creds));
    mbedtls_platform_zeroize(pending_session, sizeof(pending_session));
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    const uint32_t next_rev = shared_snapshot.revision + 1;
    const bool enc = shared_snapshot.storage_encrypted;
    shared_snapshot = {};
    shared_snapshot.revision = next_rev;
    shared_snapshot.storage_encrypted = enc;
    shared_snapshot.stage = PanelStage::WifiSetup;
    copy_str(shared_snapshot.message, "Koppeling gewist. Verbind met wifi om opnieuw te starten.");
    xSemaphoreGive(state_mutex);
    ESP_LOGI(tag, "event=setup_reset_complete");
}

/** Background FreeRTOS worker executing all Wi-Fi, HTTP, and storage I/O off the LVGL thread. */
void worker_task(void *) {
    int64_t next_poll_us = 0;

    if (active_creds.ssid[0] && active_creds.origin[0] && active_creds.token[0]) {
        ESP_LOGI(tag, "event=saved_credentials_connecting origin=%s fw=%s pending_verify=%d",
                 active_creds.origin, PANEL_FW_VERSION, panel_ota_is_pending_verify() ? 1 : 0);
        if (panel_wifi_connect(active_creds.ssid, active_creds.password) == ESP_OK) {
            fetch_dashboard(true);
        } else {
            ESP_LOGW(tag, "event=boot_wifi_failed");
            mark_stale("Wifi niet bereikbaar. Automatisch opnieuw proberen...");
        }
        next_poll_us = esp_timer_get_time() + poll_interval_us;
    } else {
        // Fresh device with no saved credentials: confirm valid boot once display/wizard is live.
        panel_ota_confirm_valid_boot();
        ota_boot_confirmed = true;
        ESP_LOGI(tag, "event=first_boot_wizard fw=%s", PANEL_FW_VERSION);
        handle_scan_wifi();
    }

    const int64_t boot_us = esp_timer_get_time();
    constexpr int64_t ota_health_timeout_us = 90LL * 1000000LL;

    Command cmd{};
    for (;;) {
        const bool received = xQueueReceive(command_queue, &cmd, pdMS_TO_TICKS(500)) == pdTRUE;
        if (received) {
            switch (cmd.type) {
            case CommandType::ScanWifi:
                handle_scan_wifi();
                break;
            case CommandType::SubmitWifi:
                handle_submit_wifi(cmd);
                break;
            case CommandType::SubmitLogin:
                handle_submit_login(cmd);
                break;
            case CommandType::ChooseProfile:
                handle_choose_profile(cmd);
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            case CommandType::WizardBack:
                xSemaphoreTake(state_mutex, portMAX_DELAY);
                if (shared_snapshot.stage == PanelStage::ProfileSelect) {
                    shared_snapshot.stage = PanelStage::HaLogin;
                    copy_str(shared_snapshot.message, "Vul je Home Assistant URL en koppelcode in.");
                    ++shared_snapshot.revision;
                } else if (shared_snapshot.stage == PanelStage::HaLogin) {
                    shared_snapshot.stage = PanelStage::WifiSetup;
                    copy_str(shared_snapshot.message, "Pas je wifi-instellingen aan.");
                    ++shared_snapshot.revision;
                }
                xSemaphoreGive(state_mutex);
                break;
            case CommandType::Action:
                execute_action(cmd.arg1, cmd.arg2, cmd.value);
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            case CommandType::ActionRgb:
                execute_action(cmd.arg1, "set_rgb", -1, cmd.rgb);
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            case CommandType::RoomAction:
                execute_room_action(cmd.arg3, cmd.arg1, cmd.arg2, cmd.value);
                break;
            case CommandType::RoomActionRgb:
                execute_room_action(cmd.arg3, cmd.arg1, "set_rgb", -1, cmd.rgb);
                break;
            case CommandType::FetchRooms:
                handle_fetch_rooms();
                break;
            case CommandType::FetchRoomDetail:
                handle_fetch_room_detail(cmd.arg1);
                break;
            case CommandType::FetchSecurity:
                handle_fetch_security();
                break;
            case CommandType::AlarmCommand:
                handle_alarm_command(cmd.arg1, cmd.arg2, cmd.arg3);
                break;
            case CommandType::FetchCameras:
                handle_fetch_cameras();
                break;
            case CommandType::FetchCameraSnap:
                handle_fetch_camera_snap(cmd.arg1);
                break;
            case CommandType::SetTimezone: {
                if (active_creds.origin[0] && active_creds.token[0] && panel_wifi_is_connected()) {
                    cJSON *body = cJSON_CreateObject();
                    if (body) {
                        cJSON_AddStringToObject(body, "entity_id", "display");
                        cJSON_AddStringToObject(body, "action", "update_display_settings");
                        cJSON_AddStringToObject(body, "timezone", cmd.arg1);
                        char *json = cJSON_PrintUnformatted(body);
                        cJSON_Delete(body);
                        if (json) {
                            const int status = panel_http_request(active_creds.origin, "/api/home_control_center/action",
                                                                  json, active_creds.token, http_buffer, response_capacity,
                                                                  active_creds.verify_tls);
                            cJSON_free(json);
                            if (status == 200) {
                                scratch_snapshot = {};
                                if (panel_parse_dashboard(http_buffer, scratch_snapshot)) {
                                    apply_dashboard(scratch_snapshot, false);
                                }
                            }
                        }
                    }
                }
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            }
            case CommandType::SetRotation:
                sync_display_setting_to_ha("rotation", cmd.value);
                if (panel_storage_save_rotation(cmd.value)) {
                    ESP_LOGI(tag, "event=rotation_saved degrees=%d rebooting=1", cmd.value);
                    vTaskDelay(pdMS_TO_TICKS(150));
                    esp_restart();
                }
                break;
            case CommandType::SetBrightness: {
                int bri = cmd.value;
                if (bri < 10) bri = 10;
                if (bri > 100) bri = 100;
                applied_brightness = static_cast<uint8_t>(bri);
                display_set_brightness(bri);
                xSemaphoreTake(state_mutex, portMAX_DELAY);
                shared_snapshot.brightness_pct = static_cast<uint8_t>(bri);
                ++shared_snapshot.revision;
                xSemaphoreGive(state_mutex);
                sync_display_setting_to_ha("brightness", bri);
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            }
            case CommandType::SetIdleTimeout: {
                int sec = cmd.value;
                if (sec < 15) sec = 15;
                if (sec > 600) sec = 600;
                xSemaphoreTake(state_mutex, portMAX_DELAY);
                shared_snapshot.idle_timeout_s = static_cast<uint16_t>(sec);
                ++shared_snapshot.revision;
                xSemaphoreGive(state_mutex);
                sync_display_setting_to_ha("idle_timeout_s", sec);
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            }
            case CommandType::SetEnergyPeriod:
                copy_str(active_energy_period, cmd.arg1);
                fetch_dashboard(false);
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            case CommandType::FetchMediaCatalog:
                handle_fetch_media_catalog(cmd.arg1, cmd.arg2, cmd.arg3, cmd.value, cmd.arg4);
                break;
            case CommandType::PlayMedia:
                handle_play_media(cmd.arg1, cmd.arg2, cmd.arg3);
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            case CommandType::ToggleRadioFav:
                handle_toggle_radio_fav(cmd.arg1, cmd.arg2, cmd.arg3, cmd.arg4);
                break;
            case CommandType::Refresh:
                fetch_dashboard(false);
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            case CommandType::CheckOta:
                execute_action("ota", "check_ota", -1);
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            case CommandType::StartOta:
                last_failed_ota_sha[0] = '\0';
                execute_action("ota", "start_ota", -1);
                next_poll_us = esp_timer_get_time() + poll_interval_us;
                break;
            case CommandType::ResetSetup:
                handle_reset_setup();
                handle_scan_wifi();
                break;
            }
            mbedtls_platform_zeroize(&cmd, sizeof(cmd));
        }

        xSemaphoreTake(state_mutex, portMAX_DELAY);
        const bool is_ready = (shared_snapshot.stage == PanelStage::Ready);
        xSemaphoreGive(state_mutex);

        if (is_ready && esp_timer_get_time() >= next_poll_us) {
            fetch_dashboard(false);
            next_poll_us = esp_timer_get_time() + poll_interval_us;
        } else if (is_ready && !received) {
            fetch_one_pending_art();
        }

        // Brick-proof OTA watchdog: if newly booted OTA firmware fails to reach HA within 90s, roll back.
        if (!ota_boot_confirmed && panel_ota_is_pending_verify() &&
            active_creds.token[0] && (esp_timer_get_time() - boot_us) > ota_health_timeout_us) {
            panel_ota_rollback_now();
        }
    }
}

/** Enqueue a command without blocking the LVGL UI task. */
bool enqueue(Command &cmd) {
    if (!command_queue) return false;
    const bool ok = xQueueSend(command_queue, &cmd, 0) == pdTRUE;
    mbedtls_platform_zeroize(&cmd, sizeof(cmd));
    return ok;
}
} // namespace

bool panel_service_start() {
    if (state_mutex) return true;
    // Place large snapshot and HTTP buffers in 32 MiB PSRAM to preserve internal DMA SRAM.
    shared_snapshot_ptr = static_cast<PanelSnapshot *>(
        heap_caps_calloc(1, sizeof(PanelSnapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    scratch_snapshot_ptr = static_cast<PanelSnapshot *>(
        heap_caps_calloc(1, sizeof(PanelSnapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    http_buffer = static_cast<char *>(
        heap_caps_calloc(1, response_capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    art_cache = static_cast<ArtSlot *>(
        heap_caps_calloc(art_slots_max, sizeof(ArtSlot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    cam_cache = static_cast<CamSlot *>(
        heap_caps_calloc(cam_slots_max, sizeof(CamSlot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!shared_snapshot_ptr || !scratch_snapshot_ptr || !http_buffer || !art_cache || !cam_cache) {
        ESP_LOGE(tag, "event=psram_alloc_failed");
        return false;
    }
    state_mutex = xSemaphoreCreateMutex();
    command_queue = xQueueCreate(8, sizeof(Command));
    if (!state_mutex || !command_queue) return false;

    const bool storage_ok = panel_storage_init();
    shared_snapshot = {};
    shared_snapshot.storage_encrypted = panel_storage_is_encrypted();
    shared_snapshot.rotation_degrees = panel_storage_load_rotation();
    shared_snapshot.brightness_pct = 100;
    shared_snapshot.idle_timeout_s = 60;
    shared_snapshot.revision = 1;

    if (storage_ok && panel_storage_load(active_creds)) {
        shared_snapshot.stage = PanelStage::Ready;
        shared_snapshot.stale = true;
        shared_snapshot.verify_tls = active_creds.verify_tls;
        copy_str(shared_snapshot.origin, active_creds.origin);
        copy_str(shared_snapshot.wifi_ssid, active_creds.ssid);
        copy_str(shared_snapshot.message, "Verbinden met wifi en Home Assistant...");
    } else {
        shared_snapshot.stage = PanelStage::WifiSetup;
        copy_str(shared_snapshot.message, "Stap 1: verbind dit scherm met je wifi-netwerk.");
    }

    const BaseType_t created = xTaskCreate(worker_task, "panel_worker", 12288, nullptr, 4, nullptr);
    if (created != pdPASS) {
        ESP_LOGE(tag, "event=worker_create_failed");
        return false;
    }
    return true;
}

void panel_get_snapshot(PanelSnapshot &out) {
    if (!state_mutex) {
        out = {};
        return;
    }
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    out = shared_snapshot;
    xSemaphoreGive(state_mutex);
}

bool panel_scan_wifi() {
    Command cmd{};
    cmd.type = CommandType::ScanWifi;
    return enqueue(cmd);
}

bool panel_submit_wifi(const char *ssid, const char *password) {
    if (!ssid || !ssid[0] || !password) return false;
    Command cmd{};
    cmd.type = CommandType::SubmitWifi;
    copy_str(cmd.arg1, ssid);
    copy_str(cmd.arg2, password);
    return enqueue(cmd);
}

bool panel_submit_login(const char *url, const char *code, bool verify_tls) {
    if (!url || !url[0] || !code || !code[0]) return false;
    Command cmd{};
    cmd.type = CommandType::SubmitLogin;
    copy_str(cmd.arg1, url);
    copy_str(cmd.arg2, code);
    cmd.value = verify_tls ? 1 : 0;
    return enqueue(cmd);
}

bool panel_choose_profile(const char *id) {
    if (!id || !id[0]) return false;
    Command cmd{};
    cmd.type = CommandType::ChooseProfile;
    copy_str(cmd.arg1, id);
    return enqueue(cmd);
}

bool panel_wizard_back() {
    Command cmd{};
    cmd.type = CommandType::WizardBack;
    return enqueue(cmd);
}

bool panel_fetch_security() {
    Command cmd{};
    cmd.type = CommandType::FetchSecurity;
    return enqueue(cmd);
}

bool panel_alarm_command(const char *entity_id, const char *action, const char *pin_code) {
    if (!entity_id || !entity_id[0] || !action || !action[0] || !pin_code) return false;
    Command cmd{};
    cmd.type = CommandType::AlarmCommand;
    copy_str(cmd.arg1, entity_id);
    copy_str(cmd.arg2, action);
    copy_str(cmd.arg3, pin_code);
    return enqueue(cmd);
}

bool panel_fetch_cameras() {
    Command cmd{};
    cmd.type = CommandType::FetchCameras;
    return enqueue(cmd);
}

bool panel_fetch_camera_snap(const char *entity_id) {
    if (!entity_id || !entity_id[0] || cam_snap_busy) return false;
    cam_snap_busy = true;
    Command cmd{};
    cmd.type = CommandType::FetchCameraSnap;
    copy_str(cmd.arg1, entity_id);
    if (!enqueue(cmd)) {
        cam_snap_busy = false;
        return false;
    }
    return true;
}

bool panel_get_camera_snap(const char *entity_id, const uint8_t *&pixels_out, uint16_t &w_out, uint16_t &h_out) {
    pixels_out = nullptr;
    w_out = 0;
    h_out = 0;
    if (!cam_cache || !state_mutex || !entity_id || !entity_id[0]) return false;
    xSemaphoreTake(state_mutex, portMAX_DELAY);
    for (size_t i = 0; i < cam_slots_max; ++i) {
        if (cam_cache[i].ready && std::strcmp(cam_cache[i].id, entity_id) == 0) {
            pixels_out = cam_cache[i].pixels;
            w_out = cam_snap_w;
            h_out = cam_snap_h;
            xSemaphoreGive(state_mutex);
            return true;
        }
    }
    xSemaphoreGive(state_mutex);
    return false;
}

bool panel_set_timezone(const char *tz_name) {
    if (!tz_name || !tz_name[0]) return false;
    Command cmd{};
    cmd.type = CommandType::SetTimezone;
    copy_str(cmd.arg1, tz_name);
    return enqueue(cmd);
}

bool panel_fetch_rooms() {
    Command cmd{};
    cmd.type = CommandType::FetchRooms;
    return enqueue(cmd);
}

bool panel_fetch_room(const char *area_id) {
    if (!area_id || !area_id[0]) return false;
    Command cmd{};
    cmd.type = CommandType::FetchRoomDetail;
    copy_str(cmd.arg1, area_id);
    return enqueue(cmd);
}

bool panel_trigger_room_action(const char *area_id, const char *entity_id, const char *action, int value) {
    if (!area_id || !area_id[0] || !entity_id || !entity_id[0] || !action || !action[0]) return false;
    Command cmd{};
    cmd.type = CommandType::RoomAction;
    copy_str(cmd.arg1, entity_id);
    copy_str(cmd.arg2, action);
    copy_str(cmd.arg3, area_id);
    cmd.value = value;
    return enqueue(cmd);
}

bool panel_trigger_room_rgb(const char *area_id, const char *entity_id, uint8_t r, uint8_t g, uint8_t b) {
    if (!area_id || !area_id[0] || !entity_id || !entity_id[0]) return false;
    Command cmd{};
    cmd.type = CommandType::RoomActionRgb;
    copy_str(cmd.arg1, entity_id);
    copy_str(cmd.arg3, area_id);
    cmd.rgb[0] = r;
    cmd.rgb[1] = g;
    cmd.rgb[2] = b;
    return enqueue(cmd);
}

bool panel_trigger_action(const char *entity_id, const char *action, int value) {
    if (!entity_id || !entity_id[0] || !action || !action[0]) return false;
    Command cmd{};
    cmd.type = CommandType::Action;
    copy_str(cmd.arg1, entity_id);
    copy_str(cmd.arg2, action);
    cmd.value = value;
    return enqueue(cmd);
}

bool panel_trigger_rgb(const char *entity_id, uint8_t r, uint8_t g, uint8_t b) {
    if (!entity_id || !entity_id[0]) return false;
    Command cmd{};
    cmd.type = CommandType::ActionRgb;
    copy_str(cmd.arg1, entity_id);
    cmd.rgb[0] = r;
    cmd.rgb[1] = g;
    cmd.rgb[2] = b;
    return enqueue(cmd);
}

bool panel_set_rotation(int degrees) {
    if (degrees != 0 && degrees != 90 && degrees != 180 && degrees != 270) return false;
    Command cmd{};
    cmd.type = CommandType::SetRotation;
    cmd.value = degrees;
    return enqueue(cmd);
}

bool panel_set_brightness(int percent) {
    if (percent < 10 || percent > 100) return false;
    Command cmd{};
    cmd.type = CommandType::SetBrightness;
    cmd.value = percent;
    return enqueue(cmd);
}

bool panel_set_idle_timeout(int seconds) {
    if (seconds < 15 || seconds > 600) return false;
    Command cmd{};
    cmd.type = CommandType::SetIdleTimeout;
    cmd.value = seconds;
    return enqueue(cmd);
}

bool panel_set_energy_period(const char *period) {
    if (!period) return false;
    if (std::strcmp(period, "day") != 0 && std::strcmp(period, "week") != 0 &&
        std::strcmp(period, "month") != 0 && std::strcmp(period, "year") != 0) {
        return false;
    }
    Command cmd{};
    cmd.type = CommandType::SetEnergyPeriod;
    copy_str(cmd.arg1, period);
    return enqueue(cmd);
}

bool panel_fetch_media_catalog(const char *source, const char *filter, const char *country,
                               int page, const char *query) {
    if (!source || !filter) return false;
    Command cmd{};
    cmd.type = CommandType::FetchMediaCatalog;
    copy_str(cmd.arg1, source);
    copy_str(cmd.arg2, filter);
    copy_str(cmd.arg3, country && country[0] ? country : "NL");
    copy_str(cmd.arg4, query ? query : "");
    cmd.value = page >= 1 ? page : 1;
    return enqueue(cmd);
}

bool panel_play_media(const char *player_id, const char *media_id, const char *media_type) {
    if (!player_id || !player_id[0] || !media_id || !media_id[0]) return false;
    Command cmd{};
    cmd.type = CommandType::PlayMedia;
    copy_str(cmd.arg1, player_id);
    copy_str(cmd.arg2, media_id);
    copy_str(cmd.arg3, media_type ? media_type : "music");
    return enqueue(cmd);
}

bool panel_toggle_radio_favorite(const char *media_id, const char *name, const char *media_type, const char *art) {
    if (!media_id || !media_id[0]) return false;
    Command cmd{};
    cmd.type = CommandType::ToggleRadioFav;
    copy_str(cmd.arg1, media_id);
    copy_str(cmd.arg2, name ? name : media_id);
    copy_str(cmd.arg3, media_type ? media_type : "music");
    copy_str(cmd.arg4, art ? art : "");
    return enqueue(cmd);
}

int panel_get_cover_art(const char *art_key, const uint8_t *&pixels_out, uint16_t &width_out, uint16_t &height_out) {
    pixels_out = nullptr;
    width_out = 0;
    height_out = 0;
    if (!art_cache || !state_mutex || !art_key || !art_key[0]) return -1;

    xSemaphoreTake(state_mutex, portMAX_DELAY);
    int empty_idx = -1;
    int lru_idx = 0;
    uint32_t lru_min = UINT32_MAX;
    for (size_t i = 0; i < art_slots_max; ++i) {
        if (std::strcmp(art_cache[i].key, art_key) == 0 && art_cache[i].state != ArtState::Empty) {
            art_cache[i].last_used = ++art_use_clock;
            if (art_cache[i].state == ArtState::Ready) {
                pixels_out = art_cache[i].pixels;
                width_out = art_dim;
                height_out = art_dim;
                xSemaphoreGive(state_mutex);
                return static_cast<int>(i);
            }
            xSemaphoreGive(state_mutex);
            return -1;
        }
        if (art_cache[i].state == ArtState::Empty && empty_idx < 0) {
            empty_idx = static_cast<int>(i);
        }
        if (art_cache[i].state != ArtState::Queued && art_cache[i].last_used < lru_min) {
            lru_min = art_cache[i].last_used;
            lru_idx = static_cast<int>(i);
        }
    }
    const int target = (empty_idx >= 0) ? empty_idx : lru_idx;
    if (art_cache[target].state != ArtState::Queued) {
        copy_str(art_cache[target].key, art_key);
        art_cache[target].state = ArtState::Queued;
        art_cache[target].last_used = ++art_use_clock;
    }
    xSemaphoreGive(state_mutex);
    return -1;
}

bool panel_request_refresh() {
    Command cmd{};
    cmd.type = CommandType::Refresh;
    return enqueue(cmd);
}

bool panel_check_ota() {
    Command cmd{};
    cmd.type = CommandType::CheckOta;
    return enqueue(cmd);
}

bool panel_start_ota() {
    Command cmd{};
    cmd.type = CommandType::StartOta;
    return enqueue(cmd);
}

bool panel_reset_setup() {
    Command cmd{};
    cmd.type = CommandType::ResetSetup;
    return enqueue(cmd);
}
