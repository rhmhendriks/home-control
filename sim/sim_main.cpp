#include "lvgl.h"
#include "panel_service.h"
#include "ui.h"
#include <SDL2/SDL.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace {
PanelSnapshot g_snap{};
int g_rot = 0; // 0 = portrait 800x1280, 90 = landscape 1280x800
bool g_quit = false;

void copy_s(char *dst, size_t cap, const char *src) {
    std::snprintf(dst, cap, "%s", src ? src : "");
}

void init_mock_snapshot() {
    g_snap = {};
    g_snap.stage = PanelStage::Ready;
    g_snap.revision = 1;
    g_snap.rotation_degrees = g_rot;
    g_snap.brightness_pct = 100;
    g_snap.idle_timeout_s = 120;
    copy_s(g_snap.timezone, sizeof(g_snap.timezone), "Europe/Amsterdam");
    copy_s(g_snap.display_name, sizeof(g_snap.display_name), "Woonkamer");
    copy_s(g_snap.area, sizeof(g_snap.area), "Woonkamer");
    copy_s(g_snap.message, sizeof(g_snap.message), "Simulator actief");

    // Ambient clock & weather
    copy_s(g_snap.ambient.time, sizeof(g_snap.ambient.time), "20:08");
    copy_s(g_snap.ambient.date, sizeof(g_snap.ambient.date), "zaterdag 19 december");
    g_snap.ambient.has_weather = true;
    copy_s(g_snap.ambient.weather_temp, sizeof(g_snap.ambient.weather_temp), "8.4 °C");
    copy_s(g_snap.ambient.weather_cond, sizeof(g_snap.ambient.weather_cond), "Half bewolkt");

    // Energy HomeWizard hero + solar + 2 rings + 2 cost bars + 2 favorites
    auto &en = g_snap.energy;
    copy_s(en.layout, sizeof(en.layout), "hw_left");
    en.has_hero = true;
    copy_s(en.hero.name, sizeof(en.hero.name), "Energie");
    copy_s(en.hero.state, sizeof(en.hero.state), "1096");
    copy_s(en.hero.unit, sizeof(en.hero.unit), "W");
    en.hero.has_numeric = true;
    en.hero.numeric = 1096.0f;
    en.hero.goal = 3000.0f;
    en.hero.progress = 37;
    en.hero.import_color = 0xEC4899;
    en.hero.export_color = 0x22C55E;
    en.hero.color = 0xEC4899;
    en.hero.has_today_export = true;
    en.hero.today_export_kwh = 0.0f;
    en.hero.has_today_import = true;
    en.hero.today_import_kwh = 13.2f;

    en.solar_ring.enabled = true;
    copy_s(en.solar_ring.name, sizeof(en.solar_ring.name), "Zon");
    copy_s(en.solar_ring.state, sizeof(en.solar_ring.state), "0");
    copy_s(en.solar_ring.unit, sizeof(en.solar_ring.unit), "W");
    en.solar_ring.has_numeric = true;
    en.solar_ring.numeric = 0.0f;
    en.solar_ring.goal = 2500.0f;
    en.solar_ring.progress = 0;
    en.solar_ring.color = 0xF59E0B;

    en.ring_count = 2;
    copy_s(en.rings[0].name, sizeof(en.rings[0].name), "Gas");
    copy_s(en.rings[0].state, sizeof(en.rings[0].state), "1.07");
    copy_s(en.rings[0].unit, sizeof(en.rings[0].unit), "m³");
    en.rings[0].goal = 5.0f;
    en.rings[0].progress = 21;
    en.rings[0].color = 0xF43F5E;

    copy_s(en.rings[1].name, sizeof(en.rings[1].name), "Warmtepomp Nu");
    copy_s(en.rings[1].state, sizeof(en.rings[1].state), "630");
    copy_s(en.rings[1].unit, sizeof(en.rings[1].unit), "W");
    en.rings[1].has_numeric = true;
    en.rings[1].numeric = 630.0f;
    en.rings[1].goal = 1000.0f;
    en.rings[1].progress = 63;
    en.rings[1].color = 0xA855F7;

    en.bar_count = 2;
    copy_s(en.bars[0].name, sizeof(en.bars[0].name), "Gas Kosten");
    copy_s(en.bars[0].state, sizeof(en.bars[0].state), "1.44");
    copy_s(en.bars[0].unit, sizeof(en.bars[0].unit), "€");
    en.bars[0].progress = 29;
    en.bars[0].color = 0xFB923C;

    copy_s(en.bars[1].name, sizeof(en.bars[1].name), "Electra Kosten");
    copy_s(en.bars[1].state, sizeof(en.bars[1].state), "3.70");
    copy_s(en.bars[1].unit, sizeof(en.bars[1].unit), "€");
    en.bars[1].progress = 37;
    en.bars[1].color = 0xEC4899;

    // Favorite energy devices
    en.device_count = 2;
    copy_s(en.devices[0].id, sizeof(en.devices[0].id), "sensor.droger_vermogen");
    copy_s(en.devices[0].name, sizeof(en.devices[0].name), "Droger Vermogen");
    copy_s(en.devices[0].state, sizeof(en.devices[0].state), "0.0");
    copy_s(en.devices[0].unit, sizeof(en.devices[0].unit), "W");
    en.device_favorite[0] = true;

    copy_s(en.devices[1].id, sizeof(en.devices[1].id), "sensor.tv_kast_vermogen");
    copy_s(en.devices[1].name, sizeof(en.devices[1].name), "TV, Modem, NAS, Radio Vermogen");
    copy_s(en.devices[1].state, sizeof(en.devices[1].state), "42.5");
    copy_s(en.devices[1].unit, sizeof(en.devices[1].unit), "W");
    en.device_favorite[1] = true;

    // Entities for Woonkamer (Widgets, Scenes, Lights, Outlets, Grouped Energy, Sensors)
    size_t idx = 0;
    auto add = [&](PanelGroup g, const char *id, const char *name, const char *state, const char *unit, int bri = -1) {
        PanelEntity &e = g_snap.entities[idx];
        e = {};
        copy_s(e.id, sizeof(e.id), id);
        copy_s(e.name, sizeof(e.name), name);
        copy_s(e.state, sizeof(e.state), state);
        copy_s(e.unit, sizeof(e.unit), unit);
        e.brightness = bri;
        g_snap.groups[idx++] = g;
    };
    add(PanelGroup::Widget, "sensor.temp", "Temperatuur", "19.7", "°C");
    add(PanelGroup::Widget, "sensor.hum", "Luchtvochtigheid", "65.9", "%");
    add(PanelGroup::Scene, "scene.sfeerlicht", "sfeerlicht", "scening", "");
    add(PanelGroup::Scene, "scene.woonkamer", "woonkamer licht", "scening", "");
    add(PanelGroup::Light, "light.achterkamer_1", "Achterkamer Licht 1", "on", "", 65);
    add(PanelGroup::Light, "light.kastlamp", "Kastlamp", "off", "", 10);
    add(PanelGroup::Outlet, "switch.kerstboom_plug", "Kerstboom stopcontact", "on", "");
    add(PanelGroup::Outlet, "switch.tv_plug", "TV kast stopcontact", "off", "");
    add(PanelGroup::Energy, "sensor.kerstboom_kwh", "Kerstboom Energieafname", "1.785", "kWh");
    add(PanelGroup::Energy, "sensor.kerstboom_w", "Kerstboom Vermogen", "21.1", "W");
    add(PanelGroup::Energy, "sensor.kerstboom_w1", "Kerstboom Vermogen fase 1", "21.1", "W");
    add(PanelGroup::Energy, "sensor.ups0_in", "Ups0 Ingangsspanning", "20.0", "V");
    add(PanelGroup::Energy, "sensor.ups0_out", "Ups0 Uitgangsspanning", "19.0", "V");
    add(PanelGroup::Sensor, "binary_sensor.deur", "Achterdeur", "off", "");
    g_snap.entity_count = idx;

    // Mock cameras
    g_snap.cameras_loaded = true;
    g_snap.camera_count = 2;
    copy_s(g_snap.cameras[0].id, sizeof(g_snap.cameras[0].id), "camera.voordeur");
    copy_s(g_snap.cameras[0].name, sizeof(g_snap.cameras[0].name), "Voordeur");
    g_snap.cameras[0].view_count = 2;
    copy_s(g_snap.cameras[0].views[0].id, sizeof(g_snap.cameras[0].views[0].id), "camera.voordeur");
    copy_s(g_snap.cameras[0].views[0].label, sizeof(g_snap.cameras[0].views[0].label), "Laatste opname");
    g_snap.cameras[0].views[0].live = false;
    copy_s(g_snap.cameras[0].views[1].id, sizeof(g_snap.cameras[0].views[1].id), "camera.voordeur_live");
    copy_s(g_snap.cameras[0].views[1].label, sizeof(g_snap.cameras[0].views[1].label), "Live-weergave");
    g_snap.cameras[0].views[1].live = true;

    copy_s(g_snap.cameras[1].id, sizeof(g_snap.cameras[1].id), "camera.achterdeur");
    copy_s(g_snap.cameras[1].name, sizeof(g_snap.cameras[1].name), "Achterdeur");
    g_snap.cameras[1].view_count = 2;
    copy_s(g_snap.cameras[1].views[0].id, sizeof(g_snap.cameras[1].views[0].id), "camera.achterdeur");
    copy_s(g_snap.cameras[1].views[0].label, sizeof(g_snap.cameras[1].views[0].label), "Laatste opname");
    g_snap.cameras[1].views[0].live = false;
    copy_s(g_snap.cameras[1].views[1].id, sizeof(g_snap.cameras[1].views[1].id), "camera.achterdeur_live");
    copy_s(g_snap.cameras[1].views[1].label, sizeof(g_snap.cameras[1].views[1].label), "Live-weergave");
    g_snap.cameras[1].views[1].live = true;

    // Mock alarm panels (Ring + Tuya)
    g_snap.security.loaded = true;
    g_snap.security.panel_count = 2;
    copy_s(g_snap.security.panels[0].id, sizeof(g_snap.security.panels[0].id), "alarm_control_panel.ring");
    copy_s(g_snap.security.panels[0].name, sizeof(g_snap.security.panels[0].name), "Ring Alarm");
    copy_s(g_snap.security.panels[0].state, sizeof(g_snap.security.panels[0].state), "disarmed");
    copy_s(g_snap.security.panels[1].id, sizeof(g_snap.security.panels[1].id), "alarm_control_panel.tuya");
    copy_s(g_snap.security.panels[1].name, sizeof(g_snap.security.panels[1].name), "Tuya Alarm");
    copy_s(g_snap.security.panels[1].state, sizeof(g_snap.security.panels[1].state), "armed_home");
}
} // namespace

// --- Mock panel_service implementation matching firmware/main/panel_service.h ---
extern "C" bool lvgl_display_lock(uint32_t) { return true; }
extern "C" void lvgl_display_unlock() {}

bool panel_service_start() { init_mock_snapshot(); return true; }
void panel_get_snapshot(PanelSnapshot &out) { out = g_snap; }
bool panel_scan_wifi() { return true; }
bool panel_submit_wifi(const char *, const char *) { return true; }
bool panel_submit_login(const char *, const char *, bool) { return true; }
bool panel_choose_profile(const char *) { return true; }
bool panel_wizard_back() { return true; }
bool panel_fetch_security() { return true; }
bool panel_alarm_command(const char *id, const char *action, const char *pin) {
    if (!pin || std::strlen(pin) < 6) {
        copy_s(g_snap.security.feedback, sizeof(g_snap.security.feedback), "Minimaal 6 cijfers verplicht (sim).");
        g_snap.security.feedback_error = true;
    } else {
        for (size_t i = 0; i < g_snap.security.panel_count; ++i) {
            if (!id || !id[0] || std::strcmp(g_snap.security.panels[i].id, id) == 0) {
                copy_s(g_snap.security.panels[i].state, sizeof(g_snap.security.panels[i].state),
                       std::strcmp(action, "alarm_disarm") == 0 ? "disarmed" : "armed_away");
            }
        }
        copy_s(g_snap.security.feedback, sizeof(g_snap.security.feedback), "Alarm status bijgewerkt (sim).");
        g_snap.security.feedback_error = false;
    }
    ++g_snap.revision;
    return true;
}
bool panel_fetch_cameras() { return true; }
bool panel_fetch_camera_snap(const char *) { return true; }
bool panel_get_camera_snap(const char *, const uint8_t *&px, uint16_t &w, uint16_t &h) {
    px = nullptr; w = 0; h = 0; return false;
}
bool panel_assist_ask(const char *) { return true; }
bool panel_set_timezone(const char *tz) {
    copy_s(g_snap.timezone, sizeof(g_snap.timezone), tz);
    ++g_snap.revision;
    return true;
}
bool panel_request_refresh() { ++g_snap.revision; return true; }
bool panel_trigger_action(const char *id, const char *action, int value) {
    for (size_t i = 0; i < g_snap.entity_count; ++i) {
        if (std::strcmp(g_snap.entities[i].id, id) == 0) {
            if (std::strcmp(action, "toggle") == 0) {
                const bool on = std::strcmp(g_snap.entities[i].state, "on") == 0;
                copy_s(g_snap.entities[i].state, sizeof(g_snap.entities[i].state), on ? "off" : "on");
            } else if (std::strcmp(action, "brightness") == 0 && value >= 0) {
                g_snap.entities[i].brightness = value;
                copy_s(g_snap.entities[i].state, sizeof(g_snap.entities[i].state), value > 0 ? "on" : "off");
            }
            ++g_snap.revision;
            return true;
        }
    }
    return true;
}
bool panel_trigger_rgb(const char *, uint8_t, uint8_t, uint8_t) { return true; }
bool panel_set_energy_period(const char *) { return true; }
bool panel_toggle_energy_favorite(const char *) { return true; }
bool panel_fetch_media_catalog(const char *, const char *, const char *, int, const char *) { return true; }
bool panel_play_media(const char *, const char *, const char *) { return true; }
bool panel_select_media_player(const char *) { return true; }
bool panel_toggle_radio_favorite(const char *, const char *, const char *, const char *) { return true; }
int panel_get_cover_art(const char *, const uint8_t *&px, uint16_t &w, uint16_t &h) {
    px = nullptr; w = 0; h = 0; return 0;
}
bool panel_fetch_rooms() { return true; }
bool panel_fetch_room(const char *) { return true; }
bool panel_trigger_room_action(const char *, const char *, const char *, int) { return true; }
bool panel_trigger_room_rgb(const char *, const char *, uint8_t, uint8_t, uint8_t) { return true; }
bool panel_set_rotation(int deg) {
    g_rot = (deg == 90 || deg == 270) ? 90 : 0;
    g_snap.rotation_degrees = g_rot;
    std::printf("[sim] rotation -> %d (restart with --landscape / --portrait to resize window)\n", g_rot);
    return true;
}
bool panel_set_brightness(int pct) { g_snap.brightness_pct = static_cast<uint8_t>(pct); ++g_snap.revision; return true; }
bool panel_set_idle_timeout(int s) { g_snap.idle_timeout_s = static_cast<uint16_t>(s); ++g_snap.revision; return true; }
bool panel_check_ota() { return true; }
bool panel_start_ota() { return true; }
bool panel_reset_setup() { init_mock_snapshot(); return true; }

int main(int argc, char **argv) {
    int win_w = 800, win_h = 1280;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--landscape") == 0) {
            win_w = 1280; win_h = 800; g_rot = 90;
        } else if (std::strcmp(argv[i], "--portrait") == 0) {
            win_w = 800; win_h = 1280; g_rot = 0;
        }
    }
    init_mock_snapshot();
    lv_init();
    lv_display_t *disp = lv_sdl_window_create(win_w, win_h);
    lv_sdl_window_set_title(disp, "Home Control Simulator (macOS)");
    lv_sdl_mouse_create();
    lv_sdl_mousewheel_create();
    lv_sdl_keyboard_create();

    ui_init();
    std::printf("[sim] Started %dx%d (%s). Close window or Ctrl+C to exit.\n",
                win_w, win_h, g_rot == 90 ? "landscape" : "portrait");

    while (!g_quit) {
        const uint32_t delay = lv_timer_handler();
        SDL_Delay(delay > 20 ? 20 : (delay < 4 ? 4 : delay));
    }
    return 0;
}
