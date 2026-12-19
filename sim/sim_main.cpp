#include "lvgl.h"
#include "cJSON.h"
#include "panel_protocol.h"
#include "panel_service.h"
#include "ui.h"
#include <SDL2/SDL.h>
#include <curl/curl.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

namespace {
std::mutex g_mtx;
PanelSnapshot g_snap{};
PanelSnapshot g_scratch{};
std::string g_origin;
std::string g_token;
std::string g_session_token;
bool g_verify_tls = false;
int g_rot = 0;
std::string g_period = "day";
std::atomic<bool> g_quit{false};
std::atomic<bool> g_mock_mode{false};

struct SimCmd {
    enum Type {
        Refresh, SubmitLogin, ChooseProfile, Action, Rgb, SetPeriod, ToggleFav,
        FetchRooms, FetchRoom, RoomAction, RoomRgb, FetchSecurity, AlarmCmd,
        FetchCameras, FetchCamSnap, FetchMediaCatalog, PlayMedia, SelectPlayer,
        ToggleRadioFav, AssistAsk, SetTimezone, SetBrightness, SetIdle, Reset
    } type;
    std::string a1, a2, a3, a4, a5;
    int val = 0;
    uint8_t r = 0, g = 0, b = 0;
    bool flag = false;
};

std::mutex g_cmd_mtx;
std::queue<SimCmd> g_cmds;

struct CamSlot {
    std::string id;
    std::vector<uint8_t> pixels;
    uint16_t w = 320, h = 180;
    uint32_t last_used = 0;
};
CamSlot g_cams[4];
uint32_t g_cam_clock = 0;
std::atomic<bool> g_cam_busy{false};

void copy_s(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    std::snprintf(dst, cap, "%s", src ? src : "");
}

std::string config_path() {
    const char *home = std::getenv("HOME");
    return std::string(home ? home : "/tmp") + "/.home_control_sim.cfg";
}

void save_creds() {
    FILE *f = std::fopen(config_path().c_str(), "w");
    if (!f) return;
    std::fprintf(f, "%s\n%s\n%d\n%d\n", g_origin.c_str(), g_token.c_str(), g_verify_tls ? 1 : 0, g_rot);
    std::fclose(f);
}

bool load_creds() {
    FILE *f = std::fopen(config_path().c_str(), "r");
    if (!f) return false;
    char l1[256]{}, l2[256]{}, l3[16]{}, l4[16]{};
    const bool ok = std::fgets(l1, sizeof(l1), f) && std::fgets(l2, sizeof(l2), f);
    if (std::fgets(l3, sizeof(l3), f)) g_verify_tls = (std::atoi(l3) != 0);
    if (std::fgets(l4, sizeof(l4), f)) g_rot = std::atoi(l4);
    std::fclose(f);
    if (!ok) return false;
    auto trim = [](char *s) {
        size_t n = std::strlen(s);
        while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = '\0';
    };
    trim(l1); trim(l2);
    if (!l1[0] || !l2[0]) return false;
    g_origin = l1;
    g_token = l2;
    return true;
}

size_t curl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    auto *out = static_cast<std::string *>(userdata);
    out->append(static_cast<const char *>(ptr), size * nmemb);
    return size * nmemb;
}

int http_req(const std::string &origin, const std::string &route,
             const std::string *json_body, const std::string &token,
             std::string &resp_out, bool verify_tls) {
    resp_out.clear();
    CURL *c = curl_easy_init();
    if (!c) return 0;
    std::string url = origin + route;
    struct curl_slist *hdrs = nullptr;
    if (!token.empty()) {
        hdrs = curl_slist_append(hdrs, ("X-Home-Control-Token: " + token).c_str());
    }
    hdrs = curl_slist_append(hdrs, "X-HCC-Firmware: v0.5.5-sim");
    if (json_body) {
        hdrs = curl_slist_append(hdrs, "Content-Type: application/json");
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, json_body->c_str());
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(json_body->size()));
    }
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &resp_out);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 12L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, verify_tls ? 1L : 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, verify_tls ? 2L : 0L);
    const CURLcode rc = curl_easy_perform(c);
    long status = 0;
    if (rc == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(c);
    return static_cast<int>(status);
}

std::string url_enc(const std::string &s) {
    CURL *c = curl_easy_init();
    if (!c) return s;
    char *e = curl_easy_escape(c, s.c_str(), static_cast<int>(s.size()));
    std::string out = e ? e : s;
    if (e) curl_free(e);
    curl_easy_cleanup(c);
    return out;
}

void enqueue_cmd(SimCmd cmd) {
    std::lock_guard<std::mutex> lk(g_cmd_mtx);
    g_cmds.push(std::move(cmd));
}

void do_fetch_dashboard() {
    if (g_origin.empty() || g_token.empty()) return;
    std::string body;
    const int st = http_req(g_origin, "/api/home_control_center/dashboard?period=" + g_period,
                            nullptr, g_token, body, g_verify_tls);
    if (st == 401) {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_snap.stage = PanelStage::HaLogin;
        copy_s(g_snap.message, sizeof(g_snap.message), "Token verlopen — koppel opnieuw.");
        ++g_snap.revision;
        return;
    }
    if (st != 200) {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_snap.stale = true;
        copy_s(g_snap.message, sizeof(g_snap.message), "Home Assistant niet bereikbaar.");
        ++g_snap.revision;
        return;
    }
    g_scratch = {};
    if (!panel_parse_dashboard(body.c_str(), g_scratch)) return;

    std::lock_guard<std::mutex> lk(g_mtx);
    g_snap.stage = PanelStage::Ready;
    g_snap.stale = false;
    copy_s(g_snap.display_name, sizeof(g_snap.display_name), g_scratch.display_name);
    copy_s(g_snap.area, sizeof(g_snap.area), g_scratch.area);
    g_snap.has_media_player = g_scratch.has_media_player;
    g_snap.media_player = g_scratch.media_player;
    g_snap.has_active_media = g_scratch.has_active_media;
    g_snap.active_media = g_scratch.active_media;
    g_snap.media_player_count = g_scratch.media_player_count;
    for (size_t i = 0; i < g_scratch.media_player_count && i < 16; ++i)
        g_snap.media_players[i] = g_scratch.media_players[i];
    g_snap.entity_count = g_scratch.entity_count;
    for (size_t i = 0; i < g_scratch.entity_count && i < 72; ++i) {
        g_snap.entities[i] = g_scratch.entities[i];
        g_snap.groups[i] = g_scratch.groups[i];
    }
    g_snap.energy = g_scratch.energy;
    g_snap.ambient = g_scratch.ambient;
    if (g_scratch.timezone[0]) copy_s(g_snap.timezone, sizeof(g_snap.timezone), g_scratch.timezone);
    if (g_scratch.has_remote_display) {
        g_snap.brightness_pct = g_scratch.brightness_pct;
        g_snap.idle_timeout_s = g_scratch.idle_timeout_s;
    }
    ++g_snap.revision;
}

void do_action(const std::string &id, const std::string &action, int val, const std::string &area = "") {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "entity_id", id.c_str());
    cJSON_AddStringToObject(o, "action", action.c_str());
    if (val >= 0) cJSON_AddNumberToObject(o, "value", val);
    if (!area.empty()) cJSON_AddStringToObject(o, "area", area.c_str());
    cJSON_AddStringToObject(o, "period", g_period.c_str());
    char *s = cJSON_PrintUnformatted(o);
    std::string payload = s ? s : "{}";
    cJSON_free(s);
    cJSON_Delete(o);
    std::string body;
    http_req(g_origin, "/api/home_control_center/action", &payload, g_token, body, g_verify_tls);
    do_fetch_dashboard();
}

void worker_loop() {
    auto next_poll = std::chrono::steady_clock::now();
    while (!g_quit.load()) {
        SimCmd cmd{};
        bool has_cmd = false;
        {
            std::lock_guard<std::mutex> lk(g_cmd_mtx);
            if (!g_cmds.empty()) {
                cmd = std::move(g_cmds.front());
                g_cmds.pop();
                has_cmd = true;
            }
        }
        if (has_cmd) {
            std::string body;
            switch (cmd.type) {
            case SimCmd::Refresh:
                do_fetch_dashboard();
                break;
            case SimCmd::SubmitLogin: {
                g_origin = cmd.a1;
                while (!g_origin.empty() && g_origin.back() == '/') g_origin.pop_back();
                g_verify_tls = cmd.flag;
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "code", cmd.a2.c_str());
                char *s = cJSON_PrintUnformatted(o);
                std::string payload = s ? s : "{}";
                cJSON_free(s);
                cJSON_Delete(o);
                const int st = http_req(g_origin, "/api/home_control_center/pair/session",
                                        &payload, "", body, g_verify_tls);
                if (st == 200) {
                    std::lock_guard<std::mutex> lk(g_mtx);
                    g_scratch = {};
                    char sess[128]{};
                    if (panel_parse_profiles(body.c_str(), sess, sizeof(sess), g_scratch)) {
                        g_session_token = sess;
                        g_snap.profile_count = g_scratch.profile_count;
                        for (size_t i = 0; i < g_scratch.profile_count && i < 16; ++i)
                            g_snap.profiles[i] = g_scratch.profiles[i];
                        g_snap.stage = PanelStage::ProfileSelect;
                        copy_s(g_snap.message, sizeof(g_snap.message), "Kies een schermprofiel.");
                    }
                    ++g_snap.revision;
                } else {
                    std::lock_guard<std::mutex> lk(g_mtx);
                    copy_s(g_snap.message, sizeof(g_snap.message), "Koppelen mislukt (controleer URL/code).");
                    ++g_snap.revision;
                }
                break;
            }
            case SimCmd::ChooseProfile: {
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "session", g_session_token.c_str());
                cJSON_AddStringToObject(o, "profile_id", cmd.a1.c_str());
                char *s = cJSON_PrintUnformatted(o);
                std::string payload = s ? s : "{}";
                cJSON_free(s);
                cJSON_Delete(o);
                const int st = http_req(g_origin, "/api/home_control_center/pair/claim",
                                        &payload, "", body, g_verify_tls);
                if (st == 200) {
                    char tok[256]{};
                    if (panel_parse_token(body.c_str(), tok, sizeof(tok))) {
                        g_token = tok;
                        save_creds();
                        std::printf("[sim] Paired and saved to %s\n", config_path().c_str());
                        do_fetch_dashboard();
                    }
                }
                break;
            }
            case SimCmd::Action:
                do_action(cmd.a1, cmd.a2, cmd.val);
                break;
            case SimCmd::RoomAction:
                do_action(cmd.a2, cmd.a3, cmd.val, cmd.a1);
                break;
            case SimCmd::SetPeriod:
                g_period = cmd.a1;
                do_fetch_dashboard();
                break;
            case SimCmd::ToggleFav:
                do_action(cmd.a1, "toggle_energy_favorite", -1);
                break;
            case SimCmd::FetchRooms:
                if (http_req(g_origin, "/api/home_control_center/rooms", nullptr, g_token, body, g_verify_tls) == 200) {
                    g_scratch = {};
                    if (panel_parse_floors_rooms(body.c_str(), g_scratch)) {
                        std::lock_guard<std::mutex> lk(g_mtx);
                        g_snap.floors_loaded = true;
                        g_snap.floors_loading = false;
                        g_snap.floor_count = g_scratch.floor_count;
                        for (size_t i = 0; i < g_scratch.floor_count && i < 8; ++i)
                            g_snap.floors[i] = g_scratch.floors[i];
                        ++g_snap.revision;
                    }
                }
                break;
            case SimCmd::FetchRoom:
                if (http_req(g_origin, "/api/home_control_center/room?area=" + url_enc(cmd.a1),
                             nullptr, g_token, body, g_verify_tls) == 200) {
                    g_scratch = {};
                    PanelRoomView rv{};
                    if (panel_parse_room_detail(body.c_str(), rv)) {
                        std::lock_guard<std::mutex> lk(g_mtx);
                        g_snap.room_view = rv;
                        g_snap.room_view.loading = false;
                        ++g_snap.revision;
                    }
                }
                break;
            case SimCmd::FetchSecurity:
                if (http_req(g_origin, "/api/home_control_center/security", nullptr, g_token, body, g_verify_tls) == 200) {
                    g_scratch = {};
                    PanelSecurityState sec{};
                    if (panel_parse_security(body.c_str(), sec)) {
                        std::lock_guard<std::mutex> lk(g_mtx);
                        g_snap.security = sec;
                        g_snap.security.loaded = true;
                        g_snap.security.loading = false;
                        ++g_snap.revision;
                    }
                }
                break;
            case SimCmd::AlarmCmd: {
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "entity_id", cmd.a1.c_str());
                cJSON_AddStringToObject(o, "action", cmd.a2.c_str());
                cJSON_AddStringToObject(o, "code", cmd.a3.c_str());
                char *s = cJSON_PrintUnformatted(o);
                std::string payload = s ? s : "{}";
                cJSON_free(s);
                cJSON_Delete(o);
                const int st = http_req(g_origin, "/api/home_control_center/action", &payload, g_token, body, g_verify_tls);
                std::lock_guard<std::mutex> lk(g_mtx);
                copy_s(g_snap.security.feedback, sizeof(g_snap.security.feedback),
                       st == 200 ? "Alarm opdracht uitgevoerd." : "Code geweigerd of mislukt.");
                g_snap.security.feedback_error = (st != 200);
                ++g_snap.revision;
                break;
            }
            case SimCmd::FetchCameras:
                if (http_req(g_origin, "/api/home_control_center/cameras", nullptr, g_token, body, g_verify_tls) == 200) {
                    g_scratch = {};
                    if (panel_parse_cameras(body.c_str(), g_scratch)) {
                        std::lock_guard<std::mutex> lk(g_mtx);
                        g_snap.cameras_loaded = true;
                        g_snap.cameras_loading = false;
                        g_snap.camera_count = g_scratch.camera_count;
                        for (size_t i = 0; i < g_scratch.camera_count && i < 8; ++i)
                            g_snap.cameras[i] = g_scratch.cameras[i];
                        ++g_snap.revision;
                    }
                }
                break;
            case SimCmd::FetchCamSnap: {
                const int st = http_req(g_origin,
                                        "/api/home_control_center/camera/snap?entity_id=" + url_enc(cmd.a1) + "&w=320&h=180&fmt=rgb565&live=1",
                                        nullptr, g_token, body, g_verify_tls);
                if (st == 200 && body.size() == 320u * 180u * 2u) {
                    std::lock_guard<std::mutex> lk(g_mtx);
                    int target = 0;
                    uint32_t lru = UINT32_MAX;
                    for (int i = 0; i < 4; ++i) {
                        if (g_cams[i].id == cmd.a1) { target = i; break; }
                        if (g_cams[i].last_used < lru) { lru = g_cams[i].last_used; target = i; }
                    }
                    g_cams[target].id = cmd.a1;
                    g_cams[target].pixels.assign(body.begin(), body.end());
                    g_cams[target].last_used = ++g_cam_clock;
                    ++g_snap.camera_snap_rev;
                    ++g_snap.revision;
                } else {
                    std::printf("[sim] cam_snap_failed entity=%s http=%d bytes=%zu\n",
                                cmd.a1.c_str(), st, body.size());
                }
                g_cam_busy.store(false);
                break;
            }
            case SimCmd::SetTimezone: {
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "entity_id", "display");
                cJSON_AddStringToObject(o, "action", "update_display_settings");
                cJSON_AddStringToObject(o, "timezone", cmd.a1.c_str());
                char *s = cJSON_PrintUnformatted(o);
                std::string payload = s ? s : "{}";
                cJSON_free(s);
                cJSON_Delete(o);
                http_req(g_origin, "/api/home_control_center/action", &payload, g_token, body, g_verify_tls);
                do_fetch_dashboard();
                break;
            }
            case SimCmd::Reset:
                g_token.clear();
                std::remove(config_path().c_str());
                {
                    std::lock_guard<std::mutex> lk(g_mtx);
                    g_snap.stage = PanelStage::HaLogin;
                    copy_s(g_snap.message, sizeof(g_snap.message), "Voer HA URL en koppelcode in.");
                    ++g_snap.revision;
                }
                break;
            default:
                break;
            }
            continue;
        }

        const auto now = std::chrono::steady_clock::now();
        if (!g_mock_mode.load() && !g_token.empty() && now >= next_poll) {
            do_fetch_dashboard();
            next_poll = now + std::chrono::seconds(5);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}
} // namespace

// --- panel_service implementation wired to live HA worker ---
extern "C" bool lvgl_display_lock(uint32_t) { return true; }
extern "C" void lvgl_display_unlock() {}

bool panel_service_start() { return true; }
void panel_get_snapshot(PanelSnapshot &out) {
    std::lock_guard<std::mutex> lk(g_mtx);
    out = g_snap;
}
bool panel_scan_wifi() { return true; }
bool panel_submit_wifi(const char *, const char *) { return true; }
bool panel_submit_login(const char *url, const char *code, bool verify_tls) {
    SimCmd c{SimCmd::SubmitLogin};
    c.a1 = url ? url : "";
    c.a2 = code ? code : "";
    c.flag = verify_tls;
    enqueue_cmd(std::move(c));
    return true;
}
bool panel_choose_profile(const char *id) {
    SimCmd c{SimCmd::ChooseProfile};
    c.a1 = id ? id : "";
    enqueue_cmd(std::move(c));
    return true;
}
bool panel_wizard_back() {
    std::lock_guard<std::mutex> lk(g_mtx);
    g_snap.stage = PanelStage::HaLogin;
    ++g_snap.revision;
    return true;
}
bool panel_fetch_security() { enqueue_cmd({SimCmd::FetchSecurity}); return true; }
bool panel_alarm_command(const char *id, const char *action, const char *pin) {
    SimCmd c{SimCmd::AlarmCmd};
    c.a1 = id ? id : ""; c.a2 = action ? action : ""; c.a3 = pin ? pin : "";
    enqueue_cmd(std::move(c));
    return true;
}
bool panel_fetch_cameras() { enqueue_cmd({SimCmd::FetchCameras}); return true; }
bool panel_fetch_camera_snap(const char *entity_id) {
    if (!entity_id || !entity_id[0] || g_cam_busy.exchange(true)) return false;
    SimCmd c{SimCmd::FetchCamSnap};
    c.a1 = entity_id;
    enqueue_cmd(std::move(c));
    return true;
}
bool panel_get_camera_snap(const char *id, const uint8_t *&px, uint16_t &w, uint16_t &h) {
    std::lock_guard<std::mutex> lk(g_mtx);
    for (int i = 0; i < 4; ++i) {
        if (g_cams[i].id == id && !g_cams[i].pixels.empty()) {
            px = g_cams[i].pixels.data();
            w = g_cams[i].w;
            h = g_cams[i].h;
            return true;
        }
    }
    px = nullptr; w = 0; h = 0; return false;
}
bool panel_assist_ask(const char *) { return true; }
bool panel_set_timezone(const char *tz) {
    SimCmd c{SimCmd::SetTimezone}; c.a1 = tz ? tz : "Europe/Amsterdam";
    enqueue_cmd(std::move(c));
    return true;
}
bool panel_request_refresh() { enqueue_cmd({SimCmd::Refresh}); return true; }
bool panel_trigger_action(const char *id, const char *action, int value) {
    SimCmd c{SimCmd::Action}; c.a1 = id ? id : ""; c.a2 = action ? action : ""; c.val = value;
    enqueue_cmd(std::move(c));
    return true;
}
bool panel_trigger_rgb(const char *, uint8_t, uint8_t, uint8_t) { return true; }
bool panel_set_energy_period(const char *p) {
    SimCmd c{SimCmd::SetPeriod}; c.a1 = p ? p : "day";
    enqueue_cmd(std::move(c));
    return true;
}
bool panel_toggle_energy_favorite(const char *id) {
    SimCmd c{SimCmd::ToggleFav}; c.a1 = id ? id : "";
    enqueue_cmd(std::move(c));
    return true;
}
bool panel_fetch_media_catalog(const char *, const char *, const char *, int, const char *) { return true; }
bool panel_play_media(const char *, const char *, const char *) { return true; }
bool panel_select_media_player(const char *) { return true; }
bool panel_toggle_radio_favorite(const char *, const char *, const char *, const char *) { return true; }
int panel_get_cover_art(const char *, const uint8_t *&px, uint16_t &w, uint16_t &h) {
    px = nullptr; w = 0; h = 0; return 0;
}
bool panel_fetch_rooms() { enqueue_cmd({SimCmd::FetchRooms}); return true; }
bool panel_fetch_room(const char *area) {
    SimCmd c{SimCmd::FetchRoom}; c.a1 = area ? area : "";
    enqueue_cmd(std::move(c));
    return true;
}
bool panel_trigger_room_action(const char *area, const char *id, const char *action, int val) {
    SimCmd c{SimCmd::RoomAction}; c.a1 = area ? area : ""; c.a2 = id ? id : ""; c.a3 = action ? action : ""; c.val = val;
    enqueue_cmd(std::move(c));
    return true;
}
bool panel_trigger_room_rgb(const char *, const char *, uint8_t, uint8_t, uint8_t) { return true; }
bool panel_set_rotation(int deg) {
    g_rot = (deg == 90 || deg == 270) ? 90 : 0;
    g_snap.rotation_degrees = g_rot;
    save_creds();
    return true;
}
bool panel_set_brightness(int pct) { g_snap.brightness_pct = static_cast<uint8_t>(pct); ++g_snap.revision; return true; }
bool panel_set_idle_timeout(int s) { g_snap.idle_timeout_s = static_cast<uint16_t>(s); ++g_snap.revision; return true; }
bool panel_check_ota() { return true; }
bool panel_start_ota() { return true; }
bool panel_reset_setup() { enqueue_cmd({SimCmd::Reset}); return true; }

int main(int argc, char **argv) {
    int win_w = 1280, win_h = 800;
    g_rot = 90;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--portrait") == 0) {
            win_w = 800; win_h = 1280; g_rot = 0;
        } else if (std::strcmp(argv[i], "--landscape") == 0) {
            win_w = 1280; win_h = 800; g_rot = 90;
        } else if (std::strcmp(argv[i], "--url") == 0 && i + 1 < argc) {
            g_origin = argv[++i];
        } else if (std::strcmp(argv[i], "--reset") == 0) {
            std::remove(config_path().c_str());
        }
    }

    curl_global_init(CURL_GLOBAL_DEFAULT);
    const bool has_saved = load_creds();
    g_snap = {};
    g_snap.rotation_degrees = g_rot;
    g_snap.brightness_pct = 100;
    g_snap.idle_timeout_s = 120;
    if (has_saved) {
        g_snap.stage = PanelStage::Ready;
        copy_s(g_snap.message, sizeof(g_snap.message), "Verbinden met Home Assistant...");
        std::printf("[sim] Loaded saved HA session: %s\n", g_origin.c_str());
    } else {
        g_snap.stage = PanelStage::HaLogin;
        copy_s(g_snap.message, sizeof(g_snap.message),
               "Voer je HA URL en koppelcode in (Home Control -> Scherm koppelen).");
        std::printf("[sim] No saved session yet — showing pairing wizard.\n");
    }

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(win_w, win_h);
    lv_sdl_window_set_title(disp, "Home Control Simulator — LIVE HA");
    lv_sdl_mouse_create();
    lv_sdl_mousewheel_create();
    lv_sdl_keyboard_create();

    std::thread worker(worker_loop);
    ui_init();

    while (!g_quit.load()) {
        const uint32_t delay = lv_timer_handler();
        SDL_Delay(delay > 20 ? 20 : (delay < 4 ? 4 : delay));
    }
    worker.join();
    curl_global_cleanup();
    return 0;
}
