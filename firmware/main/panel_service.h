#pragma once

#include <cstddef>
#include <cstdint>

/** Provisioning and dashboard states exposed to the LVGL task. */
enum class PanelStage { WifiSetup, WifiConnecting, HaLogin, HaConnecting, ProfileSelect, Claiming, Ready };

/** Dashboard groups, in their presentation order. */
enum class PanelGroup { Widget, Light, Switch, Device };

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

/** Bounded entity data rendered on the Home screen. */
struct PanelEntity {
    char id[129];
    char name[97];
    char state[97];
    char unit[25];
};

/** Extended media metadata for the configured default room media player. */
struct PanelMediaPlayer {
    PanelEntity base;
    char title[97];
    char artist[97];
    int8_t volume; // 0..100, or -1 if unavailable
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
    char display_name[97];
    char area[97];
    bool stale;
    bool has_media_player;
    PanelMediaPlayer media_player;
    size_t profile_count;
    size_t entity_count;
    PanelProfile profiles[16];
    PanelEntity entities[72];
    PanelGroup groups[72];
};

/** Start the asynchronous panel worker task before constructing the UI. */
bool panel_service_start();
/** Copy the current snapshot into caller-owned storage. */
void panel_get_snapshot(PanelSnapshot &out);
/** Queue a Wi-Fi access point scan without blocking the LVGL task. */
bool panel_scan_wifi();
/** Queue Wi-Fi credentials without blocking the LVGL task. */
bool panel_submit_wifi(const char *ssid, const char *password);
/** Queue Home Assistant URL and one-time pairing code. */
bool panel_submit_login(const char *url, const char *code);
/** Claim a display profile returned during the active pairing session. */
bool panel_choose_profile(const char *id);
/** Navigate back one step in the first-boot wizard. */
bool panel_wizard_back();
/** Queue a scoped room control action (e.g. toggle light/switch, media play/pause/volume). */
bool panel_trigger_action(const char *entity_id, const char *action, int value = -1);
/** Request an immediate dashboard refresh from Home Assistant. */
bool panel_request_refresh();
/** Forget saved configuration and restart the first-boot wizard. */
bool panel_reset_setup();
