#pragma once

#include <cstddef>
#include <cstdint>

/** Provisioning and dashboard states exposed to the LVGL task. */
enum class PanelStage { WifiSetup, WifiConnecting, HaLogin, HaConnecting, ProfileSelect, Claiming, Ready };

/** Dashboard groups, in their presentation order. */
enum class PanelGroup { Widget, Scene, Light, Switch, Device };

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

/** Energy circles (2-6 + layout), daily stats (0-4), flow, and individual meters (0-20). */
struct PanelEnergy {
    char layout[16];
    size_t circle_count;
    PanelEntity circles[6];
    size_t stat_count;
    PanelEntity stats[4];
    size_t device_count;
    PanelEntity devices[20];
    bool device_favorite[20];
    PanelEnergyFlow flow;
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
/** Queue a scoped room control action (toggle, set_brightness, set_kelvin, volume_set, etc.). */
bool panel_trigger_action(const char *entity_id, const char *action, int value = -1);
/** Queue an RGB color update for a color-capable light in the display's area. */
bool panel_trigger_rgb(const char *entity_id, uint8_t r, uint8_t g, uint8_t b);
/** Persist a new display rotation angle (0, 90, 180, 270) and reboot to apply it. */
bool panel_set_rotation(int degrees);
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
/** Forget saved configuration and restart the first-boot wizard. */
bool panel_reset_setup();
