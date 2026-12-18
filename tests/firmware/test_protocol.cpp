#include "panel_protocol.h"
#include <cassert>
#include <cstring>

int main() {
    // Origin normalization: allow both http:// and https://, strip trailing slash, reject paths/bad ports.
    char origin[193]{};
    assert(panel_normalize_origin("http://192.168.1.10:8123/", origin, sizeof(origin)));
    assert(std::strcmp(origin, "http://192.168.1.10:8123") == 0);
    assert(panel_normalize_origin("  https://ha.example.com  ", origin, sizeof(origin)));
    assert(std::strcmp(origin, "https://ha.example.com") == 0);
    assert(!panel_normalize_origin("ftp://192.168.1.10", origin, sizeof(origin)));
    assert(!panel_normalize_origin("http://192.168.1.10:8123/api", origin, sizeof(origin)));
    assert(!panel_normalize_origin("http://192.168.1.10:99999", origin, sizeof(origin)));

    // Pairing code normalization: ignore hyphens/spaces, uppercase, reject ambiguous chars (0/O/1/I/L).
    char code[16]{};
    assert(panel_normalize_pairing_code("ab3d-ef7h", code, sizeof(code)));
    assert(std::strcmp(code, "AB3DEF7H") == 0);
    assert(panel_normalize_pairing_code("AB3D EF7H", code, sizeof(code)));
    assert(std::strcmp(code, "AB3DEF7H") == 0);
    assert(!panel_normalize_pairing_code("AB0D-EF7H", code, sizeof(code)));
    assert(!panel_normalize_pairing_code("SHORT", code, sizeof(code)));

    // Profile list parsing.
    PanelSnapshot snap{};
    char session[97]{};
    const char *profiles_json =
        R"({"session":"abcdefghijklmnop123456","profiles":[{"id":"prof_1","name":"Woonkamer paneel","area":"Woonkamer"}]})";
    assert(panel_parse_profiles(profiles_json, session, sizeof(session), snap));
    assert(std::strcmp(session, "abcdefghijklmnop123456") == 0);
    assert(snap.profile_count == 1);
    assert(std::strcmp(snap.profiles[0].name, "Woonkamer paneel") == 0);
    assert(std::strcmp(snap.profiles[0].area, "Woonkamer") == 0);

    // Token parsing.
    char token[97]{};
    assert(panel_parse_token(R"({"token":"12345678901234567890123456"})", token, sizeof(token)));
    assert(std::strcmp(token, "12345678901234567890123456") == 0);
    assert(!panel_parse_token(R"({"token":"short"})", token, sizeof(token)));

    // Dashboard parsing with media player, widgets, scenes, capability-aware lights, switches, devices.
    const char *dash_json = R"({
        "name": "Woonkamer paneel",
        "area": "Woonkamer",
        "media_player": {"id":"media_player.nest","name":"Nest Mini","state":"playing","unit":null,"title":"NPO Radio 2","artist":"Live","volume":45,"muted":false,"is_default":true},
        "media": {
            "default_player": "media_player.nest",
            "active_player": {"id":"media_player.nest","name":"Nest Mini","state":"playing","unit":null,"title":"NPO Radio 2","artist":"Live","volume":45,"muted":false,"is_default":true},
            "players": [
                {"id":"media_player.nest","name":"Nest Mini","state":"playing","unit":null,"title":"NPO Radio 2","artist":"Live","volume":45,"muted":false,"is_default":true},
                {"id":"media_player.soundbar","name":"Soundbar","state":"idle","unit":null,"volume":30,"muted":true,"is_default":false}
            ],
            "spotify_ready": true,
            "spotify_message": "Verbonden"
        },
        "widgets": [{"id":"sensor.temp","name":"Temperatuur","state":"21.4","unit":"C"}],
        "scenes": [{"id":"scene.filmavond","name":"Filmavond","state":"ready","unit":null}],
        "lights": [{"id":"light.plafond","name":"Plafondlamp","state":"on","unit":null,"can_dim":true,"can_ct":true,"can_color":true,"brightness":75,"kelvin":3000,"min_kelvin":2000,"max_kelvin":6500,"rgb":[255,180,110],"color_active":false}],
        "switches": [{"id":"switch.koffie","name":"Koffie","state":"off","unit":null}],
        "devices": [{"id":"binary_sensor.deur","name":"Voordeur","state":"off","unit":null}],
        "energy": {
            "layout": "grid_3",
            "circles": [
                {"id":"sensor.p1","name":"Net","state":"592","unit":"W","scope":"live"},
                {"id":"sensor.gas","name":"Gas","state":"0.59","unit":"m³","scope":"day"}
            ],
            "stats": [{"id":"sensor.day","name":"Vandaag","state":"8.4","unit":"kWh","scope":"day"}],
            "devices": [
                {"id":"sensor.plug1","name":"Warmtepomp","state":"120","unit":"W","favorite":true},
                {"id":"sensor.plug2","name":"Media","state":"45","unit":"W","favorite":false}
            ],
            "flow": {"period":"week","grid_w":592.0,"solar_w":82.0,"home_w":674.0,"grid_kwh":11.6,"solar_kwh":3.0,"return_kwh":1.0,"solar_to_home_kwh":2.0,"solar_to_grid_kwh":1.0,"home_kwh":13.6,"low_carbon_kwh":7.67,"cost_eur":2.14,"gas_m3":0.59,"water_m3":0.35}
        }
    })";
    assert(panel_parse_dashboard(dash_json, snap));
    assert(std::strcmp(snap.display_name, "Woonkamer paneel") == 0);
    assert(snap.has_media_player);
    assert(std::strcmp(snap.media_player.title, "NPO Radio 2") == 0);
    assert(snap.media_player.volume == 45);
    assert(snap.entity_count == 5);
    assert(snap.groups[0] == PanelGroup::Widget);
    assert(snap.groups[1] == PanelGroup::Scene);
    assert(snap.groups[2] == PanelGroup::Light);
    assert((snap.entities[2].light_caps & (LIGHT_CAP_DIM | LIGHT_CAP_CT | LIGHT_CAP_COLOR)) ==
           (LIGHT_CAP_DIM | LIGHT_CAP_CT | LIGHT_CAP_COLOR));
    assert(snap.entities[2].brightness == 75);
    assert(snap.entities[2].kelvin == 3000);
    assert(snap.entities[2].min_kelvin == 2000);
    assert(snap.entities[2].max_kelvin == 6500);
    assert(snap.entities[2].has_rgb && snap.entities[2].rgb[0] == 255 && snap.entities[2].rgb[1] == 180);
    assert(snap.groups[3] == PanelGroup::Switch);
    assert(snap.groups[4] == PanelGroup::Device);
    assert(std::strcmp(snap.energy.layout, "grid_3") == 0);
    assert(snap.energy.circle_count == 2);
    assert(std::strcmp(snap.energy.circles[1].scope, "day") == 0);
    assert(snap.energy.stat_count == 1);
    assert(snap.energy.device_count == 2);
    assert(snap.energy.device_favorite[0] && !snap.energy.device_favorite[1]);
    assert(std::strcmp(snap.energy.flow.period, "week") == 0);
    assert(snap.energy.flow.has_grid_w && snap.energy.flow.grid_w > 591.0f);
    assert(snap.energy.flow.has_home_w && snap.energy.flow.home_w > 673.0f);
    assert(snap.energy.flow.has_low_carbon_kwh && snap.energy.flow.low_carbon_kwh > 7.6f);
    assert(snap.energy.flow.has_home_kwh && snap.energy.flow.home_kwh > 13.5f);
    assert(snap.energy.flow.has_water_m3 && snap.energy.flow.water_m3 > 0.34f);
    assert(snap.has_active_media && std::strcmp(snap.active_media.base.id, "media_player.nest") == 0);
    assert(snap.media_player_count == 2 && snap.media_players[1].muted);
    assert(snap.spotify_ready);

    // Media catalog parsing (Radio Browser / Spotify) with country, pagination, search & cover art keys.
    const char *cat_json = R"JSON({
        "source": "radio",
        "filter": "all",
        "country": "NL",
        "query": "npo",
        "page": 2,
        "total_pages": 5,
        "total_items": 48,
        "ready": true,
        "message": "Radio Browser (NL) · 48 resultaten voor 'npo'",
        "items": [
            {"id":"media-source://radio_browser/1","name":"NPO Radio 2","type":"audio/mpeg","art":"a1b2c3d4e5f6","favorite":true},
            {"id":"media-source://radio_browser/2","name":"Qmusic","type":"audio/mpeg","favorite":false}
        ]
    })JSON";
    assert(panel_parse_media_catalog(cat_json, snap));
    assert(std::strcmp(snap.media_catalog_source, "radio") == 0);
    assert(std::strcmp(snap.media_catalog_country, "NL") == 0);
    assert(std::strcmp(snap.media_catalog_query, "npo") == 0);
    assert(snap.media_catalog_page == 2 && snap.media_catalog_total_pages == 5 && snap.media_catalog_total_items == 48);
    assert(snap.media_catalog_ready && snap.media_catalog_count == 2);
    assert(std::strcmp(snap.media_catalog[0].art, "a1b2c3d4e5f6") == 0);
    assert(snap.media_catalog[0].favorite && !snap.media_catalog[1].favorite);

    // HomeWizard ambient energy gauges (hero export, solar mini-ring, rings, bars) + synced display settings.
    const char *hw_json = R"JSON({
        "name": "Woonkamer",
        "area": "Woonkamer",
        "display": {"rotation": 90, "brightness": 75, "idle_timeout_s": 120},
        "widgets": [],
        "lights": [],
        "switches": [],
        "devices": [],
        "energy": {
            "layout": "hero_center",
            "hero": {
                "id": "sensor.p1", "name": "Energie", "state": "1250", "unit": "W",
                "numeric": -1250.0, "goal": 5000.0, "progress": 25, "exporting": true,
                "color": "#22C55E", "import_color": "#A855F7", "export_color": "#22C55E",
                "today_import_kwh": 14.5, "today_export_kwh": 11.8
            },
            "solar_ring": {
                "enabled": true, "id": "sensor.pv", "name": "Zon", "state": "2100", "unit": "W",
                "numeric": 2100.0, "goal": 3000.0, "progress": 70, "color": "#F59E0B"
            },
            "rings": [
                {"id": "sensor.water", "name": "Water", "state": "315", "unit": "L", "scope": "day", "numeric": 315.0, "goal": 500.0, "progress": 63, "color": "#38BDF8"},
                {"id": "sensor.gas", "name": "Gas", "state": "8.40", "unit": "m³", "scope": "day", "numeric": 8.4, "goal": 10.0, "progress": 84, "color": "#F43F5E"}
            ],
            "bars": [
                {"id": "sensor.cost", "name": "Kosten", "state": "12.67", "unit": "€", "scope": "day", "numeric": 12.67, "goal": 20.0, "progress": 63, "color": "#E2E8F0"}
            ]
        },
        "ota_available": {"latest": "v0.2.1", "has_update": true},
        "ota": {
            "version": "v0.2.1",
            "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
            "size": 2050000,
            "url": "/api/home_control_center/ota/firmware.bin?sha=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
        }
    })JSON";
    assert(panel_parse_dashboard(hw_json, snap));
    assert(snap.has_remote_display && snap.remote_rotation_degrees == 90);
    assert(snap.brightness_pct == 75 && snap.idle_timeout_s == 120);
    assert(std::strcmp(snap.energy.layout, "hero_center") == 0);
    assert(snap.energy.has_hero && snap.energy.hero.exporting && snap.energy.hero.progress == 25);
    assert(snap.energy.hero.color == 0x22C55E && snap.energy.hero.has_today_export && snap.energy.hero.today_export_kwh > 11.7f);
    assert(snap.energy.solar_ring.enabled && snap.energy.solar_ring.progress == 70 && snap.energy.solar_ring.color == 0xF59E0B);
    assert(snap.energy.ring_count == 2 && snap.energy.rings[0].progress == 63 && snap.energy.rings[1].color == 0xF43F5E);
    assert(snap.energy.bar_count == 1 && snap.energy.bars[0].progress == 63);
    assert(snap.ota_update_available && std::strcmp(snap.ota_latest_version, "v0.2.1") == 0);
    assert(snap.ota.pending && std::strcmp(snap.ota.version, "v0.2.1") == 0 && snap.ota.size == 2050000);

    // Kamers: HA floors/rooms summary + selected room Home-style detail parsing.
    const char *floors_json = R"JSON({
        "floors": [
            {
                "id": "begane_grond", "name": "Begane grond", "level": 0, "lights_on": 2,
                "rooms": [
                    {"id": "living", "name": "Woonkamer", "lights_on": 2, "lights_total": 4, "temp": "21.5 °C", "humidity": "48 %"},
                    {"id": "kitchen", "name": "Keuken", "lights_on": 0, "lights_total": 2}
                ]
            }
        ]
    })JSON";
    assert(panel_parse_floors_rooms(floors_json, snap));
    assert(snap.floor_count == 1 && snap.floors[0].level == 0 && snap.floors[0].lights_on == 2);
    assert(snap.floors[0].room_count == 2 && std::strcmp(snap.floors[0].rooms[0].temp, "21.5 °C") == 0);

    const char *room_json = R"JSON({
        "area_id": "kitchen",
        "area": "Keuken",
        "media_player": {"id":"media_player.kitchen","name":"Keukenspeaker","state":"idle","volume":35},
        "widgets": [{"id":"sensor.k_temp","name":"Temperatuur","state":"19.8","unit":"°C"}],
        "scenes": [{"id":"scene.koken","name":"Koken","state":"ready"}],
        "lights": [{"id":"light.keuken","name":"Keukenlamp","state":"on","can_dim":true,"brightness":80}],
        "switches": [{"id":"switch.koffie","name":"Koffie","state":"off"}],
        "devices": []
    })JSON";
    PanelRoomView rv{};
    assert(panel_parse_room_detail(room_json, rv));
    assert(rv.loaded && std::strcmp(rv.area_id, "kitchen") == 0 && rv.has_media_player);
    assert(rv.entity_count == 4 && rv.groups[2] == PanelGroup::Light && rv.entities[2].brightness == 80);

    // Multi-alarm (Ring & Tuya) security parsing + cameras list parsing.
    const char *sec_json = R"JSON({
        "panels": [
            {"id":"alarm_control_panel.ring","name":"Ring Alarm","state":"disarmed","modes":["armed_home","armed_away"]},
            {"id":"alarm_control_panel.tuya","name":"Tuya Alarm","state":"armed_night","modes":["armed_home","armed_away","armed_night"]}
        ],
        "sensors": [
            {"id":"binary_sensor.voordeur","name":"Voordeur","device_class":"door","open":true}
        ],
        "open_count": 1,
        "user_count": 3,
        "last_user": "Ronald"
    })JSON";
    PanelSecurityState sec{};
    assert(panel_parse_security(sec_json, sec));
    assert(sec.loaded && sec.panel_count == 2 && sec.user_count == 3 && sec.open_count == 1);
    assert(std::strcmp(sec.panels[0].name, "Ring Alarm") == 0);
    assert(std::strcmp(sec.panels[1].state, "armed_night") == 0);
    assert(sec.sensor_count == 1 && sec.sensors[0].open);

    const char *cam_json = R"JSON({"cameras":[{"id":"camera.front","name":"Voordeur","state":"idle"}]})JSON";
    assert(panel_parse_cameras(cam_json, snap));
    assert(snap.camera_count == 1 && std::strcmp(snap.cameras[0].id, "camera.front") == 0);
    return 0;
}
