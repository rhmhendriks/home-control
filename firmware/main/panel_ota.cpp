#include "panel_ota.h"

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "psa/crypto.h"
#include <cstdio>
#include <cstring>

namespace {
const char *tag = "panel_ota";
constexpr size_t ota_chunk_bytes = 4096;

void set_err(char *out, size_t cap, const char *msg) {
    if (!out || cap == 0) return;
    std::snprintf(out, cap, "%s", msg ? msg : "Onbekende OTA-fout");
}

bool valid_sha256_hex(const char *s) {
    if (!s || std::strlen(s) != 64) return false;
    for (int i = 0; i < 64; ++i) {
        const char c = s[i];
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!ok) return false;
    }
    return true;
}

bool sha256_matches_ci(const char *a, const char *b) {
    for (int i = 0; i < 64; ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'F') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'F') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}
} // namespace

bool panel_ota_is_pending_verify() {
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running) return false;
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    if (esp_ota_get_state_partition(running, &state) != ESP_OK) return false;
    return state == ESP_OTA_IMG_PENDING_VERIFY;
}

void panel_ota_confirm_valid_boot() {
    if (!panel_ota_is_pending_verify()) return;
    const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    if (err == ESP_OK) {
        ESP_LOGI(tag, "event=ota_boot_confirmed version=%s", PANEL_FW_VERSION);
    } else {
        ESP_LOGW(tag, "event=ota_confirm_failed err=%s", esp_err_to_name(err));
    }
}

void panel_ota_rollback_now() {
    if (!panel_ota_is_pending_verify()) return;
    ESP_LOGE(tag, "event=ota_auto_rollback version=%s reason=health_timeout", PANEL_FW_VERSION);
    esp_ota_mark_app_invalid_rollback_and_reboot();
}

bool panel_ota_perform(const char *origin,
                       const char *path,
                       const char *token,
                       bool verify_tls,
                       const char *expected_sha256,
                       size_t expected_size,
                       PanelOtaProgressFn progress_cb,
                       char *err_out,
                       size_t err_cap) {
    if (!origin || !origin[0] || !path || !path[0] || !token || !token[0]) {
        set_err(err_out, err_cap, "Ongeldige OTA-parameters.");
        return false;
    }
    if (!valid_sha256_hex(expected_sha256)) {
        set_err(err_out, err_cap, "Ongeldige SHA-256 checksum van server.");
        return false;
    }

    const esp_partition_t *update_part = esp_ota_get_next_update_partition(nullptr);
    if (!update_part) {
        set_err(err_out, err_cap, "Geen dual-OTA partitie gevonden (eenmalige USB-flash vereist).");
        return false;
    }
    if (expected_size > 0 && expected_size > update_part->size) {
        set_err(err_out, err_cap, "Firmware is groter dan het OTA-slot.");
        return false;
    }

    char url[384];
    const int n = std::snprintf(url, sizeof(url), "%s%s", origin, path);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(url)) {
        set_err(err_out, err_cap, "OTA-URL te lang.");
        return false;
    }

    esp_http_client_config_t cfg{};
    cfg.url = url;
    cfg.method = HTTP_METHOD_GET;
    cfg.timeout_ms = 20000;
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 1024;
    cfg.disable_auto_redirect = true;
    const bool is_https = std::strncmp(origin, "https://", 8) == 0;
    if (is_https) {
        if (verify_tls) {
            cfg.crt_bundle_attach = esp_crt_bundle_attach;
        } else {
            cfg.skip_cert_common_name_check = true;
        }
    }

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        set_err(err_out, err_cap, "HTTP-client kon niet worden gestart.");
        return false;
    }

    uint8_t *buf = static_cast<uint8_t *>(
        heap_caps_malloc(ota_chunk_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!buf) buf = static_cast<uint8_t *>(heap_caps_malloc(ota_chunk_bytes, MALLOC_CAP_8BIT));
    if (!buf) {
        esp_http_client_cleanup(client);
        set_err(err_out, err_cap, "Onvoldoende geheugen voor OTA-buffer.");
        return false;
    }

    esp_ota_handle_t ota_handle = 0;
    bool ota_begun = false;
    bool ok = false;

    do {
        esp_http_client_set_header(client, "X-Home-Control-Token", token);
        esp_http_client_set_header(client, "X-HCC-Firmware", PANEL_FW_VERSION);

        if (progress_cb) progress_cb("downloading", 1, "Verbinden met Home Assistant...");

        const esp_err_t open_err = esp_http_client_open(client, 0);
        if (open_err != ESP_OK) {
            char msg[96];
            std::snprintf(msg, sizeof(msg), "Verbinding mislukt (%s).", esp_err_to_name(open_err));
            set_err(err_out, err_cap, msg);
            break;
        }

        const int64_t content_len = esp_http_client_fetch_headers(client);
        const int http_status = esp_http_client_get_status_code(client);
        if (http_status != 200) {
            char msg[96];
            std::snprintf(msg, sizeof(msg), "Firmware-download afgewezen (HTTP %d).", http_status);
            set_err(err_out, err_cap, msg);
            break;
        }

        const size_t total_expected =
            (content_len > 0) ? static_cast<size_t>(content_len) : expected_size;
        if (total_expected > 0 && total_expected > update_part->size) {
            set_err(err_out, err_cap, "Firmware overschrijdt partitiegrootte.");
            break;
        }

        const esp_err_t begin_err = esp_ota_begin(
            update_part,
            total_expected > 0 ? total_expected : OTA_WITH_SEQUENTIAL_WRITES,
            &ota_handle);
        if (begin_err != ESP_OK) {
            char msg[96];
            std::snprintf(msg, sizeof(msg), "OTA starten mislukt (%s).", esp_err_to_name(begin_err));
            set_err(err_out, err_cap, msg);
            break;
        }
        ota_begun = true;

        psa_hash_operation_t sha_op = PSA_HASH_OPERATION_INIT;
        if (psa_hash_setup(&sha_op, PSA_ALG_SHA_256) != PSA_SUCCESS) {
            set_err(err_out, err_cap, "SHA-256 initialisatie mislukt.");
            break;
        }

        size_t total_written = 0;
        uint8_t last_pct = 0;
        bool read_error = false;

        for (;;) {
            const int got = esp_http_client_read(client, reinterpret_cast<char *>(buf), ota_chunk_bytes);
            if (got < 0) {
                set_err(err_out, err_cap, "Netwerkfout tijdens downloaden.");
                read_error = true;
                break;
            }
            if (got == 0) break;

            if (total_written == 0 && buf[0] != 0xE9) {
                set_err(err_out, err_cap, "Ongeldig ESP32-image (header-fout).");
                read_error = true;
                break;
            }
            if (total_written + static_cast<size_t>(got) > update_part->size) {
                set_err(err_out, err_cap, "Download overschrijdt OTA-slot.");
                read_error = true;
                break;
            }

            if (psa_hash_update(&sha_op, buf, static_cast<size_t>(got)) != PSA_SUCCESS) {
                set_err(err_out, err_cap, "SHA-256 update mislukt.");
                read_error = true;
                break;
            }
            const esp_err_t werr = esp_ota_write(ota_handle, buf, static_cast<size_t>(got));
            if (werr != ESP_OK) {
                char msg[96];
                std::snprintf(msg, sizeof(msg), "Flash-schrijffout (%s).", esp_err_to_name(werr));
                set_err(err_out, err_cap, msg);
                read_error = true;
                break;
            }
            total_written += static_cast<size_t>(got);
            // Yield briefly so display DMA, Wi-Fi, and idle tasks stay responsive during flash writes.
            vTaskDelay(pdMS_TO_TICKS(2));

            if (total_expected > 0) {
                uint8_t pct = static_cast<uint8_t>((total_written * 95ULL) / total_expected);
                if (pct > 95) pct = 95;
                if (pct >= last_pct + 10 || pct == 95) {
                    last_pct = pct;
                    if (progress_cb) {
                        char pmsg[64];
                        std::snprintf(pmsg, sizeof(pmsg), "Flashen %u%% — blauwe flits is normaal, stroom aan laten",
                                      static_cast<unsigned>(pct));
                        progress_cb("downloading", pct, pmsg);
                    }
                }
            }
        }

        uint8_t digest_bin[32]{};
        size_t digest_len = 0;
        const bool hash_ok = (!read_error) &&
                             (psa_hash_finish(&sha_op, digest_bin, sizeof(digest_bin), &digest_len) == PSA_SUCCESS) &&
                             (digest_len == 32);
        psa_hash_abort(&sha_op);

        if (read_error) break;
        if (!hash_ok) {
            set_err(err_out, err_cap, "SHA-256 berekening mislukt.");
            break;
        }
        if (total_written < 65536 || (expected_size > 0 && total_written != expected_size)) {
            set_err(err_out, err_cap, "Onvolledige firmware-download.");
            break;
        }

        if (progress_cb) progress_cb("verifying", 97, "SHA-256 en image controleren...");

        char computed_hex[65]{};
        for (int i = 0; i < 32; ++i) {
            std::snprintf(computed_hex + i * 2, 3, "%02x", static_cast<unsigned>(digest_bin[i]));
        }
        if (!sha256_matches_ci(computed_hex, expected_sha256)) {
            ESP_LOGE(tag, "event=ota_sha_mismatch expected=%s got=%s", expected_sha256, computed_hex);
            set_err(err_out, err_cap, "SHA-256 controle mislukt! Update afgebroken.");
            break;
        }

        const esp_err_t end_err = esp_ota_end(ota_handle);
        ota_begun = false;
        if (end_err != ESP_OK) {
            char msg[96];
            std::snprintf(msg, sizeof(msg), "Image-verificatie mislukt (%s).", esp_err_to_name(end_err));
            set_err(err_out, err_cap, msg);
            break;
        }

        const esp_err_t boot_err = esp_ota_set_boot_partition(update_part);
        if (boot_err != ESP_OK) {
            char msg[96];
            std::snprintf(msg, sizeof(msg), "Boot-partitie instellen mislukt (%s).", esp_err_to_name(boot_err));
            set_err(err_out, err_cap, msg);
            break;
        }

        ESP_LOGI(tag, "event=ota_ready_reboot part=%s bytes=%zu sha256=%.12s",
                 update_part->label, total_written, computed_hex);
        if (progress_cb) progress_cb("rebooting", 100, "Update voltooid! Scherm herstart...");
        ok = true;
    } while (false);

    if (!ok && ota_begun) {
        esp_ota_abort(ota_handle);
    }
    heap_caps_free(buf);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return ok;
}
