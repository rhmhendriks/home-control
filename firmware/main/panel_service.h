#pragma once

#include <cstddef>
#include <cstdint>

/** Provisioning and dashboard states exposed to the LVGL task. */
enum class PanelStage { WifiSetup, WifiConnecting, HaLogin, HaConnecting, ProfileSelect, Claiming, Ready };

/** Dashboard groups, in their presentation order. */
enum class PanelGroup { Widget, Scene, Light, Switch, Energy, Media, Outlet, Sensor, Device };

/** Capability bitmask for Home Assistant light entities. */
constexpr uint8_t LIGHT_CAP_DIM = 1u << 0;
constexpr uint8_t LIGHT_CAP_CT = 1u << 1;
constexpr uint8_t LIGHT_CAP_COLOR = 1u << 2;

/** A scanned Wi-Fi access point offered in Step 1 of the wizard. */
struct PanelWifiNetwork {
    char ssid[33];
    int8_t rssi;
    bool open;
};

/** A claimable display profile returned by Home Assistant. */
struct PanelProfile {
    char id[65];
    char name[97];
    char area[97];
};

/** Bounded entity data rendered on the Home screen, including optional light capabilities. */
struct PanelEntity {
    char id[129];
    char name[97];
    char state[97];
    char unit[25];
    char scope[8];        // "live", "day", "week", "month", "year", or ""
    uint8_t light_caps;
    int8_t brightness;    // 1..100, or -1 if unknown
    uint16_t kelvin;      // current color_temp_kelvin, or 0
    uint16_t min_kelvin;  // per-entity min_color_temp_kelvin
    uint16_t max_kelvin;  // per-entity max_color_temp_kelvin
    uint8_t rgb[3];
    bool has_rgb;
    bool color_active;
    char art[16];
    char title[97];
    char artist[97];
};

/** Extended media metadata for a Home Assistant media_player entity. */
struct PanelMediaPlayer {
    PanelEntity base;
    char title[97];
    char artist[97];
    char art[16];
    int8_t volume; // 0..100, or -1 if unavailable
    bool muted;
    bool is_default;
    bool spotify_capable;
};

/** Playable Radio Browser station or Spotify playlist entry. */
struct PanelMediaItem {
    char id[193];
    char name[97];
    char type[49];
    char art[16];
    bool favorite;
};

/** Numeric values for the Energy page distribution diagram (null/absent flags kept explicit). */
struct PanelEnergyFlow {
    char period[10];           // "day", "week", "month", "year"
    bool has_grid_w;
    float grid_w;
    bool has_solar_w;
    float solar_w;
    bool has_home_w;
    float home_w;
    bool has_grid_kwh;
    float grid_kwh;
    bool has_solar_kwh;
    float solar_kwh;
    bool has_return_kwh;
    float return_kwh;
    bool has_solar_to_home_kwh;
    float solar_to_home_kwh;
    bool has_solar_to_grid_kwh;
    float solar_to_grid_kwh;
    bool has_home_kwh;
    float home_kwh;
    bool has_low_carbon_kwh;
    float low_carbon_kwh;
    bool has_cost_eur;
    float cost_eur;
    bool has_gas_m3;
    float gas_m3;
    bool has_water_m3;
    float water_m3;
};

/** HomeWizard-style proportional energy gauge (hero, optional solar mini-ring, secondary rings, or bars). */
struct PanelEnergyGauge {
    char id[129];
    char name[65];
    char state[33];
    char unit[17];
    char scope[8];
    float numeric;
    bool has_numeric;
    float goal;
    uint8_t progress;       // 0..100
    uint32_t color;         // 0xRRGGBB
    uint32_t import_color;  // 0xRRGGBB (hero)
    uint32_t export_color;  // 0xRRGGBB (hero)
    bool exporting;         // true when hero < 0 W
    bool enabled;           // true when solar_ring is active
    bool has_today_import;
    float today_import_kwh;
    bool has_today_export;
    float today_export_kwh;
};

/** Energy hero/solar/rings/bars (HomeWizard ambient), legacy circles/stats, flow, and individual meters (0-20). */
struct PanelEnergy {
    char layout[16];
    bool has_hero;
    PanelEnergyGauge hero;
    PanelEnergyGauge solar_ring;
    size_t ring_count;
    PanelEnergyGauge rings[5];
    size_t bar_count;
    PanelEnergyGauge bars[3];
    size_t circle_count;
    PanelEntity circles[6];
    size_t stat_count;
    PanelEntity stats[4];
    size_t device_count;
    PanelEntity devices[20];
    bool device_favorite[20];
    PanelEnergyFlow flow;
};

/** Summary of one Home Assistant Area shown in the Kamers room list. */
struct PanelRoomSummary {
    char id[65];
    char name[65];
    uint8_t lights_on;
    uint8_t lights_total;
    char temp[20];
    char humidity[16];
};

/** Summary of one Home Assistant Floor with up to 12 rooms for graphical floor selection. */
struct PanelFloorSummary {
    char id[65];
    char name[65];
    int8_t level;
    uint8_t lights_on;
    uint8_t room_count;
    PanelRoomSummary rooms[12];
};

/** Loaded Home-style controls for a selected room on the Kamers page. */
struct PanelRoomView {
    bool loaded;
    bool loading;
    char area_id[65];
    char area_name[97];
    bool has_media_player;
    PanelMediaPlayer media_player;
    size_t entity_count;
    PanelEntity entities[48];
    PanelGroup groups[48];
};

/** Local clock/date, weather, and agenda items synced from Home Assistant. */
struct PanelAgendaItem {
    char summary[65];
    char start[10];
    bool all_day;
    char calendar[33];
};

struct PanelAmbientContext {
    char time[8];
    char date[40];
    char timezone[33];
    bool has_weather;
    char weather_cond[33];
    char weather_temp[16];
    char weather_range[24];
    size_t agenda_count;
    PanelAgendaItem agenda[5];
};

/** One alarm_control_panel entity (supports both Ring and Tuya alarms simultaneously). */
struct PanelAlarmInfo {
    char id[129];
    char name[65];
    char state[24];
    uint8_t mode_mask; // bit0=home, bit1=away, bit2=night, bit3=vacation
};

/** One open/closed security binary_sensor. */
struct PanelSecuritySensor {
    char id[129];
    char name[65];
    char device_class[24];
    bool open;
};

/** Full security status shown on the Alarm page. */
struct PanelSecurityState {
    bool loaded;
    bool loading;
    size_t panel_count;
    PanelAlarmInfo panels[6];
    size_t sensor_count;
    PanelSecuritySensor sensors[16];
    uint8_t open_count;
    uint8_t user_count;
    char feedback[129];
    bool feedback_error;
};

/** One camera entity listed on the Camera's page. */
struct PanelCameraView {
    char id[129];
    char label[32];
    bool live;
};

struct PanelCameraInfo {
    char id[129];
    char name[65];
    char state[24];
    size_t view_count;
    PanelCameraView views[3];
};

/** OTA update directive attached by Home Assistant when a verified update is queued. */
struct PanelOtaDirective {
    bool pending;
    char version[25];
    char sha256[65];
    char url[193];
    size_t size;
};

/** A consistent copy of the current non-secret dashboard and wizard state. */
struct PanelSnapshot {
    uint32_t revision;
    PanelStage stage;
    char message[161];
    char origin[193];
    char wifi_ssid[33];
    bool wifi_connected;
    bool wifi_scanning;
    size_t wifi_network_count;
    PanelWifiNetwork wifi_networks[16];
    bool storage_encrypted;
    bool verify_tls;
    int rotation_degrees;
    bool has_remote_display;
    int remote_rotation_degrees;
    uint8_t brightness_pct;
    uint16_t idle_timeout_s;
    char timezone[33];
    char display_name[97];
    char area[97];
    bool stale;
    bool has_media_player;
    PanelMediaPlayer media_player;
    bool has_active_media;
    PanelMediaPlayer active_media;
    size_t media_player_count;
    PanelMediaPlayer media_players[16];
    bool spotify_ready;
    char spotify_message[129];
    char media_catalog_source[12];
    char media_catalog_filter[12];
    char media_catalog_country[12];
    char media_catalog_query[65];
    uint16_t media_catalog_page;
    uint16_t media_catalog_total_pages;
    uint16_t media_catalog_total_items;
    bool media_catalog_loading;
    bool media_catalog_ready;
    char media_catalog_message[129];
    char media_toast[129];
    size_t media_catalog_count;
    PanelMediaItem media_catalog[24];
    size_t profile_count;
    size_t entity_count;
    PanelProfile profiles[16];
    PanelEntity entities[72];
    PanelGroup groups[72];
    PanelEnergy energy;
    PanelAmbientContext ambient;
    PanelSecurityState security;
    bool cameras_loaded;
    bool cameras_loading;
    size_t camera_count;
    PanelCameraInfo cameras[8];
    uint32_t camera_snap_rev;
    bool floors_loaded;
    bool floors_loading;
    size_t floor_count;
    PanelFloorSummary floors[8];
    PanelRoomView room_view;
    PanelOtaDirective ota;
    char ota_latest_version[25];
    bool ota_update_available;
    bool ota_active;
    uint8_t ota_progress;
    char ota_version[25];
    char ota_message[129];
    bool capture_screenshot;
    bool upload_logs;
};

/** Start the asynchronous panel worker task before constructing the UI. */
bool panel_service_start();
/** Copy the current snapshot into caller-owned storage. */
void panel_get_snapshot(PanelSnapshot &out);
/** Queue a Wi-Fi access point scan without blocking the LVGL task. */
bool panel_scan_wifi();
/** Queue Wi-Fi credentials without blocking the LVGL task. */
bool panel_submit_wifi(const char *ssid, const char *password);
/** Queue Home Assistant URL, one-time pairing code, and optional TLS certificate verification. */
bool panel_submit_login(const char *url, const char *code, bool verify_tls = false);
/** Claim a display profile returned during the active pairing session. */
bool panel_choose_profile(const char *id);
/** Navigate back one step in the first-boot wizard. */
bool panel_wizard_back();
/** Fetch all alarm panels (Ring/Tuya) and open security sensors from Home Assistant. */
bool panel_fetch_security();
/** Send an alarm command (disarm/arm_home/arm_away/arm_night/arm_vacation) with mandatory 6-10 digit PIN. */
bool panel_alarm_command(const char *entity_id, const char *action, const char *pin_code);
/** Fetch the list of available cameras from Home Assistant. */
bool panel_fetch_cameras();
/** Fetch a live 320x180 RGB565 snapshot for a camera into PSRAM cache. */
bool panel_fetch_camera_snap(const char *entity_id);
/** Read a cached 320x180 RGB565 camera snapshot pointer from PSRAM (returns true when ready). */
bool panel_get_camera_snap(const char *entity_id, const uint8_t *&pixels_out, uint16_t &w_out, uint16_t &h_out);
/** Update display timezone (e.g. "Europe/Amsterdam") and sync to Home Assistant. */
bool panel_set_timezone(const char *tz_name);
/** Fetch Home Assistant floors and room summaries for the Kamers page. */
bool panel_fetch_rooms();
/** Fetch full Home-style controls for a chosen Home Assistant Area on the Kamers page. */
bool panel_fetch_room(const char *area_id);
/** Queue a scoped control action targeting a specific Home Assistant Area (Kamers page). */
bool panel_trigger_room_action(const char *area_id, const char *entity_id, const char *action, int value = -1);
/** Queue an RGB color update targeting a specific Home Assistant Area (Kamers page). */
bool panel_trigger_room_rgb(const char *area_id, const char *entity_id, uint8_t r, uint8_t g, uint8_t b);
/** Queue a scoped room control action (toggle, set_brightness, set_kelvin, volume_set, etc.). */
bool panel_trigger_action(const char *entity_id, const char *action, int value = -1);
/** Queue an RGB color update for a color-capable light in the display's area. */
bool panel_trigger_rgb(const char *entity_id, uint8_t r, uint8_t g, uint8_t b);
/** Persist a new display rotation angle (0, 90, 180, 270), sync to HA, and reboot to apply it. */
bool panel_set_rotation(int degrees);
/** Apply new LCD backlight brightness (10..100%) live and sync to Home Assistant. */
bool panel_set_brightness(int percent);
/** Apply new ambient idle timeout (15..600s) and sync to Home Assistant. */
bool panel_set_idle_timeout(int seconds);
/** Switch the active Home Assistant Energy period ("day", "week", "month", "year") and refresh. */
bool panel_set_energy_period(const char *period);
/** Load paginated Radio Browser (by country/query) or Spotify items into snapshot.media_catalog. */
bool panel_fetch_media_catalog(const char *source, const char *filter, const char *country = "NL",
                               int page = 1, const char *query = "");
/** Start playback of a Radio Browser or Spotify item on the chosen media_player. */
bool panel_play_media(const char *player_id, const char *media_id, const char *media_type);
/** Toggle a Radio Browser station's favorite flag in Home Assistant. */
bool panel_toggle_radio_favorite(const char *media_id, const char *name, const char *media_type, const char *art = "");
/** Look up a cached 80x80 RGB565 cover art buffer in PSRAM (returns slot index 0..11, or -1 while queuing fetch). */
int panel_get_cover_art(const char *art_key, const uint8_t *&pixels_out, uint16_t &width_out, uint16_t &height_out);
/** Request an immediate dashboard refresh from Home Assistant. */
bool panel_request_refresh();
/** Ask Home Assistant to check GitHub Releases for a newer firmware version now. */
bool panel_check_ota();
/** Ask Home Assistant to download/verify the latest firmware and start OTA update on this display. */
bool panel_start_ota();
/** Forget saved configuration and restart the first-boot wizard. */
bool panel_reset_setup();
