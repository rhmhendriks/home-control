#include "ui.h"
#include "display.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_enc.h"
#include "esp_log.h"
#include "lvgl.h"
#include "navigation.h"
#include "panel_ota.h"
#include "panel_service.h"
#include "ui_fonts.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr uint32_t default_idle_ms = 60000;
constexpr uint32_t col_bg = 0x101114;
constexpr uint32_t col_nav = 0x151619;
constexpr uint32_t col_card = 0x1A1D22;
constexpr uint32_t col_card_border = 0x262A31;
constexpr uint32_t col_active_bg = 0x1E2E2B;
constexpr uint32_t col_accent = 0x98CBBD;
constexpr uint32_t col_text = 0xF5F5F7;
constexpr uint32_t col_muted = 0x9EA3AE;
constexpr uint32_t col_warn_bg = 0x33241E;
constexpr uint32_t col_warn_text = 0xE8B49A;

constexpr struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} color_presets[] = {
    {0xFF, 0x64, 0x64}, {0xFF, 0xB9, 0x6A}, {0xFF, 0xE8, 0xA6}, {0xA2, 0xD4, 0xA0}, {0x72, 0xCD, 0xD4},
    {0x7B, 0x9F, 0xE6}, {0xAC, 0x91, 0xEB}, {0xED, 0x9C, 0xCE}, {0x4A, 0x6C, 0xF7}, {0xFF, 0xFF, 0xFF},
};

Page current = Page::Ambient;
uint32_t last_touch;
lv_obj_t *root;
// Snapshot lives in PSRAM to keep internal SRAM free for DMA, Wi-Fi, and LVGL.
PanelSnapshot *snapshot_ptr;
#define snapshot (*snapshot_ptr)
bool snapshot_valid;
bool wizard_seen;
bool reset_confirm;
bool show_password;
bool slider_dragging;
bool pending_rerender;
char selected_ssid[33]{};
char dialog_light_id[129]{};
bool dialog_color_mode;
int energy_tab;            // 0 = Energieverdeling, 1 = Apparaten
int energy_period_idx = 1; // 0 = Nu, 1 = Vandaag, 2 = Week, 3 = Maand, 4 = Jaar
enum class MediaDialog : uint8_t { None, Volume, Cast, Source };
MediaDialog active_media_dialog = MediaDialog::None;
char media_dialog_player_id[129]{};
char selected_media_player_id[129]{};
int media_tab;             // 0 = Radio, 1 = Spotify, 2 = Nu spelend
int radio_filter = 0;      // 0 = Favorieten (tiles), 1 = Zenders (all country stations)
int radio_country_idx = 0; // 0=NL, 1=BE, 2=DE, 3=GB, 4=US, 5=FR, 6=POPULAR
int media_page_num = 1;    // 1-based server-side API page
char media_search_buf[65]{};
int selected_floor_idx = -1; // -1 = graphical floor picker
char selected_room_id[65]{};
bool other_devices_expanded = false; // foldable "Overige apparaten" section
lv_obj_t *ota_bar_obj = nullptr;
lv_obj_t *ota_pct_lbl = nullptr;
lv_obj_t *ota_msg_lbl = nullptr;
bool ota_overlay_mounted = false;
int selected_alarm_idx = 0;
char alarm_pin_buf[12]{};
char alarm_pending_action[24]{};
char alarm_local_msg[96]{};
lv_image_dsc_t cam_dsc_pool[4]{};
char cam_dsc_ids[4][129]{};
int selected_cam_idx = 0;
bool media_search_kb_open;
lv_obj_t *media_search_field;
bool media_catalog_requested;
bool render_scheduled;

constexpr const char *radio_country_codes[7] = {"NL", "BE", "DE", "GB", "US", "FR", "POPULAR"};
constexpr const char *radio_country_options =
    "Nederland (NL)\nBelgië (BE)\nDuitsland (DE)\nVK (GB)\nVS (US)\nFrankrijk (FR)\nPopulair";

lv_image_dsc_t art_dsc_pool[32]{};

struct FlowDotAnim {
    lv_obj_t *obj;
    const lv_point_precise_t *pts;
    uint32_t count;
    int diam;
    float phase;
    float speed;
};
FlowDotAnim flow_dots[5]{};
size_t flow_dot_count;
bool ha_use_https = true;
bool ha_verify_tls = false;
bool ha_ip_keypad = true;
bool ha_form_synced = false;
char ha_host_buf[160]{};
char ha_port_buf[8] = "8123";
char ha_code_buf[9]{};
lv_obj_t *status_label;
lv_obj_t *first_field;
lv_obj_t *port_field;
lv_obj_t *secret_field;
lv_obj_t *code_boxes[8]{};
lv_obj_t *code_labels[8]{};
lv_obj_t *wifi_list;
lv_obj_t *keyboard;

constexpr lv_buttonmatrix_ctrl_t k1 = static_cast<lv_buttonmatrix_ctrl_t>(1);
constexpr lv_buttonmatrix_ctrl_t k2 = static_cast<lv_buttonmatrix_ctrl_t>(2);

// Custom IP/Port numeric keypad (LV_KEYBOARD_MODE_USER_1)
const char *const ip_kb_map[] = {
    "1", "2", "3", LV_SYMBOL_BACKSPACE, "\n",
    "4", "5", "6", ".", "\n",
    "7", "8", "9", "0", ""
};
const lv_buttonmatrix_ctrl_t ip_kb_ctrl[] = {
    k1, k1, k1, k1,
    k1, k1, k1, k1,
    k1, k1, k1, k1
};

// Custom Pairing Code keypad containing all 32 valid unambiguous code characters (LV_KEYBOARD_MODE_USER_2)
// Alphabet: ABCDEFGHJKLMNPQRSTUVWXYZ23456789 (excludes only ambiguous 0, 1, I, O)
const char *const code_kb_map[] = {
    "2", "3", "4", "5", "6", "7", "8", "9", LV_SYMBOL_BACKSPACE, "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "Z", "X", "C", "V", "B", "N", "M", ""
};
const lv_buttonmatrix_ctrl_t code_kb_ctrl[] = {
    k1, k1, k1, k1, k1, k1, k1, k1, k2,
    k1, k1, k1, k1, k1, k1, k1, k1,
    k1, k1, k1, k1, k1, k1, k1, k1, k1,
    k1, k1, k1, k1, k1, k1, k1
};

/** Forward declaration for pairing box focus updater. */
void refresh_code_boxes(bool focused);
/** Ensure the active Radio Browser or Spotify catalog is loaded for Media / Source popup. */
void ensure_media_catalog(bool force = false);

/** Rebuild the active page immediately (never call synchronously from an LVGL click callback). */
void render_now();

/** Coalesced async render callback executed safely after LVGL finishes unwinding input events. */
void deferred_render_cb(void *) {
    render_scheduled = false;
    if (!slider_dragging) {
        render_now();
    } else {
        pending_rerender = true;
    }
}

/** Schedule a safe deferred UI rebuild for the next LVGL cycle. */
void render() {
    if (render_scheduled) return;
    render_scheduled = true;
    lv_async_call(deferred_render_cb, nullptr);
}

/** Record touch activity for the ambient timeout. */
void activity(lv_event_t *) { last_touch = lv_tick_get(); }

/** Handle navigation from a sidebar/bottom-bar button, moon icon, or the ambient background. */
void select_page(lv_event_t *event) {
    last_touch = lv_tick_get();
    reset_confirm = false;
    dialog_light_id[0] = '\0';
    active_media_dialog = MediaDialog::None;
    media_search_kb_open = false;
    current = static_cast<Page>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    if (current == Page::Media) ensure_media_catalog(false);
    if (current == Page::Rooms) {
        selected_floor_idx = -1;
        selected_room_id[0] = '\0';
        panel_fetch_rooms();
    }
    if (current == Page::Alarm) {
        alarm_pin_buf[0] = '\0';
        alarm_pending_action[0] = '\0';
        alarm_local_msg[0] = '\0';
        panel_fetch_security();
    }
    if (current == Page::Cameras) {
        selected_cam_idx = 0;
        panel_fetch_cameras();
    }
    ESP_LOGI("ui", "event=navigate page=%s", page_title(current));
    render();
}

/** Style a transparent layout container. */
void clear_box(lv_obj_t *obj) {
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
}

/** Style a dark surface card with optional active accent highlight. */
void style_card(lv_obj_t *obj, bool active = false) {
    lv_obj_set_style_bg_color(obj, lv_color_hex(active ? col_active_bg : col_card), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(active ? col_accent : col_card_border), 0);
    lv_obj_set_style_radius(obj, 14, 0);
    lv_obj_set_style_pad_all(obj, 14, 0);
    lv_obj_set_scrollable(obj, false);
}

/** Create a foreground label at the requested font size and color. */
lv_obj_t *text(lv_obj_t *parent, const char *value, const lv_font_t *font = &ui_font_16,
               uint32_t hex = col_text) {
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, value ? value : "");
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(hex), 0);
    return label;
}

/** Create a vertically laid-out container of the given dimensions. */
lv_obj_t *column(lv_obj_t *parent, int width, int height, int gap = 12) {
    lv_obj_t *box = lv_obj_create(parent);
    clear_box(box);
    lv_obj_set_size(box, width, height);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(box, gap, 0);
    return box;
}

/** Create a horizontally laid-out container. */
lv_obj_t *row(lv_obj_t *parent, int width, int height, int gap = 12) {
    lv_obj_t *box = lv_obj_create(parent);
    clear_box(box);
    lv_obj_set_size(box, width, height);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(box, gap, 0);
    return box;
}

/** Create a styled button with centered label. */
lv_obj_t *button(lv_obj_t *parent, const char *caption, lv_event_cb_t callback,
                 void *arg = nullptr, bool primary = true) {
    lv_obj_t *obj = lv_button_create(parent);
    lv_obj_set_height(obj, 46);
    lv_obj_set_style_radius(obj, 12, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(primary ? 0x294A44 : 0x22262D), 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(primary ? col_accent : col_card_border), 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_add_event_cb(obj, callback, LV_EVENT_CLICKED, arg);
    lv_obj_center(text(obj, caption, &ui_font_16, col_text));
    return obj;
}

/** Create a circular power toggle button matching the prototype tile design. */
lv_obj_t *power_button(lv_obj_t *parent, bool active, lv_event_cb_t callback, void *arg) {
    lv_obj_t *obj = lv_button_create(parent);
    lv_obj_set_size(obj, 44, 44);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(active ? 0x294A44 : 0x23272F), 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(active ? col_accent : col_card_border), 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_add_event_cb(obj, callback, LV_EVENT_CLICKED, arg);
    lv_obj_center(text(obj, LV_SYMBOL_POWER, &ui_font_16, active ? col_accent : col_text));
    return obj;
}

/** Create a minimalist turquoise-accent slider. */
lv_obj_t *accent_slider(lv_obj_t *parent, int min_v, int max_v, int val) {
    lv_obj_t *sl = lv_slider_create(parent);
    lv_slider_set_range(sl, min_v, max_v);
    lv_slider_set_value(sl, val, LV_ANIM_OFF);
    lv_obj_set_height(sl, 10);
    lv_obj_set_style_bg_color(sl, lv_color_hex(0x2C3038), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(col_accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(col_text), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sl, 5, LV_PART_KNOB);
    return sl;
}

/** Style a wizard text input field. */
lv_obj_t *input_field(lv_obj_t *parent, const char *placeholder, const char *initial,
                      bool secret, lv_event_cb_t on_focus) {
    lv_obj_t *ta = lv_textarea_create(parent);
    lv_obj_set_width(ta, LV_PCT(100));
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_placeholder_text(ta, placeholder);
    if (initial && initial[0]) lv_textarea_set_text(ta, initial);
    lv_textarea_set_password_mode(ta, secret);
    lv_obj_set_style_bg_color(ta, lv_color_hex(0x181B20), 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(col_text), 0);
    lv_obj_set_style_text_font(ta, &ui_font_16, 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(col_card_border), 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(col_accent), LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 1, 0);
    lv_obj_set_style_radius(ta, 10, 0);
    lv_obj_add_event_cb(ta, on_focus, LV_EVENT_FOCUSED, nullptr);
    lv_obj_add_event_cb(ta, on_focus, LV_EVENT_CLICKED, nullptr);
    return ta;
}

/** Attach the on-screen keyboard to the tapped text field and select matching keypad mode. */
void focus_field(lv_event_t *event) {
    lv_obj_t *target = static_cast<lv_obj_t *>(lv_event_get_target(event));
    if (keyboard && target) {
        lv_keyboard_set_textarea(keyboard, target);
        if (snapshot.stage == PanelStage::HaLogin) {
            if (target == port_field) {
                lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_USER_1);
                refresh_code_boxes(false);
            } else if (target == first_field) {
                lv_keyboard_set_mode(keyboard, ha_ip_keypad ? LV_KEYBOARD_MODE_USER_1
                                                            : LV_KEYBOARD_MODE_TEXT_LOWER);
                refresh_code_boxes(false);
            } else if (target == secret_field) {
                lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_USER_2);
                refresh_code_boxes(true);
            }
        }
    }
    last_touch = lv_tick_get();
}

/** Update the 8 visual pairing-code boxes from ha_code_buf and highlight the active cursor slot. */
void refresh_code_boxes(bool focused) {
    const size_t len = std::strlen(ha_code_buf);
    for (size_t i = 0; i < 8; ++i) {
        if (!code_boxes[i] || !code_labels[i]) continue;
        char ch[2] = {i < len ? ha_code_buf[i] : '\0', '\0'};
        lv_label_set_text(code_labels[i], ch);
        const bool active = focused && (i == len || (len == 8 && i == 7));
        const bool filled = (i < len);
        lv_obj_set_style_border_color(code_boxes[i],
                                      lv_color_hex(active ? col_accent : (filled ? 0x456B64 : col_card_border)), 0);
        lv_obj_set_style_border_width(code_boxes[i], active ? 2 : 1, 0);
        lv_obj_set_style_bg_color(code_boxes[i], lv_color_hex(filled ? 0x1B2624 : 0x181B20), 0);
    }
}

/** Sanitize backing pairing-code textarea into 8 unambiguous uppercase characters. */
void code_changed_cb(lv_event_t *) {
    if (!secret_field) return;
    const char *raw = lv_textarea_get_text(secret_field);
    char cleaned[9]{};
    size_t out = 0;
    constexpr char valid[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    for (const char *p = raw; p && *p && out < 8; ++p) {
        char c = (*p >= 'a' && *p <= 'z') ? static_cast<char>(*p - ('a' - 'A')) : *p;
        if (std::strchr(valid, c)) cleaned[out++] = c;
    }
    cleaned[out] = '\0';
    std::strcpy(ha_code_buf, cleaned);
    if (std::strcmp(raw, cleaned) != 0) {
        lv_textarea_set_text(secret_field, cleaned);
    }
    refresh_code_boxes(true);
    last_touch = lv_tick_get();
}

/** Focus the 8-box pairing code input and switch keyboard to the 32-char pairing keypad. */
void focus_code_boxes(lv_event_t *) {
    if (keyboard && secret_field) {
        lv_keyboard_set_textarea(keyboard, secret_field);
        lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_USER_2);
    }
    refresh_code_boxes(true);
    last_touch = lv_tick_get();
}

/** Save live host/port inputs before re-rendering Step 2 toggles. */
void sync_ha_inputs() {
    if (first_field) std::snprintf(ha_host_buf, sizeof(ha_host_buf), "%s", lv_textarea_get_text(first_field));
    if (port_field) std::snprintf(ha_port_buf, sizeof(ha_port_buf), "%s", lv_textarea_get_text(port_field));
}

/** Toggle http:// vs https:// in Step 2. */
void select_scheme_cb(lv_event_t *event) {
    sync_ha_inputs();
    ha_use_https = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)) != 0;
    if (!ha_use_https) ha_verify_tls = false;
    render();
    last_touch = lv_tick_get();
}

/** Toggle HTTPS certificate verification in Step 2. */
void toggle_verify_cb(lv_event_t *) {
    sync_ha_inputs();
    ha_verify_tls = !ha_verify_tls;
    render();
    last_touch = lv_tick_get();
}

/** Switch Host/IP keyboard between IP/Port keypad (123) and full QWERTY (ABC). */
void select_kb_mode_cb(lv_event_t *event) {
    sync_ha_inputs();
    ha_ip_keypad = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)) != 0;
    render();
    last_touch = lv_tick_get();
}

/** Split an existing origin (e.g. https://192.168.1.10:8123) into scheme, host, and port once. */
void preload_ha_origin() {
    if (ha_form_synced || !snapshot.origin[0]) return;
    ha_form_synced = true;
    const char *p = snapshot.origin;
    if (std::strncmp(p, "https://", 8) == 0) {
        ha_use_https = true;
        p += 8;
    } else if (std::strncmp(p, "http://", 7) == 0) {
        ha_use_https = false;
        p += 7;
    }
    const char *colon = std::strchr(p, ':');
    if (colon) {
        const size_t hlen = static_cast<size_t>(colon - p);
        const size_t copy_len = hlen < sizeof(ha_host_buf) - 1 ? hlen : sizeof(ha_host_buf) - 1;
        std::memcpy(ha_host_buf, p, copy_len);
        ha_host_buf[copy_len] = '\0';
        std::snprintf(ha_port_buf, sizeof(ha_port_buf), "%s", colon + 1);
    } else {
        std::snprintf(ha_host_buf, sizeof(ha_host_buf), "%.159s", p);
        ha_port_buf[0] = '\0';
    }
    ha_verify_tls = snapshot.verify_tls;
}

/** Rebuild the clickable list of scanned Wi-Fi access points without clearing inputs. */
void populate_wifi_list();

/** Select a scanned Wi-Fi network and focus the password input. */
void select_wifi_network(lv_event_t *event) {
    const auto index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (index < snapshot.wifi_network_count && index < 16) {
        std::snprintf(selected_ssid, sizeof(selected_ssid), "%s", snapshot.wifi_networks[index].ssid);
        if (first_field) lv_textarea_set_text(first_field, selected_ssid);
        if (secret_field) {
            lv_obj_add_state(secret_field, LV_STATE_FOCUSED);
            if (keyboard) lv_keyboard_set_textarea(keyboard, secret_field);
        }
        populate_wifi_list();
    }
    last_touch = lv_tick_get();
}

/** Trigger a fresh Wi-Fi scan from the wizard UI. */
void rescan_wifi(lv_event_t *) {
    panel_scan_wifi();
    last_touch = lv_tick_get();
}

/** Toggle visibility of the Wi-Fi password field on the touchscreen. */
void toggle_password_visibility(lv_event_t *event) {
    show_password = !show_password;
    if (secret_field) lv_textarea_set_password_mode(secret_field, !show_password);
    lv_obj_t *btn = static_cast<lv_obj_t *>(lv_event_get_target(event));
    lv_obj_t *lbl = btn ? lv_obj_get_child(btn, 0) : nullptr;
    if (lbl) lv_label_set_text(lbl, show_password ? "Verberg" : "Toon");
    last_touch = lv_tick_get();
}

void populate_wifi_list() {
    if (!wifi_list) return;
    lv_obj_clean(wifi_list);
    if (snapshot.wifi_scanning && snapshot.wifi_network_count == 0) {
        text(wifi_list, "Netwerken scannen...", &ui_font_16, col_muted);
        return;
    }
    if (snapshot.wifi_network_count == 0) {
        lv_obj_t *empty = text(wifi_list, "Geen netwerken gevonden. Tik op Scan of vul SSID handmatig in.",
                               &ui_font_14, col_muted);
        lv_obj_set_width(empty, LV_PCT(100));
        lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
        return;
    }
    for (size_t i = 0; i < snapshot.wifi_network_count && i < 16; ++i) {
        const PanelWifiNetwork &net = snapshot.wifi_networks[i];
        const bool selected = (selected_ssid[0] != '\0' && std::strcmp(selected_ssid, net.ssid) == 0);
        lv_obj_t *item = lv_button_create(wifi_list);
        lv_obj_set_width(item, LV_PCT(100));
        lv_obj_set_height(item, 48);
        style_card(item, selected);
        lv_obj_set_style_pad_ver(item, 8, 0);
        lv_obj_set_style_pad_hor(item, 14, 0);
        lv_obj_set_style_shadow_width(item, 0, 0);
        lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(item, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(item, select_wifi_network, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));

        lv_obj_t *name_lbl = text(item, net.ssid, &ui_font_16, selected ? col_accent : col_text);
        lv_obj_set_flex_grow(name_lbl, 1);
        lv_label_set_long_mode(name_lbl, LV_LABEL_LONG_DOT);

        char meta[32];
        const char *strength = net.rssi >= -55 ? "Sterk" : net.rssi >= -70 ? "Goed" : "Zwak";
        std::snprintf(meta, sizeof(meta), "%s · %s", net.open ? "Open" : "Beveiligd", strength);
        text(item, meta, &ui_font_14, col_muted);
    }
}

/** Submit Wi-Fi or Home Assistant pairing credentials to the worker task. */
void submit_setup(lv_event_t *) {
    if (!first_field) return;
    const bool wifi = snapshot.stage == PanelStage::WifiSetup;
    if (wifi) {
        if (!secret_field) return;
        std::snprintf(selected_ssid, sizeof(selected_ssid), "%s", lv_textarea_get_text(first_field));
        const bool accepted = panel_submit_wifi(lv_textarea_get_text(first_field), lv_textarea_get_text(secret_field));
        lv_textarea_set_text(secret_field, "");
        if (!accepted && status_label) {
            lv_label_set_text(status_label, "Kies of vul eerst een wifi-netwerk in.");
        }
    } else {
        sync_ha_inputs();
        if (!ha_host_buf[0] || std::strlen(ha_code_buf) != 8) {
            if (status_label) {
                lv_label_set_text(status_label,
                                  !ha_host_buf[0] ? "Vul het IP-adres of domein van Home Assistant in."
                                                  : "Vul alle 8 tekens van de koppelcode in.");
            }
            last_touch = lv_tick_get();
            return;
        }
        char full_url[193];
        if (ha_port_buf[0]) {
            std::snprintf(full_url, sizeof(full_url), "%s%s:%s",
                          ha_use_https ? "https://" : "http://", ha_host_buf, ha_port_buf);
        } else {
            std::snprintf(full_url, sizeof(full_url), "%s%s",
                          ha_use_https ? "https://" : "http://", ha_host_buf);
        }
        if (!panel_submit_login(full_url, ha_code_buf, ha_use_https && ha_verify_tls) && status_label) {
            lv_label_set_text(status_label, "Kon aanvraag niet versturen. Probeer opnieuw.");
        }
    }
    last_touch = lv_tick_get();
}

/** Navigate one step back in the first-boot wizard. */
void wizard_back(lv_event_t *) {
    panel_wizard_back();
    last_touch = lv_tick_get();
}

/** Claim the selected display profile from Home Assistant. */
void choose_profile(lv_event_t *event) {
    const auto index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (index < snapshot.profile_count && index < 16) {
        if (!panel_choose_profile(snapshot.profiles[index].id) && status_label) {
            lv_label_set_text(status_label, "Selectie mislukt. Probeer opnieuw.");
        }
    }
    last_touch = lv_tick_get();
}

/** Return true when the user is viewing a specific room's controls on the Kamers page. */
bool in_room_detail_context() {
    return current == Page::Rooms && selected_room_id[0] &&
           snapshot.room_view.loaded &&
           std::strcmp(snapshot.room_view.area_id, selected_room_id) == 0;
}

/** Return the active entity array (either Home profile or selected Kamers room). */
const PanelEntity *active_entities(size_t &count_out, const PanelGroup *&groups_out) {
    if (in_room_detail_context()) {
        count_out = snapshot.room_view.entity_count < 48 ? snapshot.room_view.entity_count : 48;
        groups_out = snapshot.room_view.groups;
        return snapshot.room_view.entities;
    }
    count_out = snapshot.entity_count < 72 ? snapshot.entity_count : 72;
    groups_out = snapshot.groups;
    return snapshot.entities;
}

/** Return the active room's primary media player (either Home profile or selected Kamers room). */
const PanelMediaPlayer *active_room_media_player() {
    if (in_room_detail_context()) {
        return snapshot.room_view.has_media_player ? &snapshot.room_view.media_player : nullptr;
    }
    return snapshot.has_media_player ? &snapshot.media_player : nullptr;
}

/** Dispatch an entity action scoped to either the Home profile or the selected Kamers room. */
void trigger_active_action(const char *entity_id, const char *action, int value = -1) {
    if (in_room_detail_context()) {
        panel_trigger_room_action(snapshot.room_view.area_id, entity_id, action, value);
    } else {
        panel_trigger_action(entity_id, action, value);
    }
}

/** Dispatch an RGB color update scoped to either the Home profile or the selected Kamers room. */
void trigger_active_rgb(const char *entity_id, uint8_t r, uint8_t g, uint8_t b) {
    if (in_room_detail_context()) {
        panel_trigger_room_rgb(snapshot.room_view.area_id, entity_id, r, g, b);
    } else {
        panel_trigger_rgb(entity_id, r, g, b);
    }
}

/** Toggle a room light or switch via the Home Assistant API. */
void toggle_entity(lv_event_t *event) {
    const auto index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    size_t count = 0;
    const PanelGroup *groups = nullptr;
    const PanelEntity *ents = active_entities(count, groups);
    if (index < count) {
        trigger_active_action(ents[index].id, "toggle");
    }
    last_touch = lv_tick_get();
}

/** Activate a room scene via Home Assistant. */
void activate_scene(lv_event_t *event) {
    const auto index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    size_t count = 0;
    const PanelGroup *groups = nullptr;
    const PanelEntity *ents = active_entities(count, groups);
    if (index < count) {
        trigger_active_action(ents[index].id, "turn_on");
    }
    last_touch = lv_tick_get();
}

/** Send dimmed brightness percentage to HA when user releases the light slider. */
void light_brightness_cb(lv_event_t *event) {
    const lv_event_code_t code = lv_event_get_code(event);
    auto *slider = static_cast<lv_obj_t *>(lv_event_get_target(event));
    const auto index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (code == LV_EVENT_PRESSED) {
        slider_dragging = true;
    } else if (code == LV_EVENT_VALUE_CHANGED) {
        lv_obj_t *parent = lv_obj_get_parent(slider);
        lv_obj_t *val_lbl = parent ? lv_obj_get_child(parent, 1) : nullptr;
        if (val_lbl) lv_label_set_text_fmt(val_lbl, "%d%%", static_cast<int>(lv_slider_get_value(slider)));
    } else if (code == LV_EVENT_RELEASED) {
        slider_dragging = false;
        size_t count = 0;
        const PanelGroup *groups = nullptr;
        const PanelEntity *ents = active_entities(count, groups);
        if (index < count) {
            trigger_active_action(ents[index].id, "set_brightness",
                                  static_cast<int>(lv_slider_get_value(slider)));
        }
        if (pending_rerender) {
            pending_rerender = false;
            render();
        }
    }
    last_touch = lv_tick_get();
}

/** Send per-entity Kelvin color temperature to HA when user releases the CT slider. */
void light_kelvin_cb(lv_event_t *event) {
    const lv_event_code_t code = lv_event_get_code(event);
    auto *slider = static_cast<lv_obj_t *>(lv_event_get_target(event));
    const auto index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (code == LV_EVENT_PRESSED) {
        slider_dragging = true;
    } else if (code == LV_EVENT_VALUE_CHANGED) {
        lv_obj_t *parent = lv_obj_get_parent(slider);
        lv_obj_t *val_lbl = parent ? lv_obj_get_child(parent, 1) : nullptr;
        if (val_lbl) lv_label_set_text_fmt(val_lbl, "%d K", static_cast<int>(lv_slider_get_value(slider)));
    } else if (code == LV_EVENT_RELEASED) {
        slider_dragging = false;
        size_t count = 0;
        const PanelGroup *groups = nullptr;
        const PanelEntity *ents = active_entities(count, groups);
        if (index < count) {
            trigger_active_action(ents[index].id, "set_kelvin",
                                  static_cast<int>(lv_slider_get_value(slider)));
        }
        if (pending_rerender) {
            pending_rerender = false;
            render();
        }
    }
    last_touch = lv_tick_get();
}

/** Send selected RGB preset swatch to HA for the active popup light. */
void light_color_cb(lv_event_t *event) {
    const auto preset_idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (dialog_light_id[0] && preset_idx < sizeof(color_presets) / sizeof(*color_presets)) {
        const auto &c = color_presets[preset_idx];
        dialog_color_mode = true;
        trigger_active_rgb(dialog_light_id, c.r, c.g, c.b);
    }
    last_touch = lv_tick_get();
}

/** Open the advanced light settings popup for a CT/RGB-capable light. */
void open_light_dialog(lv_event_t *event) {
    const auto index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    size_t count = 0;
    const PanelGroup *groups = nullptr;
    const PanelEntity *ents = active_entities(count, groups);
    if (index < count) {
        const PanelEntity &e = ents[index];
        std::snprintf(dialog_light_id, sizeof(dialog_light_id), "%s", e.id);
        dialog_color_mode = (e.light_caps & LIGHT_CAP_COLOR) &&
                            (!(e.light_caps & LIGHT_CAP_CT) || e.color_active);
        render();
    }
    last_touch = lv_tick_get();
}

/** Switch between Wit (Kelvin) and Kleur (RGB) tabs inside the light popup. */
void switch_dialog_mode(lv_event_t *event) {
    dialog_color_mode = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)) != 0;
    render();
    last_touch = lv_tick_get();
}

/** Close the active light settings popup. */
void close_light_dialog(lv_event_t *) {
    dialog_light_id[0] = '\0';
    render();
    last_touch = lv_tick_get();
}

/** Resolve the currently selected speaker ID (defaulting to the profile's default media player). */
const char *resolved_media_player_id() {
    if (selected_media_player_id[0]) {
        for (size_t i = 0; i < snapshot.media_player_count && i < 16; ++i) {
            if (std::strcmp(snapshot.media_players[i].base.id, selected_media_player_id) == 0) {
                return selected_media_player_id;
            }
        }
    }
    if (snapshot.has_media_player && snapshot.media_player.base.id[0]) {
        return snapshot.media_player.base.id;
    }
    if (snapshot.media_player_count > 0) {
        return snapshot.media_players[0].base.id;
    }
    return "";
}

/** Look up a media player's live snapshot by entity_id. */
const PanelMediaPlayer *find_media_player(const char *id) {
    if (!id || !id[0]) return nullptr;
    for (size_t i = 0; i < snapshot.media_player_count && i < 16; ++i) {
        if (std::strcmp(snapshot.media_players[i].base.id, id) == 0) {
            return &snapshot.media_players[i];
        }
    }
    if (snapshot.has_active_media && std::strcmp(snapshot.active_media.base.id, id) == 0) {
        return &snapshot.active_media;
    }
    if (snapshot.has_media_player && std::strcmp(snapshot.media_player.base.id, id) == 0) {
        return &snapshot.media_player;
    }
    return nullptr;
}

/** Ensure Radio Browser (by country/page/query) or Spotify catalog matches the active view. */
void ensure_media_catalog(bool force) {
    const char *src = (media_tab == 1) ? "spotify" : "radio";
    const char *filt = (media_tab == 0 && radio_filter == 0) ? "favorites" : "all";
    const char *ctry = radio_country_codes[(radio_country_idx >= 0 && radio_country_idx < 7) ? radio_country_idx : 0];
    const int req_page = media_page_num >= 1 ? media_page_num : 1;
    const bool matches = std::strcmp(snapshot.media_catalog_source, src) == 0 &&
                         std::strcmp(snapshot.media_catalog_filter, filt) == 0 &&
                         std::strcmp(snapshot.media_catalog_query, media_search_buf) == 0 &&
                         static_cast<int>(snapshot.media_catalog_page) == req_page &&
                         (media_tab == 1 || radio_filter == 0 ||
                          std::strcmp(snapshot.media_catalog_country, ctry) == 0);
    if (force || (!matches && !snapshot.media_catalog_loading) ||
        (!media_catalog_requested && snapshot.media_catalog_count == 0)) {
        media_catalog_requested = true;
        panel_fetch_media_catalog(src, filt, ctry, req_page, media_search_buf);
    }
}

/** Send volume slider value to a specific HA media_player on release. */
void media_volume_cb(lv_event_t *event) {
    const lv_event_code_t code = lv_event_get_code(event);
    auto *slider = static_cast<lv_obj_t *>(lv_event_get_target(event));
    const char *pid = static_cast<const char *>(lv_event_get_user_data(event));
    const PanelMediaPlayer *rmp = active_room_media_player();
    if (!pid || !pid[0]) pid = rmp ? rmp->base.id : "";
    if (code == LV_EVENT_PRESSED) {
        slider_dragging = true;
    } else if (code == LV_EVENT_VALUE_CHANGED) {
        lv_obj_t *parent = lv_obj_get_parent(slider);
        lv_obj_t *val_lbl = parent ? lv_obj_get_child(parent, 2) : nullptr;
        if (val_lbl) lv_label_set_text_fmt(val_lbl, "%d%%", static_cast<int>(lv_slider_get_value(slider)));
    } else if (code == LV_EVENT_RELEASED) {
        slider_dragging = false;
        if (pid[0]) {
            trigger_active_action(pid, "volume_set", static_cast<int>(lv_slider_get_value(slider)));
        }
        if (pending_rerender) {
            pending_rerender = false;
            render();
        }
    }
    last_touch = lv_tick_get();
}

/** Trigger an action on the active room's primary media player. */
void media_action(lv_event_t *event) {
    const char *action = static_cast<const char *>(lv_event_get_user_data(event));
    const PanelMediaPlayer *rmp = active_room_media_player();
    if (rmp && action) {
        trigger_active_action(rmp->base.id, action);
    }
    last_touch = lv_tick_get();
}

/** Trigger an action on the lockscreen/active media player (play_pause, stop, prev, next). */
void active_media_action(lv_event_t *event) {
    const char *action = static_cast<const char *>(lv_event_get_user_data(event));
    if (snapshot.has_active_media && action) {
        panel_trigger_action(snapshot.active_media.base.id, action);
    }
    last_touch = lv_tick_get();
}

/** Trigger transport action on a specific indexed player from snapshot.media_players. */
void indexed_player_action(lv_event_t *event) {
    const uintptr_t packed = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    const size_t idx = packed >> 4;
    const unsigned op = static_cast<unsigned>(packed & 0xFu);
    if (idx < snapshot.media_player_count && idx < 16) {
        constexpr const char *ops[4] = {"media_previous_track", "media_play_pause", "media_next_track", "media_stop"};
        if (op < 4) panel_trigger_action(snapshot.media_players[idx].base.id, ops[op]);
    }
    last_touch = lv_tick_get();
}

/** Open the Volume, Cast ("Afspelen op"), or Source ("Audiobron") modal popup for a player. */
void open_media_dialog_cb(lv_event_t *event) {
    const uintptr_t packed = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    const auto kind = static_cast<MediaDialog>(packed & 0x3u);
    const size_t slot = packed >> 2;
    const char *pid = "";
    if (slot == 0xFE && snapshot.has_active_media) {
        pid = snapshot.active_media.base.id;
    } else if (slot == 0xFD) {
        pid = resolved_media_player_id();
    } else if (slot < snapshot.media_player_count && slot < 16) {
        pid = snapshot.media_players[slot].base.id;
    } else if (const PanelMediaPlayer *rmp = active_room_media_player()) {
        pid = rmp->base.id;
    }
    if (!pid[0]) return;
    std::snprintf(media_dialog_player_id, sizeof(media_dialog_player_id), "%s", pid);
    active_media_dialog = kind;
    if (kind == MediaDialog::Source) {
        if (media_tab == 2) media_tab = 0;
        ensure_media_catalog(false);
    }
    render();
    last_touch = lv_tick_get();
}

void close_media_dialog_cb(lv_event_t *) {
    active_media_dialog = MediaDialog::None;
    render();
    last_touch = lv_tick_get();
}

void dialog_volume_step_cb(lv_event_t *event) {
    const int op = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
    const PanelMediaPlayer *mp = find_media_player(media_dialog_player_id);
    if (!mp) return;
    if (op == 0) {
        panel_trigger_action(mp->base.id, "volume_mute", mp->muted ? 0 : 1);
    } else {
        int vol = (mp->volume >= 0 ? mp->volume : 30) + op;
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        panel_trigger_action(mp->base.id, "volume_set", vol);
    }
    last_touch = lv_tick_get();
}

void select_cast_player_cb(lv_event_t *event) {
    const size_t idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (idx < snapshot.media_player_count && idx < 16) {
        std::snprintf(selected_media_player_id, sizeof(selected_media_player_id), "%s",
                      snapshot.media_players[idx].base.id);
    }
    active_media_dialog = MediaDialog::None;
    render();
    last_touch = lv_tick_get();
}

void select_media_tab_cb(lv_event_t *event) {
    media_tab = static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    media_page_num = 1;
    media_search_buf[0] = '\0';
    media_search_kb_open = false;
    if (media_tab == 0 || media_tab == 1) ensure_media_catalog(true);
    render();
    last_touch = lv_tick_get();
}

void select_radio_filter_cb(lv_event_t *event) {
    radio_filter = static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    media_page_num = 1;
    media_search_kb_open = false;
    if (radio_filter == 0) media_search_buf[0] = '\0';
    ensure_media_catalog(true);
    render();
    last_touch = lv_tick_get();
}

void select_radio_country_cb(lv_event_t *event) {
    auto *dd = static_cast<lv_obj_t *>(lv_event_get_target(event));
    const int sel = static_cast<int>(lv_dropdown_get_selected(dd));
    if (sel >= 0 && sel < 7 && sel != radio_country_idx) {
        radio_country_idx = sel;
        radio_filter = 1; // Switch to country list automatically when choosing a country.
        media_page_num = 1;
        media_search_kb_open = false;
        ensure_media_catalog(true);
        render();
    }
    last_touch = lv_tick_get();
}

void step_media_page_cb(lv_event_t *event) {
    const int delta = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
    const int total_pages = snapshot.media_catalog_total_pages >= 1
                                ? static_cast<int>(snapshot.media_catalog_total_pages)
                                : 1;
    int next = media_page_num + delta;
    if (next < 1) next = 1;
    if (next > total_pages) next = total_pages;
    if (next != media_page_num) {
        media_page_num = next;
        media_search_kb_open = false;
        ensure_media_catalog(true);
        render();
    }
    last_touch = lv_tick_get();
}

void focus_media_search_cb(lv_event_t *) {
    if (!media_search_kb_open) {
        media_search_kb_open = true;
        render();
    }
    last_touch = lv_tick_get();
}

void media_search_changed_cb(lv_event_t *event) {
    auto *ta = static_cast<lv_obj_t *>(lv_event_get_target(event));
    const char *txt = lv_textarea_get_text(ta);
    std::snprintf(media_search_buf, sizeof(media_search_buf), "%s", txt ? txt : "");
    last_touch = lv_tick_get();
}

void submit_media_search_cb(lv_event_t *) {
    if (media_search_field) {
        const char *txt = lv_textarea_get_text(media_search_field);
        std::snprintf(media_search_buf, sizeof(media_search_buf), "%s", txt ? txt : "");
    }
    media_search_kb_open = false;
    media_page_num = 1;
    ensure_media_catalog(true);
    render();
    last_touch = lv_tick_get();
}

void clear_media_search_cb(lv_event_t *) {
    media_search_buf[0] = '\0';
    media_search_kb_open = false;
    media_page_num = 1;
    ensure_media_catalog(true);
    render();
    last_touch = lv_tick_get();
}

void close_media_kb_cb(lv_event_t *) {
    media_search_kb_open = false;
    render();
    last_touch = lv_tick_get();
}

void refresh_media_catalog_cb(lv_event_t *) {
    ensure_media_catalog(true);
    last_touch = lv_tick_get();
}

void play_catalog_item_cb(lv_event_t *event) {
    const size_t idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (idx < snapshot.media_catalog_count && idx < 24) {
        const char *target = (active_media_dialog == MediaDialog::Source && media_dialog_player_id[0])
                                 ? media_dialog_player_id
                                 : resolved_media_player_id();
        if (target[0]) {
            panel_play_media(target, snapshot.media_catalog[idx].id, snapshot.media_catalog[idx].type);
        }
        active_media_dialog = MediaDialog::None;
        render();
    }
    last_touch = lv_tick_get();
}

void toggle_radio_fav_cb(lv_event_t *event) {
    const size_t idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (idx < snapshot.media_catalog_count && idx < 24) {
        const PanelMediaItem &it = snapshot.media_catalog[idx];
        panel_toggle_radio_favorite(it.id, it.name, it.type, it.art);
    }
    last_touch = lv_tick_get();
}

/** Render a rounded cover art thumbnail from the PSRAM 80x80 RGB565 cache (or sleek fallback badge). */
lv_obj_t *render_art_thumb(lv_obj_t *parent, const char *art_key, int box_size, bool spotify_style) {
    lv_obj_t *frame = lv_obj_create(parent);
    clear_box(frame);
    lv_obj_set_size(frame, box_size, box_size);
    lv_obj_set_style_radius(frame, 10, 0);
    lv_obj_set_style_clip_corner(frame, true, 0);
    lv_obj_set_style_bg_color(frame, lv_color_hex(spotify_style ? 0x16291D : 0x22262E), 0);
    lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
    lv_obj_set_clickable(frame, false);

    const uint8_t *pixels = nullptr;
    uint16_t w = 0, h = 0;
    const int slot = (art_key && art_key[0]) ? panel_get_cover_art(art_key, pixels, w, h) : -1;
    if (slot >= 0 && slot < 32 && pixels && w > 0 && h > 0) {
        lv_image_dsc_t &dsc = art_dsc_pool[slot];
        dsc = {};
        dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        dsc.header.w = w;
        dsc.header.h = h;
        dsc.header.stride = static_cast<uint32_t>(w) * 2u;
        dsc.data_size = static_cast<uint32_t>(w) * static_cast<uint32_t>(h) * 2u;
        dsc.data = pixels;

        lv_obj_t *img = lv_image_create(frame);
        lv_image_set_src(img, &dsc);
        lv_image_set_scale(img, static_cast<uint32_t>((box_size * 256) / w));
        lv_obj_center(img);
        lv_obj_set_clickable(img, false);
    } else {
        lv_obj_t *ico = text(frame, LV_SYMBOL_AUDIO, &ui_font_20, spotify_style ? 0x1DB954 : col_accent);
        lv_obj_center(ico);
    }
    return frame;
}

/** Switch Energy page tabs (Stromen / Apparaten). */
void select_energy_tab(lv_event_t *event) {
    energy_tab = static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    render();
    last_touch = lv_tick_get();
}

/** Switch Energy period (0=Nu, 1=Vandaag, 2=Week, 3=Maand, 4=Jaar). */
void select_energy_period(lv_event_t *event) {
    const int idx = static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    if (idx < 0 || idx > 4) return;
    energy_period_idx = idx;
    constexpr const char *api_periods[5] = {"day", "day", "week", "month", "year"};
    if (idx > 0 && std::strcmp(snapshot.energy.flow.period, api_periods[idx]) != 0) {
        panel_set_energy_period(api_periods[idx]);
    }
    render();
    last_touch = lv_tick_get();
}

/** Toggle one of the 2 ambient favorite energy devices directly from the Energy page. */
void toggle_energy_fav_cb(lv_event_t *event) {
    const auto idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (idx < snapshot.energy.device_count && idx < 20) {
        panel_trigger_action(snapshot.energy.devices[idx].id, "toggle_energy_favorite");
    }
    last_touch = lv_tick_get();
}

/** Render a crisp vector crescent moon button in the top-left corner to return to Ambient. */
lv_obj_t *moon_button(lv_obj_t *parent) {
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 44, 44);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x1D2128), 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(0x2F3540), 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_add_event_cb(btn, select_page, LV_EVENT_CLICKED,
                        reinterpret_cast<void *>(static_cast<uintptr_t>(Page::Ambient)));

    lv_obj_t *outer = lv_obj_create(btn);
    clear_box(outer);
    lv_obj_set_size(outer, 20, 20);
    lv_obj_set_style_radius(outer, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(outer, lv_color_hex(0xE0C38B), 0);
    lv_obj_set_style_bg_opa(outer, LV_OPA_COVER, 0);
    lv_obj_align(outer, LV_ALIGN_CENTER, -1, 0);
    lv_obj_set_clickable(outer, false);

    lv_obj_t *cut = lv_obj_create(btn);
    clear_box(cut);
    lv_obj_set_size(cut, 17, 17);
    lv_obj_set_style_radius(cut, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(cut, lv_color_hex(0x1D2128), 0);
    lv_obj_set_style_bg_opa(cut, LV_OPA_COVER, 0);
    lv_obj_align(cut, LV_ALIGN_CENTER, 5, -4);
    lv_obj_set_clickable(cut, false);
    return btn;
}

/** Trigger a manual dashboard refresh from Home. */
void refresh_home(lv_event_t *) {
    panel_request_refresh();
    last_touch = lv_tick_get();
}

/** Persist a new screen orientation (0, 90, 180, 270), sync to HA, and reboot into it. */
void select_rotation(lv_event_t *event) {
    const int degrees = static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    if (degrees == snapshot.rotation_degrees) return;
    if (status_label) lv_label_set_text(status_label, "Schermstand opslaan en herstarten...");
    panel_set_rotation(degrees);
    last_touch = lv_tick_get();
}

/** Update display backlight brightness (10..100%) live and sync to HA. */
void select_brightness(lv_event_t *event) {
    const int pct = static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    panel_set_brightness(pct);
    last_touch = lv_tick_get();
}

/** Update ambient idle timeout (seconds) live and sync to HA. */
void select_idle_timeout(lv_event_t *event) {
    const int sec = static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    panel_set_idle_timeout(sec);
    last_touch = lv_tick_get();
}

/** Update display timezone (IANA string) and sync to HA. */
void select_timezone_cb(lv_event_t *event) {
    const char *tz = static_cast<const char *>(lv_event_get_user_data(event));
    if (tz && tz[0]) {
        panel_set_timezone(tz);
    }
    last_touch = lv_tick_get();
}

/** Toggle the foldable "Overige apparaten" (Stopcontacten, Sensoren, Overigen) section. */
void toggle_other_devices_cb(lv_event_t *) {
    other_devices_expanded = !other_devices_expanded;
    render();
    last_touch = lv_tick_get();
}

/** Ask Home Assistant to check GitHub Releases for a newer firmware version. */
void check_ota_cb(lv_event_t *) {
    if (status_label) lv_label_set_text(status_label, "Controleren op firmware-updates...");
    panel_check_ota();
    last_touch = lv_tick_get();
}

/** Start a verified wireless OTA firmware update via Home Assistant from the display. */
void start_ota_cb(lv_event_t *) {
    if (status_label) lv_label_set_text(status_label, "Firmware-update aanvragen bij Home Assistant...");
    panel_start_ota();
    last_touch = lv_tick_get();
}

/** Require two deliberate taps before erasing local pairing configuration. */
void reset_setup(lv_event_t *) {
    if (!reset_confirm) {
        reset_confirm = true;
        render();
        return;
    }
    reset_confirm = false;
    if (!panel_reset_setup()) {
        if (status_label) lv_label_set_text(status_label, "Reset mislukt. Probeer opnieuw.");
    } else {
        wizard_seen = true;
        ha_code_buf[0] = '\0';
        ha_form_synced = false;
        ESP_LOGI("ui", "event=setup_reset");
    }
    last_touch = lv_tick_get();
}

/** Format an entity state cleanly in Dutch. */
void format_state(const PanelEntity &entity, char *out, size_t cap) {
    if (!entity.state[0]) {
        std::snprintf(out, cap, "Niet beschikbaar");
    } else if (std::strcmp(entity.state, "on") == 0) {
        if ((entity.light_caps & LIGHT_CAP_DIM) && entity.brightness >= 0) {
            std::snprintf(out, cap, "%d%%", static_cast<int>(entity.brightness));
        } else {
            std::snprintf(out, cap, "Aan");
        }
    } else if (std::strcmp(entity.state, "off") == 0) {
        std::snprintf(out, cap, "Uit");
    } else if (std::strcmp(entity.state, "playing") == 0) {
        std::snprintf(out, cap, "Speelt af");
    } else if (std::strcmp(entity.state, "paused") == 0) {
        std::snprintf(out, cap, "Gepauzeerd");
    } else if (std::strcmp(entity.state, "idle") == 0 || std::strcmp(entity.state, "standby") == 0) {
        std::snprintf(out, cap, "Stand-by");
    } else if (entity.unit[0]) {
        std::snprintf(out, cap, "%s %s", entity.state, entity.unit);
    } else {
        std::snprintf(out, cap, "%s", entity.state);
    }
}

/** Render the first-boot setup wizard (Wi-Fi picker -> HA pairing -> display profile selection). */
void wizard() {
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *content = column(root, LV_PCT(100), LV_PCT(100), 10);
    lv_obj_set_style_pad_all(content, 20, 0);

    const bool wifi = snapshot.stage == PanelStage::WifiSetup;
    const bool login = snapshot.stage == PanelStage::HaLogin;
    const bool profiles = snapshot.stage == PanelStage::ProfileSelect;
    const bool busy = !wifi && !login && !profiles;

    const char *step_label =
        (wifi || snapshot.stage == PanelStage::WifiConnecting)
            ? "STAP 1 VAN 3  ·  WIFI"
            : (login || snapshot.stage == PanelStage::HaConnecting)
                  ? "STAP 2 VAN 3  ·  HOME ASSISTANT"
                  : "STAP 3 VAN 3  ·  SCHERM KIEZEN";
    const char *title =
        wifi ? "Verbinden met wifi"
             : login ? "Inloggen bij Home Assistant"
                     : profiles ? "Kies dit scherm"
                                : snapshot.stage == PanelStage::WifiConnecting ? "Wifi verbinden..."
                                : snapshot.stage == PanelStage::HaConnecting ? "Home Assistant verbinden..."
                                                                             : "Scherm koppelen...";

    text(content, step_label, &ui_font_14, col_accent);
    text(content, title, &ui_font_28, col_text);

    status_label = text(content, snapshot.message, &ui_font_16, col_muted);
    lv_obj_set_width(status_label, LV_PCT(100));
    lv_label_set_long_mode(status_label, LV_LABEL_LONG_WRAP);

    if (busy) {
        lv_obj_t *center = column(content, LV_PCT(100), 0, 16);
        lv_obj_set_flex_grow(center, 1);
        lv_obj_set_flex_align(center, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *spinner = lv_spinner_create(center);
        lv_obj_set_size(spinner, 72, 72);
        lv_obj_set_style_arc_color(spinner, lv_color_hex(col_accent), LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(spinner, lv_color_hex(col_card_border), LV_PART_MAIN);
        return;
    }

    if (wifi) {
        if (!selected_ssid[0] && snapshot.wifi_ssid[0]) {
            std::snprintf(selected_ssid, sizeof(selected_ssid), "%s", snapshot.wifi_ssid);
        }
        const bool portrait = lv_display_get_horizontal_resolution(nullptr) <
                              lv_display_get_vertical_resolution(nullptr);
        lv_obj_t *top = lv_obj_create(content);
        clear_box(top);
        lv_obj_set_width(top, LV_PCT(100));
        lv_obj_set_flex_grow(top, 1);
        lv_obj_set_flex_flow(top, portrait ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_gap(top, 14, 0);

        lv_obj_t *net_pane = column(top, portrait ? LV_PCT(100) : LV_PCT(50),
                                    portrait ? 0 : LV_PCT(100), 8);
        if (portrait) lv_obj_set_flex_grow(net_pane, 1);
        lv_obj_t *net_head = row(net_pane, LV_PCT(100), LV_SIZE_CONTENT, 8);
        lv_obj_set_flex_align(net_head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        text(net_head, "Beschikbare netwerken (2,4 GHz)", &ui_font_16, col_text);
        lv_obj_t *scan_btn = button(net_head, LV_SYMBOL_REFRESH " Scan", rescan_wifi, nullptr, false);
        lv_obj_set_size(scan_btn, 108, 36);

        wifi_list = column(net_pane, LV_PCT(100), 0, 8);
        lv_obj_set_flex_grow(wifi_list, 1);
        lv_obj_set_scrollable(wifi_list, true);
        populate_wifi_list();

        lv_obj_t *form_pane = column(top, portrait ? LV_PCT(100) : LV_PCT(48),
                                     portrait ? LV_SIZE_CONTENT : LV_PCT(100), 10);
        text(form_pane, "Gekozen netwerk", &ui_font_16, col_text);
        first_field = input_field(form_pane, "Kies links of typ SSID", selected_ssid, false, focus_field);

        lv_obj_t *pass_row = row(form_pane, LV_PCT(100), LV_SIZE_CONTENT, 8);
        secret_field = input_field(pass_row, "Wifi-wachtwoord", nullptr, !show_password, focus_field);
        lv_obj_set_flex_grow(secret_field, 1);
        lv_obj_t *eye_btn = button(pass_row, show_password ? "Verberg" : "Toon",
                                   toggle_password_visibility, nullptr, false);
        lv_obj_set_size(eye_btn, 96, 46);

        lv_obj_t *connect_btn = button(form_pane, "Verbinden met wifi", submit_setup);
        lv_obj_set_width(connect_btn, LV_PCT(100));

        keyboard = lv_keyboard_create(content);
        lv_obj_set_size(keyboard, LV_PCT(100), portrait ? 380 : 270);
        lv_obj_set_style_bg_color(keyboard, lv_color_hex(0x16181D), 0);
        lv_obj_set_style_text_font(keyboard, &ui_font_20, LV_PART_ITEMS);
        lv_keyboard_set_textarea(keyboard, selected_ssid[0] ? secret_field : first_field);
    } else if (login) {
        preload_ha_origin();
        const bool portrait = lv_display_get_horizontal_resolution(nullptr) <
                              lv_display_get_vertical_resolution(nullptr);

        lv_obj_t *form = column(content, LV_PCT(100), 0, portrait ? 12 : 8);
        lv_obj_set_flex_grow(form, 1);
        lv_obj_set_scrollable(form, true);

        // Row 1: Protocol (http / https) + SSL Verify + Keyboard mode (123 IP / ABC)
        lv_obj_t *opts = lv_obj_create(form);
        clear_box(opts);
        lv_obj_set_width(opts, LV_PCT(100));
        lv_obj_set_height(opts, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(opts, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(opts, 8, 0);
        lv_obj_set_style_pad_column(opts, 8, 0);

        lv_obj_t *b_http = button(opts, "http://", select_scheme_cb, reinterpret_cast<void *>(0), !ha_use_https);
        lv_obj_t *b_https = button(opts, "https://", select_scheme_cb, reinterpret_cast<void *>(1), ha_use_https);
        lv_obj_set_size(b_http, 102, 42);
        lv_obj_set_size(b_https, 110, 42);

        if (ha_use_https) {
            lv_obj_t *b_ver = button(opts, ha_verify_tls ? "SSL verify: Aan" : "SSL verify: Uit",
                                     toggle_verify_cb, nullptr, ha_verify_tls);
            lv_obj_set_size(b_ver, 168, 42);
        }

        lv_obj_t *b_ip = button(opts, "123 / IP", select_kb_mode_cb, reinterpret_cast<void *>(1), ha_ip_keypad);
        lv_obj_t *b_abc = button(opts, "ABC", select_kb_mode_cb, reinterpret_cast<void *>(0), !ha_ip_keypad);
        lv_obj_set_size(b_ip, 114, 42);
        lv_obj_set_size(b_abc, 90, 42);

        // Row 2: Host / IP + ':' + Port
        lv_obj_t *url_row = row(form, LV_PCT(100), LV_SIZE_CONTENT, 8);
        lv_obj_set_flex_align(url_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        first_field = input_field(url_row,
                                  ha_ip_keypad ? "IP-adres (bijv. 192.168.1.10)" : "Domein (bijv. ha.thuis.nl)",
                                  ha_host_buf, false, focus_field);
        lv_obj_set_flex_grow(first_field, 1);
        text(url_row, ":", &ui_font_24, col_muted);
        port_field = input_field(url_row, "8123", ha_port_buf, false, focus_field);
        lv_obj_set_width(port_field, 112);

        // Row 3: 8-box pairing code ([ ][ ][ ][ ] - [ ][ ][ ][ ])
        text(form, "Eenmalige koppelcode (uit HA → Home Control Center → Configureren)", &ui_font_14, col_muted);

        // Hidden floating backing textarea receiving keyboard input for the 8 visual boxes
        secret_field = lv_textarea_create(form);
        lv_obj_set_floating(secret_field, true);
        lv_obj_set_pos(secret_field, -100, -100);
        lv_obj_set_size(secret_field, 1, 1);
        lv_textarea_set_max_length(secret_field, 8);
        lv_textarea_set_one_line(secret_field, true);
        lv_textarea_set_text(secret_field, ha_code_buf);
        lv_obj_add_event_cb(secret_field, code_changed_cb, LV_EVENT_VALUE_CHANGED, nullptr);

        lv_obj_t *code_row = row(form, LV_PCT(100), LV_SIZE_CONTENT, portrait ? 8 : 10);
        lv_obj_set_flex_align(code_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        const int box_w = portrait ? 68 : 74;
        const int box_h = portrait ? 68 : 62;
        for (size_t i = 0; i < 8; ++i) {
            if (i == 4) {
                text(code_row, "—", &ui_font_28, col_accent);
            }
            lv_obj_t *box = lv_button_create(code_row);
            lv_obj_set_size(box, box_w, box_h);
            lv_obj_set_style_radius(box, 12, 0);
            lv_obj_set_style_bg_color(box, lv_color_hex(0x181B20), 0);
            lv_obj_set_style_border_width(box, 1, 0);
            lv_obj_set_style_border_color(box, lv_color_hex(col_card_border), 0);
            lv_obj_set_style_shadow_width(box, 0, 0);
            lv_obj_add_event_cb(box, focus_code_boxes, LV_EVENT_CLICKED, nullptr);
            lv_obj_t *lbl = text(box, "", &ui_font_28, col_text);
            lv_obj_center(lbl);
            code_boxes[i] = box;
            code_labels[i] = lbl;
        }
        refresh_code_boxes(false);

        // Row 4: Terug + Koppelen met HA
        lv_obj_t *actions = row(form, LV_PCT(100), LV_SIZE_CONTENT, 12);
        lv_obj_t *back = button(actions, "Terug", wizard_back, nullptr, false);
        lv_obj_set_width(back, 150);
        lv_obj_t *next = button(actions, "Koppelen met HA", submit_setup);
        lv_obj_set_flex_grow(next, 1);

        // On-screen keyboard with custom IP/Port keypad (USER_1), Pairing Code keypad (USER_2), and ABC
        keyboard = lv_keyboard_create(content);
        lv_obj_set_size(keyboard, LV_PCT(100), portrait ? 380 : 270);
        lv_obj_set_style_bg_color(keyboard, lv_color_hex(0x16181D), 0);
        lv_obj_set_style_text_font(keyboard, &ui_font_20, LV_PART_ITEMS);
        lv_keyboard_set_map(keyboard, LV_KEYBOARD_MODE_USER_1, const_cast<const char **>(ip_kb_map), ip_kb_ctrl);
        lv_keyboard_set_map(keyboard, LV_KEYBOARD_MODE_USER_2, const_cast<const char **>(code_kb_map), code_kb_ctrl);
        lv_keyboard_set_textarea(keyboard, first_field);
        lv_keyboard_set_mode(keyboard, ha_ip_keypad ? LV_KEYBOARD_MODE_USER_1 : LV_KEYBOARD_MODE_TEXT_LOWER);
    } else if (profiles) {
        lv_obj_t *list = column(content, LV_PCT(100), 0, 12);
        lv_obj_set_flex_grow(list, 1);
        lv_obj_set_scrollable(list, true);

        for (size_t i = 0; i < snapshot.profile_count && i < 16; ++i) {
            lv_obj_t *card = lv_button_create(list);
            lv_obj_set_width(card, LV_PCT(100));
            lv_obj_set_height(card, LV_SIZE_CONTENT);
            style_card(card, false);
            lv_obj_set_style_pad_ver(card, 16, 0);
            lv_obj_set_style_pad_hor(card, 20, 0);
            lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_row(card, 4, 0);
            lv_obj_add_event_cb(card, choose_profile, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));
            text(card, snapshot.profiles[i].name, &ui_font_20, col_text);
            char sub[128];
            std::snprintf(sub, sizeof(sub), "Kamer: %s",
                          snapshot.profiles[i].area[0] ? snapshot.profiles[i].area : "Onbekend");
            text(card, sub, &ui_font_14, col_accent);
        }
        if (snapshot.profile_count == 0) {
            lv_obj_t *empty = column(list, LV_PCT(100), LV_SIZE_CONTENT, 6);
            style_card(empty);
            text(empty, "Geen ongekoppelde schermen beschikbaar", &ui_font_20, col_text);
            text(empty,
                 "Voeg eerst een schermprofiel toe in Home Assistant (of trek een bestaande koppeling in) en maak een nieuwe koppelcode aan.",
                 &ui_font_14, col_muted);
        }

        lv_obj_t *footer = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
        lv_obj_t *back = button(footer, "Terug naar koppelcode", wizard_back, nullptr, false);
        lv_obj_set_width(back, 240);
    }
}

/** Render capability-aware Light tiles matching prototype/app.js lightTile(). */
void light_section(lv_obj_t *parent, bool portrait) {
    size_t total = 0;
    const PanelGroup *groups = nullptr;
    const PanelEntity *ents = active_entities(total, groups);
    size_t count = 0;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] == PanelGroup::Light) ++count;
    }
    text(parent, "Licht", &ui_font_20, col_text);
    if (count == 0) {
        text(parent, "Geen verlichting toegewezen aan deze kamer in Home Assistant.",
             &ui_font_14, col_muted);
        return;
    }

    lv_obj_t *grid = lv_obj_create(parent);
    clear_box(grid);
    lv_obj_set_width(grid, LV_PCT(100));
    lv_obj_set_height(grid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, 10, 0);
    lv_obj_set_style_pad_column(grid, 10, 0);

    const int tile_pct = portrait ? 48 : 31;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] != PanelGroup::Light) continue;
        const PanelEntity &e = ents[i];
        const bool is_on = std::strcmp(e.state, "on") == 0;
        const bool can_dim = (e.light_caps & LIGHT_CAP_DIM) != 0;
        const bool can_ct = (e.light_caps & LIGHT_CAP_CT) != 0;
        const bool can_color = (e.light_caps & LIGHT_CAP_COLOR) != 0;

        lv_obj_t *tile = column(grid, LV_PCT(tile_pct), LV_SIZE_CONTENT, 10);
        style_card(tile, is_on);

        // Header: light name + state + circular power button.
        lv_obj_t *head = row(tile, LV_PCT(100), LV_SIZE_CONTENT, 8);
        lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *meta = column(head, 0, LV_SIZE_CONTENT, 2);
        lv_obj_set_flex_grow(meta, 1);
        lv_obj_t *name_lbl = text(meta, e.name, &ui_font_16, col_text);
        lv_obj_set_width(name_lbl, LV_PCT(100));
        lv_label_set_long_mode(name_lbl, LV_LABEL_LONG_DOT);

        char state_buf[64];
        format_state(e, state_buf, sizeof(state_buf));
        text(meta, state_buf, &ui_font_14, is_on ? col_accent : col_muted);

        power_button(head, is_on, toggle_entity, reinterpret_cast<void *>(i));

        // Inline brightness slider only when dimming is supported.
        if (can_dim) {
            lv_obj_t *srow = row(tile, LV_PCT(100), LV_SIZE_CONTENT, 10);
            lv_obj_set_flex_align(srow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            const int bri = (e.brightness >= 1 && e.brightness <= 100) ? e.brightness : (is_on ? 100 : 1);
            lv_obj_t *sl = accent_slider(srow, 1, 100, bri);
            lv_obj_set_flex_grow(sl, 1);
            lv_obj_add_event_cb(sl, light_brightness_cb, LV_EVENT_PRESSED, reinterpret_cast<void *>(i));
            lv_obj_add_event_cb(sl, light_brightness_cb, LV_EVENT_VALUE_CHANGED, reinterpret_cast<void *>(i));
            lv_obj_add_event_cb(sl, light_brightness_cb, LV_EVENT_RELEASED, reinterpret_cast<void *>(i));
            char bbuf[16];
            std::snprintf(bbuf, sizeof(bbuf), "%d%%", bri);
            text(srow, bbuf, &ui_font_14, col_muted);
        }

        // Color / Kelvin detail trigger only when CT or color is supported.
        if (can_ct || can_color) {
            lv_obj_t *det = lv_button_create(tile);
            lv_obj_set_width(det, LV_PCT(100));
            lv_obj_set_height(det, 36);
            lv_obj_set_style_bg_color(det, lv_color_hex(0x22262E), 0);
            lv_obj_set_style_border_width(det, 0, 0);
            lv_obj_set_style_radius(det, 10, 0);
            lv_obj_set_style_pad_hor(det, 10, 0);
            lv_obj_set_style_shadow_width(det, 0, 0);
            lv_obj_set_flex_flow(det, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(det, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_add_event_cb(det, open_light_dialog, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));

            lv_obj_t *left = row(det, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 8);
            lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_t *dot = lv_obj_create(left);
            lv_obj_set_size(dot, 14, 14);
            lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_border_width(dot, 0, 0);
            lv_color_t swatch = e.has_rgb
                                    ? lv_color_make(e.rgb[0], e.rgb[1], e.rgb[2])
                                    : lv_color_hex(0xFFE0B2);
            lv_obj_set_style_bg_color(dot, swatch, 0);

            char dbuf[48];
            if (can_color && (!can_ct || e.color_active)) {
                std::snprintf(dbuf, sizeof(dbuf), "Kleur");
            } else if (e.kelvin > 0) {
                std::snprintf(dbuf, sizeof(dbuf), "%u K", static_cast<unsigned>(e.kelvin));
            } else {
                std::snprintf(dbuf, sizeof(dbuf), "Wit / Kleur");
            }
            text(left, dbuf, &ui_font_14, col_text);
            text(det, LV_SYMBOL_RIGHT, &ui_font_14, col_muted);
        }
    }
}

/** Render Switch tiles (with circular power button) or read-only Device tiles. */
void entity_section(lv_obj_t *parent, const char *heading, PanelGroup group, bool is_switch, bool portrait) {
    size_t total = 0;
    const PanelGroup *groups = nullptr;
    const PanelEntity *ents = active_entities(total, groups);
    size_t count = 0;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] == group) ++count;
    }
    if (count == 0) return;

    text(parent, heading, &ui_font_20, col_text);

    lv_obj_t *grid = lv_obj_create(parent);
    clear_box(grid);
    lv_obj_set_width(grid, LV_PCT(100));
    lv_obj_set_height(grid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, 10, 0);
    lv_obj_set_style_pad_column(grid, 10, 0);

    const int tile_pct = portrait ? 48 : 31;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] != group) continue;
        const PanelEntity &e = ents[i];
        const bool is_on = std::strcmp(e.state, "on") == 0;
        const bool unavailable = (e.state[0] == '\0');

        lv_obj_t *tile = row(grid, LV_PCT(tile_pct), 82, 8);
        style_card(tile, is_switch && is_on);
        lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *meta = column(tile, 0, LV_SIZE_CONTENT, 4);
        lv_obj_set_flex_grow(meta, 1);
        lv_obj_t *name_lbl = text(meta, e.name, &ui_font_16,
                                  unavailable ? col_muted : col_text);
        lv_obj_set_width(name_lbl, LV_PCT(100));
        lv_label_set_long_mode(name_lbl, LV_LABEL_LONG_DOT);

        char state_buf[128];
        format_state(e, state_buf, sizeof(state_buf));
        lv_obj_t *state_lbl = text(meta, state_buf, &ui_font_14,
                                   (is_switch && is_on) ? col_accent : col_muted);
        lv_obj_set_width(state_lbl, LV_PCT(100));
        lv_label_set_long_mode(state_lbl, LV_LABEL_LONG_DOT);

        if (is_switch && !unavailable) {
            power_button(tile, is_on, toggle_entity, reinterpret_cast<void *>(i));
        }
    }
}

/** Render the modal Light settings dialog (brightness, Wit/Kleur tabs, per-entity Kelvin, RGB swatches). */
void render_light_dialog() {
    if (!dialog_light_id[0]) return;
    size_t total = 0;
    const PanelGroup *groups = nullptr;
    const PanelEntity *ents = active_entities(total, groups);
    size_t idx = total;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] == PanelGroup::Light &&
            std::strcmp(ents[i].id, dialog_light_id) == 0) {
            idx = i;
            break;
        }
    }
    if (idx >= total) {
        dialog_light_id[0] = '\0';
        return;
    }

    const PanelEntity &e = ents[idx];
    const bool is_on = std::strcmp(e.state, "on") == 0;
    const bool can_dim = (e.light_caps & LIGHT_CAP_DIM) != 0;
    const bool can_ct = (e.light_caps & LIGHT_CAP_CT) != 0;
    const bool can_color = (e.light_caps & LIGHT_CAP_COLOR) != 0;

    lv_obj_t *overlay = lv_obj_create(root);
    lv_obj_set_floating(overlay, true);
    lv_obj_set_size(overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(overlay, 0, 0);
    lv_obj_set_style_bg_color(overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_70, 0);
    lv_obj_set_style_border_width(overlay, 0, 0);
    lv_obj_set_style_radius(overlay, 0, 0);
    lv_obj_set_flex_flow(overlay, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(overlay, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *dlg = column(overlay, 480, LV_SIZE_CONTENT, 14);
    lv_obj_set_style_max_width(dlg, LV_PCT(92), 0);
    lv_obj_set_style_bg_color(dlg, lv_color_hex(0x202226), 0);
    lv_obj_set_style_bg_opa(dlg, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(dlg, 1, 0);
    lv_obj_set_style_border_color(dlg, lv_color_hex(0x343842), 0);
    lv_obj_set_style_radius(dlg, 18, 0);
    lv_obj_set_style_pad_all(dlg, 20, 0);

    // Dialog header
    lv_obj_t *top = row(dlg, LV_PCT(100), LV_SIZE_CONTENT, 10);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *title_lbl = text(top, e.name, &ui_font_24, col_text);
    lv_obj_set_flex_grow(title_lbl, 1);
    lv_label_set_long_mode(title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_t *close_btn = button(top, LV_SYMBOL_CLOSE, close_light_dialog, nullptr, false);
    lv_obj_set_size(close_btn, 44, 42);

    // Power row
    lv_obj_t *prow = row(dlg, LV_PCT(100), LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(prow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    text(prow, "Ingeschakeld", &ui_font_16, col_muted);
    lv_obj_t *pbtn = button(prow, is_on ? "Aan" : "Uit", toggle_entity, reinterpret_cast<void *>(idx), is_on);
    lv_obj_set_size(pbtn, 108, 40);

    // Brightness slider
    if (can_dim) {
        text(dlg, "Helderheid", &ui_font_16, col_text);
        lv_obj_t *srow = row(dlg, LV_PCT(100), LV_SIZE_CONTENT, 12);
        lv_obj_set_flex_align(srow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        const int bri = (e.brightness >= 1 && e.brightness <= 100) ? e.brightness : (is_on ? 100 : 1);
        lv_obj_t *sl = accent_slider(srow, 1, 100, bri);
        lv_obj_set_flex_grow(sl, 1);
        lv_obj_add_event_cb(sl, light_brightness_cb, LV_EVENT_PRESSED, reinterpret_cast<void *>(idx));
        lv_obj_add_event_cb(sl, light_brightness_cb, LV_EVENT_VALUE_CHANGED, reinterpret_cast<void *>(idx));
        lv_obj_add_event_cb(sl, light_brightness_cb, LV_EVENT_RELEASED, reinterpret_cast<void *>(idx));
        char bbuf[16];
        std::snprintf(bbuf, sizeof(bbuf), "%d%%", bri);
        text(srow, bbuf, &ui_font_16, col_accent);
    }

    // Mode tabs when both CT and Color are supported
    if (can_ct && can_color) {
        lv_obj_t *tabs = row(dlg, LV_PCT(100), LV_SIZE_CONTENT, 10);
        lv_obj_t *wit = button(tabs, "Wit", switch_dialog_mode, reinterpret_cast<void *>(0), !dialog_color_mode);
        lv_obj_t *kleur = button(tabs, "Kleur", switch_dialog_mode, reinterpret_cast<void *>(1), dialog_color_mode);
        lv_obj_set_flex_grow(wit, 1);
        lv_obj_set_flex_grow(kleur, 1);
    }

    // Color swatches OR per-entity Kelvin slider
    if (can_color && (!can_ct || dialog_color_mode)) {
        text(dlg, "Kleur", &ui_font_16, col_text);
        lv_obj_t *swatches = lv_obj_create(dlg);
        clear_box(swatches);
        lv_obj_set_width(swatches, LV_PCT(100));
        lv_obj_set_height(swatches, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(swatches, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(swatches, 12, 0);
        lv_obj_set_style_pad_column(swatches, 14, 0);

        for (size_t c = 0; c < sizeof(color_presets) / sizeof(*color_presets); ++c) {
            lv_obj_t *sw = lv_button_create(swatches);
            lv_obj_set_size(sw, 52, 52);
            lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(sw, lv_color_make(color_presets[c].r, color_presets[c].g, color_presets[c].b), 0);
            lv_obj_set_style_border_width(sw, 2, 0);
            lv_obj_set_style_border_color(sw, lv_color_hex(0x3A3F4A), 0);
            lv_obj_set_style_shadow_width(sw, 0, 0);
            lv_obj_add_event_cb(sw, light_color_cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(c));
        }
    } else if (can_ct) {
        const int min_k = e.min_kelvin ? static_cast<int>(e.min_kelvin) : 2000;
        const int max_k = (e.max_kelvin > min_k) ? static_cast<int>(e.max_kelvin) : 6500;
        const int cur_k = (e.kelvin >= min_k && e.kelvin <= max_k) ? static_cast<int>(e.kelvin)
                                                                   : (min_k + max_k) / 2;
        text(dlg, "Kleurtemperatuur", &ui_font_16, col_text);
        lv_obj_t *krow = row(dlg, LV_PCT(100), LV_SIZE_CONTENT, 12);
        lv_obj_set_flex_align(krow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *sl = accent_slider(krow, min_k, max_k, cur_k);
        lv_obj_set_flex_grow(sl, 1);
        lv_obj_add_event_cb(sl, light_kelvin_cb, LV_EVENT_PRESSED, reinterpret_cast<void *>(idx));
        lv_obj_add_event_cb(sl, light_kelvin_cb, LV_EVENT_VALUE_CHANGED, reinterpret_cast<void *>(idx));
        lv_obj_add_event_cb(sl, light_kelvin_cb, LV_EVENT_RELEASED, reinterpret_cast<void *>(idx));
        char kbuf[24];
        std::snprintf(kbuf, sizeof(kbuf), "%d K", cur_k);
        text(krow, kbuf, &ui_font_16, col_accent);

        char range_buf[48];
        std::snprintf(range_buf, sizeof(range_buf), "Warm wit (%d K)  —  Koel wit (%d K)", min_k, max_k);
        text(dlg, range_buf, &ui_font_14, col_muted);
    }

    lv_obj_t *done = button(dlg, "Gereed", close_light_dialog, nullptr, true);
    lv_obj_set_width(done, LV_PCT(100));
}

/** Replace '.' decimal separators with Dutch ',' in formatted numeric strings. */
void to_dutch_decimal(char *s) {
    for (; *s; ++s) {
        if (*s == '.') *s = ',';
    }
}

/** Render the shared room body (widgets, room media player, scenes, lights, switches, devices) for Home and Kamers. */
void render_room_body(lv_obj_t *content, bool portrait) {
    size_t total = 0;
    const PanelGroup *groups = nullptr;
    const PanelEntity *ents = active_entities(total, groups);

    // Top widgets strip (e.g. room temperature, humidity).
    size_t widget_count = 0;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] == PanelGroup::Widget) ++widget_count;
    }
    if (widget_count > 0) {
        lv_obj_t *widgets = lv_obj_create(content);
        clear_box(widgets);
        lv_obj_set_width(widgets, LV_PCT(100));
        lv_obj_set_height(widgets, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(widgets, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(widgets, 10, 0);
        lv_obj_set_style_pad_column(widgets, 10, 0);

        for (size_t i = 0; i < total; ++i) {
            if (groups[i] != PanelGroup::Widget) continue;
            const PanelEntity &w = ents[i];
            lv_obj_t *card = column(widgets, portrait ? LV_PCT(48) : 220, LV_SIZE_CONTENT, 4);
            style_card(card);
            char val[128];
            format_state(w, val, sizeof(val));
            text(card, val, &ui_font_24, col_accent);
            lv_obj_t *lbl = text(card, w.name, &ui_font_14, col_muted);
            lv_obj_set_width(lbl, LV_PCT(100));
            lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        }
    }

    // Room primary media player with cover art, Cast/Source popups, and inline volume slider.
    if (const PanelMediaPlayer *mp_ptr = active_room_media_player()) {
        const PanelMediaPlayer &mp = *mp_ptr;
        const bool playing = std::strcmp(mp.base.state, "playing") == 0;
        lv_obj_t *card = column(content, LV_PCT(100), LV_SIZE_CONTENT, 10);
        style_card(card, playing);

        lv_obj_t *mtop = row(card, LV_PCT(100), LV_SIZE_CONTENT, 12);
        lv_obj_set_flex_align(mtop, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        render_art_thumb(mtop, mp.art, 56, false);

        lv_obj_t *meta = lv_button_create(mtop);
        clear_box(meta);
        lv_obj_set_flex_grow(meta, 1);
        lv_obj_set_height(meta, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(meta, 2, 0);
        lv_obj_set_style_shadow_width(meta, 0, 0);
        lv_obj_add_event_cb(meta, open_media_dialog_cb, LV_EVENT_CLICKED,
                            reinterpret_cast<void *>(static_cast<uintptr_t>((0xFFu << 2) | static_cast<unsigned>(MediaDialog::Source))));
        text(meta, mp.base.name, &ui_font_14, col_accent);
        char headline[128];
        if (mp.title[0]) {
            std::snprintf(headline, sizeof(headline), "%s", mp.title);
        } else {
            format_state(mp.base, headline, sizeof(headline));
        }
        lv_obj_t *hl = text(meta, headline, &ui_font_20, col_text);
        lv_obj_set_width(hl, LV_PCT(100));
        lv_label_set_long_mode(hl, LV_LABEL_LONG_DOT);
        if (mp.artist[0]) {
            lv_obj_t *art = text(meta, mp.artist, &ui_font_14, col_muted);
            lv_obj_set_width(art, LV_PCT(100));
            lv_label_set_long_mode(art, LV_LABEL_LONG_DOT);
        }

        lv_obj_t *mbtns = row(mtop, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 8);
        lv_obj_t *pp = button(mbtns, playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY, media_action,
                              const_cast<char *>("media_play_pause"), true);
        lv_obj_set_size(pp, 50, 44);
        lv_obj_t *cast_b = button(mbtns, LV_SYMBOL_WIFI, open_media_dialog_cb,
                                  reinterpret_cast<void *>(static_cast<uintptr_t>((0xFFu << 2) | static_cast<unsigned>(MediaDialog::Cast))),
                                  false);
        lv_obj_set_size(cast_b, 48, 44);

        if (mp.volume >= 0) {
            lv_obj_t *vrow = row(card, LV_PCT(100), LV_SIZE_CONTENT, 12);
            lv_obj_set_flex_align(vrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            text(vrow, LV_SYMBOL_VOLUME_MAX, &ui_font_16, col_muted);
            lv_obj_t *vsl = accent_slider(vrow, 0, 100, mp.volume);
            lv_obj_set_flex_grow(vsl, 1);
            lv_obj_add_event_cb(vsl, media_volume_cb, LV_EVENT_PRESSED, nullptr);
            lv_obj_add_event_cb(vsl, media_volume_cb, LV_EVENT_VALUE_CHANGED, nullptr);
            lv_obj_add_event_cb(vsl, media_volume_cb, LV_EVENT_RELEASED, nullptr);
            char vbuf[16];
            std::snprintf(vbuf, sizeof(vbuf), "%d%%", static_cast<int>(mp.volume));
            text(vrow, vbuf, &ui_font_14, col_muted);
        }
    }

    // Room scenes chip row (if any scenes exist in the area).
    size_t scene_count = 0;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] == PanelGroup::Scene) ++scene_count;
    }
    if (scene_count > 0) {
        text(content, "Scènes", &ui_font_20, col_text);
        lv_obj_t *chips = lv_obj_create(content);
        clear_box(chips);
        lv_obj_set_width(chips, LV_PCT(100));
        lv_obj_set_height(chips, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(chips, 8, 0);
        lv_obj_set_style_pad_column(chips, 8, 0);
        for (size_t i = 0; i < total; ++i) {
            if (groups[i] != PanelGroup::Scene) continue;
            lv_obj_t *chip = button(chips, ents[i].name, activate_scene,
                                    reinterpret_cast<void *>(i), false);
            lv_obj_set_width(chip, LV_SIZE_CONTENT);
            lv_obj_set_height(chip, 42);
            lv_obj_set_style_pad_hor(chip, 18, 0);
        }
    }

    // Separate room categories: Licht, Schakelaars, Stopcontacten (met stekker-effect),
    // Energie (gegroepeerd per apparaat met metertje), Media (met cover art), en inklapbare Overige apparaten.
    light_section(content, portrait);
    entity_section(content, "Schakelaars", PanelGroup::Switch, true, portrait);

    // Stopcontacten above Energie, with recognizable plug/power effect.
    size_t outlet_cnt = 0;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] == PanelGroup::Outlet) ++outlet_cnt;
    }
    if (outlet_cnt > 0) {
        text(content, "Stopcontacten", &ui_font_20, col_text);
        lv_obj_t *ogrid = lv_obj_create(content);
        clear_box(ogrid);
        lv_obj_set_width(ogrid, LV_PCT(100));
        lv_obj_set_height(ogrid, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(ogrid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(ogrid, 10, 0);
        lv_obj_set_style_pad_column(ogrid, 10, 0);
        const int opct = portrait ? 48 : 31;
        for (size_t i = 0; i < total; ++i) {
            if (groups[i] != PanelGroup::Outlet) continue;
            const PanelEntity &oe = ents[i];
            const bool is_on = (std::strcmp(oe.state, "on") == 0);
            lv_obj_t *card = row(ogrid, LV_PCT(opct), 76, 10);
            style_card(card, is_on);
            lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            if (is_on) {
                lv_obj_set_style_border_color(card, lv_color_hex(0x22C55E), 0);
                lv_obj_set_style_border_width(card, 2, 0);
            }
            lv_obj_t *ic = text(card, LV_SYMBOL_CHARGE, &ui_font_20, is_on ? 0x22C55Eu : col_muted);
            lv_obj_set_event_bubble(ic, true);
            lv_obj_t *meta = column(card, 0, LV_SIZE_CONTENT, 2);
            lv_obj_set_flex_grow(meta, 1);
            lv_obj_t *nm = text(meta, oe.name, &ui_font_16, col_text);
            lv_obj_set_width(nm, LV_PCT(100));
            lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
            text(meta, is_on ? "Aan" : "Uit", &ui_font_14, is_on ? 0x22C55Eu : col_muted);
            lv_obj_t *pb = button(card, LV_SYMBOL_POWER,
                                  [](lv_event_t *ev) {
                                      const auto idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev));
                                      size_t cnt = 0;
                                      const PanelGroup *gs = nullptr;
                                      const PanelEntity *es = active_entities(cnt, gs);
                                      if (idx < cnt) trigger_active_action(es[idx].id, "toggle");
                                      last_touch = lv_tick_get();
                                  },
                                  reinterpret_cast<void *>(i), is_on);
            lv_obj_set_size(pb, 44, 42);
        }
    }

    // Energie: group entities sharing the same device prefix (e.g. "Kerstboom ...") into ONE card with mini meter bars.
    size_t energy_cnt = 0;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] == PanelGroup::Energy) ++energy_cnt;
    }
    if (energy_cnt > 0) {
        text(content, "Energie", &ui_font_20, col_text);
        lv_obj_t *egrid = lv_obj_create(content);
        clear_box(egrid);
        lv_obj_set_width(egrid, LV_PCT(100));
        lv_obj_set_height(egrid, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(egrid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(egrid, 10, 0);
        lv_obj_set_style_pad_column(egrid, 10, 0);

        struct EnergyGrp {
            char prefix[40];
            size_t idxs[6];
            size_t count;
        };
        static EnergyGrp egrps[16];
        size_t egrp_cnt = 0;
        for (size_t i = 0; i < total; ++i) {
            if (groups[i] != PanelGroup::Energy) continue;
            char pfx[40]{};
            const char *nm = ents[i].name;
            const char *sp = std::strchr(nm, ' ');
            const size_t plen = sp ? static_cast<size_t>(sp - nm) : std::strlen(nm);
            const size_t cpy = (plen < sizeof(pfx) - 1) ? plen : (sizeof(pfx) - 1);
            std::memcpy(pfx, nm, cpy);
            pfx[cpy] = '\0';

            size_t found = egrp_cnt;
            for (size_t g = 0; g < egrp_cnt; ++g) {
                bool same = true;
                for (size_t k = 0;; ++k) {
                    char a = egrps[g].prefix[k], b = pfx[k];
                    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                    if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
                    if (a != b) { same = false; break; }
                    if (!a) break;
                }
                if (same) { found = g; break; }
            }
            if (found == egrp_cnt) {
                if (egrp_cnt >= 16) continue;
                egrps[egrp_cnt] = {};
                std::snprintf(egrps[egrp_cnt].prefix, sizeof(egrps[egrp_cnt].prefix), "%s", pfx);
                ++egrp_cnt;
            }
            if (egrps[found].count < 6) egrps[found].idxs[egrps[found].count++] = i;
        }

        const int epct = portrait ? 100 : 48;
        for (size_t g = 0; g < egrp_cnt; ++g) {
            lv_obj_t *card = column(egrid, LV_PCT(epct), LV_SIZE_CONTENT, 6);
            style_card(card);
            lv_obj_set_style_pad_all(card, 12, 0);

            lv_obj_t *hdr = row(card, LV_PCT(100), LV_SIZE_CONTENT, 6);
            lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            text(hdr, LV_SYMBOL_CHARGE, &ui_font_14, col_accent);
            text(hdr, egrps[g].prefix, &ui_font_16, col_text);

            for (size_t m = 0; m < egrps[g].count; ++m) {
                const PanelEntity &ee = ents[egrps[g].idxs[m]];
                const char *sub = ee.name;
                const size_t pl = std::strlen(egrps[g].prefix);
                if (egrps[g].count > 1 && std::strlen(sub) > pl && sub[pl] == ' ') sub += pl + 1;

                lv_obj_t *mrow = row(card, LV_PCT(100), LV_SIZE_CONTENT, 8);
                lv_obj_set_flex_align(mrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
                lv_obj_t *ml = text(mrow, sub, &ui_font_14, col_muted);
                lv_obj_set_width(ml, 0);
                lv_obj_set_flex_grow(ml, 1);
                lv_label_set_long_mode(ml, LV_LABEL_LONG_DOT);
                char vb[48];
                format_state(ee, vb, sizeof(vb));
                to_dutch_decimal(vb);
                text(mrow, vb, &ui_font_14, col_text);

                // Parse numeric value for a compact mini visual meter bar.
                char *endp = nullptr;
                const float val = std::strtof(ee.state, &endp);
                if (endp && endp != ee.state && val >= 0.0f) {
                    float scale = 100.0f;
                    if (std::strcmp(ee.unit, "W") == 0) scale = 2500.0f;
                    else if (std::strcmp(ee.unit, "kWh") == 0) scale = 10.0f;
                    else if (std::strcmp(ee.unit, "V") == 0) scale = 250.0f;
                    else if (std::strcmp(ee.unit, "A") == 0) scale = 16.0f;
                    else if (std::strcmp(ee.unit, "m³") == 0) scale = 10.0f;
                    int pct = static_cast<int>((val / scale) * 100.0f);
                    if (pct < 2 && val > 0.0f) pct = 2;
                    if (pct > 100) pct = 100;
                    lv_obj_t *mb = lv_bar_create(card);
                    lv_obj_set_size(mb, LV_PCT(100), 5);
                    lv_bar_set_range(mb, 0, 100);
                    lv_bar_set_value(mb, pct, LV_ANIM_OFF);
                    lv_obj_set_style_bg_color(mb, lv_color_hex(0x232833), LV_PART_MAIN);
                    lv_obj_set_style_bg_color(mb, lv_color_hex(col_accent), LV_PART_INDICATOR);
                    lv_obj_set_style_radius(mb, 3, LV_PART_MAIN);
                    lv_obj_set_style_radius(mb, 3, LV_PART_INDICATOR);
                }
            }
        }
    }

    // Media players inside this room (with cover art inside each tile!).
    size_t media_count = 0;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] == PanelGroup::Media) ++media_count;
    }
    if (media_count > 0) {
        text(content, "Media", &ui_font_20, col_text);
        lv_obj_t *mgrid = lv_obj_create(content);
        clear_box(mgrid);
        lv_obj_set_width(mgrid, LV_PCT(100));
        lv_obj_set_height(mgrid, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(mgrid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(mgrid, 10, 0);
        lv_obj_set_style_pad_column(mgrid, 10, 0);
        const int mp_pct = portrait ? 48 : 31;
        for (size_t i = 0; i < total; ++i) {
            if (groups[i] != PanelGroup::Media) continue;
            const PanelEntity &mp = ents[i];
            const bool is_play = std::strcmp(mp.state, "playing") == 0;
            lv_obj_t *tile = row(mgrid, LV_PCT(mp_pct), 88, 10);
            style_card(tile, is_play);
            lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

            render_art_thumb(tile, mp.art, 56, false);

            lv_obj_t *meta = column(tile, 0, LV_SIZE_CONTENT, 3);
            lv_obj_set_flex_grow(meta, 1);
            lv_obj_t *nm = text(meta, mp.name, &ui_font_16, col_text);
            lv_obj_set_width(nm, LV_PCT(100));
            lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
            char st_buf[sizeof(mp.title)];
            if (mp.title[0]) std::snprintf(st_buf, sizeof(st_buf), "%s", mp.title);
            else format_state(mp, st_buf, sizeof(st_buf));
            lv_obj_t *sl = text(meta, st_buf, &ui_font_14, is_play ? col_accent : col_muted);
            lv_obj_set_width(sl, LV_PCT(100));
            lv_label_set_long_mode(sl, LV_LABEL_LONG_DOT);

            lv_obj_t *pp = button(tile, is_play ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY,
                                  [](lv_event_t *ev) {
                                      const auto idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev));
                                      size_t cnt = 0;
                                      const PanelGroup *gs = nullptr;
                                      const PanelEntity *es = active_entities(cnt, gs);
                                      if (idx < cnt) trigger_active_action(es[idx].id, "media_play_pause");
                                      last_touch = lv_tick_get();
                                  },
                                  reinterpret_cast<void *>(i), is_play);
            lv_obj_set_size(pp, 44, 42);
        }
    }

    // Foldable "Overige apparaten" (Sensoren, Overigen — Stopcontacten staan nu boven Energie).
    size_t sensor_cnt = 0, dev_cnt = 0;
    for (size_t i = 0; i < total; ++i) {
        if (groups[i] == PanelGroup::Sensor) ++sensor_cnt;
        else if (groups[i] == PanelGroup::Device) ++dev_cnt;
    }
    const size_t other_total = sensor_cnt + dev_cnt;
    if (other_total > 0) {
        char fold_lbl[80];
        std::snprintf(fold_lbl, sizeof(fold_lbl), "%s Overige apparaten (%zu)",
                      other_devices_expanded ? LV_SYMBOL_DOWN : LV_SYMBOL_RIGHT, other_total);
        lv_obj_t *fold_btn = button(content, fold_lbl, toggle_other_devices_cb, nullptr, other_devices_expanded);
        lv_obj_set_width(fold_btn, LV_PCT(100));
        lv_obj_set_height(fold_btn, 48);
        if (other_devices_expanded) {
            entity_section(content, "Sensoren", PanelGroup::Sensor, false, portrait);
            entity_section(content, "Overigen", PanelGroup::Device, false, portrait);
        }
    }
}

/** Render the room-scoped Home screen matching prototype/app.js + docs/ONTWERP.md. */
void home(lv_obj_t *body, bool portrait) {
    lv_obj_t *content = column(body, LV_PCT(100), LV_PCT(100), 16);
    lv_obj_set_style_pad_all(content, 24, 0);
    lv_obj_set_scrollable(content, true);

    // Header: moon button (top-left) + display/room title, connection badge, refresh button.
    lv_obj_t *header = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *header_left = row(header, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(header_left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    moon_button(header_left);

    lv_obj_t *title_col = column(header_left, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 2);
    char heading_buf[110];
    std::snprintf(heading_buf, sizeof(heading_buf), "%s.",
                  snapshot.area[0] ? snapshot.area : (snapshot.display_name[0] ? snapshot.display_name : "Home"));
    text(title_col, heading_buf, &ui_font_28, col_text);
    if (snapshot.display_name[0] && std::strcmp(snapshot.display_name, snapshot.area) != 0) {
        text(title_col, snapshot.display_name, &ui_font_14, col_accent);
    }

    lv_obj_t *header_right = row(header, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 10);
    lv_obj_set_flex_align(header_right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *badge = lv_obj_create(header_right);
    lv_obj_set_size(badge, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(badge, lv_color_hex(snapshot.stale ? col_warn_bg : col_active_bg), 0);
    lv_obj_set_style_border_width(badge, 0, 0);
    lv_obj_set_style_radius(badge, 12, 0);
    lv_obj_set_style_pad_ver(badge, 6, 0);
    lv_obj_set_style_pad_hor(badge, 12, 0);
    text(badge, snapshot.stale ? "Offline" : "Verbonden", &ui_font_14,
         snapshot.stale ? col_warn_text : col_accent);

    lv_obj_t *refresh_btn = button(header_right, LV_SYMBOL_REFRESH, refresh_home, nullptr, false);
    lv_obj_set_size(refresh_btn, 44, 40);

    if (snapshot.stale) {
        lv_obj_t *warn = lv_obj_create(content);
        lv_obj_set_width(warn, LV_PCT(100));
        lv_obj_set_height(warn, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(warn, lv_color_hex(col_warn_bg), 0);
        lv_obj_set_style_border_width(warn, 0, 0);
        lv_obj_set_style_radius(warn, 10, 0);
        lv_obj_set_style_pad_all(warn, 12, 0);
        lv_obj_t *wtxt = text(warn,
                              snapshot.message[0] ? snapshot.message
                                                  : "Verbinding verbroken - gegevens zijn mogelijk verouderd.",
                              &ui_font_14, col_warn_text);
        lv_obj_set_width(wtxt, LV_PCT(100));
        lv_label_set_long_mode(wtxt, LV_LABEL_LONG_WRAP);
    }

    render_room_body(content, portrait);
}

/** Kamers page navigation callbacks (floor picker -> room picker -> room controls). */
void select_floor_cb(lv_event_t *event) {
    selected_floor_idx = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
    selected_room_id[0] = '\0';
    dialog_light_id[0] = '\0';
    render();
    last_touch = lv_tick_get();
}

void back_to_floors_cb(lv_event_t *) {
    selected_floor_idx = -1;
    selected_room_id[0] = '\0';
    dialog_light_id[0] = '\0';
    panel_fetch_rooms();
    render();
    last_touch = lv_tick_get();
}

void back_to_floor_rooms_cb(lv_event_t *) {
    selected_room_id[0] = '\0';
    dialog_light_id[0] = '\0';
    panel_fetch_rooms();
    render();
    last_touch = lv_tick_get();
}

void select_room_cb(lv_event_t *event) {
    const auto packed = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    const size_t fidx = packed >> 8;
    const size_t ridx = packed & 0xFFu;
    if (fidx < snapshot.floor_count && fidx < 8 && ridx < snapshot.floors[fidx].room_count && ridx < 12) {
        std::snprintf(selected_room_id, sizeof(selected_room_id), "%s", snapshot.floors[fidx].rooms[ridx].id);
        dialog_light_id[0] = '\0';
        panel_fetch_room(selected_room_id);
        render();
    }
    last_touch = lv_tick_get();
}

void refresh_rooms_cb(lv_event_t *) {
    if (selected_room_id[0]) panel_fetch_room(selected_room_id);
    else panel_fetch_rooms();
    last_touch = lv_tick_get();
}

/** Draw the graphical vector house cross-section highlighting the given floor level (matching prototype floorArt). */
void draw_floor_house(lv_obj_t *parent, int8_t level, bool lights_on) {
    static constexpr lv_point_precise_t roof_pts[] = {{24, 38}, {90, 6}, {156, 38}};
    static constexpr lv_point_precise_t wall_pts[] = {{36, 34}, {36, 102}, {144, 102}, {144, 34}};
    static constexpr lv_point_precise_t div1_pts[] = {{36, 56}, {144, 56}};
    static constexpr lv_point_precise_t div2_pts[] = {{36, 79}, {144, 79}};
    static constexpr lv_point_precise_t ground_pts[] = {{14, 102}, {166, 102}};

    lv_obj_t *canvas = lv_obj_create(parent);
    clear_box(canvas);
    lv_obj_set_size(canvas, 180, 110);
    lv_obj_set_event_bubble(canvas, true);

    // Highlighted band for this floor level (0=ground, 1=first, >=2=attic, <0=outside/other).
    lv_obj_t *band = lv_obj_create(canvas);
    clear_box(band);
    const uint32_t hi_col = lights_on ? 0xF59E0B : col_accent;
    lv_obj_set_style_bg_color(band, lv_color_hex(hi_col), 0);
    lv_obj_set_style_bg_opa(band, LV_OPA_50, 0);
    lv_obj_set_style_border_width(band, 1, 0);
    lv_obj_set_style_border_color(band, lv_color_hex(hi_col), 0);
    lv_obj_set_style_radius(band, 4, 0);
    lv_obj_set_event_bubble(band, true);
    if (level == 0) {
        lv_obj_set_pos(band, 38, 80);
        lv_obj_set_size(band, 104, 21);
    } else if (level == 1) {
        lv_obj_set_pos(band, 38, 57);
        lv_obj_set_size(band, 104, 21);
    } else if (level >= 2) {
        lv_obj_set_pos(band, 48, 35);
        lv_obj_set_size(band, 84, 20);
    } else {
        lv_obj_set_pos(band, 18, 96);
        lv_obj_set_size(band, 144, 7);
    }

    auto stroke_line = [&](const lv_point_precise_t *pts, uint32_t cnt, uint32_t col, int w) {
        lv_obj_t *l = lv_line_create(canvas);
        lv_line_set_points(l, pts, cnt);
        lv_obj_set_style_line_color(l, lv_color_hex(col), 0);
        lv_obj_set_style_line_width(l, w, 0);
        lv_obj_set_style_line_rounded(l, true, 0);
        lv_obj_set_event_bubble(l, true);
    };
    stroke_line(wall_pts, 4, 0x82868E, 2);
    stroke_line(roof_pts, 3, 0x98A0AD, 3);
    stroke_line(div1_pts, 2, 0x676C75, 1);
    stroke_line(div2_pts, 2, 0x676C75, 1);
    stroke_line(ground_pts, 2, 0x676C75, 2);

    // Subtle house windows across the 3 stories.
    constexpr int win_y[3] = {39, 61, 84};
    constexpr int win_x[2] = {50, 110};
    for (int wy : win_y) {
        for (int wx : win_x) {
            lv_obj_t *win = lv_obj_create(canvas);
            clear_box(win);
            lv_obj_set_pos(win, wx, wy);
            lv_obj_set_size(win, 20, 12);
            lv_obj_set_style_bg_color(win, lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_style_bg_opa(win, LV_OPA_10, 0);
            lv_obj_set_style_border_width(win, 1, 0);
            lv_obj_set_style_border_color(win, lv_color_hex(0x80858C), 0);
            lv_obj_set_style_radius(win, 2, 0);
            lv_obj_set_event_bubble(win, true);
        }
    }
}

/** Render the Kamers page: graphical Floor picker -> Room picker -> exact Home-style room controls. */
void rooms_page(lv_obj_t *body, bool portrait) {
    lv_obj_t *content = column(body, LV_PCT(100), LV_PCT(100), 16);
    lv_obj_set_style_pad_all(content, 24, 0);
    lv_obj_set_scrollable(content, true);

    // Header: moon button + title + refresh button.
    lv_obj_t *header = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *hleft = row(header, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(hleft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    moon_button(hleft);

    const bool floor_valid =
        selected_floor_idx >= 0 && static_cast<size_t>(selected_floor_idx) < snapshot.floor_count;

    char heading[112] = "Kamers.";
    if (selected_room_id[0] && snapshot.room_view.area_name[0]) {
        std::snprintf(heading, sizeof(heading), "%s.", snapshot.room_view.area_name);
    } else if (floor_valid) {
        std::snprintf(heading, sizeof(heading), "%s.", snapshot.floors[selected_floor_idx].name);
    }
    text(hleft, heading, &ui_font_28, col_text);

    lv_obj_t *ref_btn = button(header, LV_SYMBOL_REFRESH, refresh_rooms_cb, nullptr, false);
    lv_obj_set_size(ref_btn, 44, 40);

    // Breadcrumb navigation chips when inside a floor or room.
    if (floor_valid || selected_room_id[0]) {
        lv_obj_t *crumbs = row(content, LV_PCT(100), LV_SIZE_CONTENT, 8);
        lv_obj_set_flex_align(crumbs, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *b_fl = button(crumbs, LV_SYMBOL_LEFT " Verdiepingen", back_to_floors_cb, nullptr, false);
        lv_obj_set_width(b_fl, LV_SIZE_CONTENT);
        lv_obj_set_height(b_fl, 40);
        lv_obj_set_style_pad_hor(b_fl, 16, 0);
        if (floor_valid) {
            char fl_lbl[80];
            if (selected_room_id[0]) {
                std::snprintf(fl_lbl, sizeof(fl_lbl), LV_SYMBOL_LEFT " %s", snapshot.floors[selected_floor_idx].name);
            } else {
                std::snprintf(fl_lbl, sizeof(fl_lbl), "%s", snapshot.floors[selected_floor_idx].name);
            }
            lv_obj_t *b_rm = button(crumbs, fl_lbl, back_to_floor_rooms_cb, nullptr, !selected_room_id[0]);
            lv_obj_set_width(b_rm, LV_SIZE_CONTENT);
            lv_obj_set_height(b_rm, 40);
            lv_obj_set_style_pad_hor(b_rm, 16, 0);
        }
    }

    // Step 3: Room Control View (exact same layout as Home!).
    if (selected_room_id[0]) {
        if (snapshot.room_view.loading && !in_room_detail_context()) {
            lv_obj_t *lc = column(content, LV_PCT(100), LV_SIZE_CONTENT, 8);
            style_card(lc);
            text(lc, "Ruimte laden...", &ui_font_20, col_accent);
            return;
        }
        if (!in_room_detail_context()) {
            lv_obj_t *ec = column(content, LV_PCT(100), LV_SIZE_CONTENT, 8);
            style_card(ec);
            text(ec, "Ruimte kon niet worden geladen.", &ui_font_20, col_warn_text);
            text(ec, "Controleer of Home Control Center in HACS op v0.2.2+ staat.", &ui_font_14, col_muted);
            return;
        }
        render_room_body(content, portrait);
        return;
    }

    // Loading / empty state for floors list.
    if (snapshot.floors_loading && !snapshot.floors_loaded) {
        lv_obj_t *lc = column(content, LV_PCT(100), LV_SIZE_CONTENT, 8);
        style_card(lc);
        text(lc, "Verdiepingen en ruimtes ophalen...", &ui_font_20, col_accent);
        return;
    }
    if (snapshot.floor_count == 0) {
        lv_obj_t *ec = column(content, LV_PCT(100), LV_SIZE_CONTENT, 8);
        style_card(ec);
        text(ec, "Geen verdiepingen of ruimtes gevonden", &ui_font_20, col_text);
        text(ec, "Maak ruimtes (Areas) en verdiepingen (Floors) aan in Home Assistant of update HACS naar v0.2.2.",
             &ui_font_14, col_muted);
        return;
    }

    // Step 2: Room picker inside the chosen floor.
    if (floor_valid) {
        const PanelFloorSummary &fl = snapshot.floors[selected_floor_idx];
        text(content, "Kies een ruimte om te bedienen", &ui_font_16, col_muted);

        lv_obj_t *grid = lv_obj_create(content);
        clear_box(grid);
        lv_obj_set_width(grid, LV_PCT(100));
        lv_obj_set_height(grid, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(grid, 12, 0);
        lv_obj_set_style_pad_column(grid, 12, 0);

        const int tile_pct = portrait ? 48 : 31;
        for (size_t r = 0; r < fl.room_count && r < 12; ++r) {
            const PanelRoomSummary &rm = fl.rooms[r];
            const bool any_on = rm.lights_on > 0;
            const uintptr_t packed = (static_cast<uintptr_t>(selected_floor_idx) << 8) | r;

            lv_obj_t *card = lv_button_create(grid);
            lv_obj_set_width(card, LV_PCT(tile_pct));
            lv_obj_set_height(card, LV_SIZE_CONTENT);
            style_card(card, any_on);
            lv_obj_set_style_pad_all(card, 18, 0);
            lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_row(card, 8, 0);
            lv_obj_set_style_shadow_width(card, 0, 0);
            lv_obj_add_event_cb(card, select_room_cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(packed));

            lv_obj_t *top = row(card, LV_PCT(100), LV_SIZE_CONTENT, 8);
            lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_event_bubble(top, true);
            lv_obj_t *nm = text(top, rm.name, &ui_font_20, col_text);
            lv_obj_set_flex_grow(nm, 1);
            lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
            lv_obj_set_event_bubble(nm, true);
            text(top, LV_SYMBOL_RIGHT, &ui_font_16, col_muted);

            char meta_line[64] = "";
            if (rm.temp[0] && rm.humidity[0]) {
                std::snprintf(meta_line, sizeof(meta_line), "%s  ·  %s", rm.temp, rm.humidity);
                to_dutch_decimal(meta_line);
            } else if (rm.temp[0]) {
                std::snprintf(meta_line, sizeof(meta_line), "%s", rm.temp);
                to_dutch_decimal(meta_line);
            } else if (rm.humidity[0]) {
                std::snprintf(meta_line, sizeof(meta_line), "%s", rm.humidity);
            }
            if (meta_line[0]) text(card, meta_line, &ui_font_14, col_accent);

            char light_line[48];
            if (rm.lights_total == 0) {
                std::snprintf(light_line, sizeof(light_line), "Geen lampen");
            } else if (rm.lights_on > 0) {
                std::snprintf(light_line, sizeof(light_line), "%u van %u lampen aan",
                              static_cast<unsigned>(rm.lights_on), static_cast<unsigned>(rm.lights_total));
            } else {
                std::snprintf(light_line, sizeof(light_line), "Alles uit (%u lampen)",
                              static_cast<unsigned>(rm.lights_total));
            }
            text(card, light_line, &ui_font_14, any_on ? 0xF59E0B : col_muted);
        }
        return;
    }

    // Step 1: Graphical Floor selector (house cross-section per floor!).
    text(content, "Kies een verdieping", &ui_font_16, col_muted);

    lv_obj_t *fgrid = lv_obj_create(content);
    clear_box(fgrid);
    lv_obj_set_width(fgrid, LV_PCT(100));
    lv_obj_set_height(fgrid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(fgrid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(fgrid, 14, 0);
    lv_obj_set_style_pad_column(fgrid, 14, 0);

    const int f_pct = portrait ? 48 : (snapshot.floor_count <= 2 ? 48 : 31);
    for (size_t i = 0; i < snapshot.floor_count && i < 8; ++i) {
        const PanelFloorSummary &fl = snapshot.floors[i];
        const bool any_on = fl.lights_on > 0;

        lv_obj_t *card = lv_button_create(fgrid);
        lv_obj_set_width(card, LV_PCT(f_pct));
        lv_obj_set_height(card, LV_SIZE_CONTENT);
        style_card(card, any_on);
        lv_obj_set_style_pad_all(card, 18, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(card, 8, 0);
        lv_obj_set_style_shadow_width(card, 0, 0);
        lv_obj_add_event_cb(card, select_floor_cb, LV_EVENT_CLICKED,
                            reinterpret_cast<void *>(static_cast<intptr_t>(i)));

        draw_floor_house(card, fl.level, any_on);

        lv_obj_t *fn = text(card, fl.name, &ui_font_20, col_text);
        lv_obj_set_style_text_align(fn, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_event_bubble(fn, true);

        char sub[64];
        if (any_on) {
            std::snprintf(sub, sizeof(sub), "%u %s  ·  %u lamp%s aan",
                          static_cast<unsigned>(fl.room_count),
                          fl.room_count == 1 ? "ruimte" : "ruimtes",
                          static_cast<unsigned>(fl.lights_on),
                          fl.lights_on == 1 ? "" : "en");
        } else {
            std::snprintf(sub, sizeof(sub), "%u %s",
                          static_cast<unsigned>(fl.room_count),
                          fl.room_count == 1 ? "ruimte" : "ruimtes");
        }
        lv_obj_t *fs = text(card, sub, &ui_font_14, any_on ? 0xF59E0B : col_muted);
        lv_obj_set_style_text_align(fs, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_event_bubble(fs, true);
    }
}

/** Format a numeric energy value in Dutch notation (matching HA Energy Dashboard), or "--" if absent. */
void format_dutch_metric(bool has, float val, const char *unit, bool fixed_two_dec, char *out, size_t cap) {
    if (!has) {
        std::snprintf(out, cap, "-- %s", unit);
        return;
    }
    const double av = std::fabs(static_cast<double>(val));
    if (fixed_two_dec) {
        std::snprintf(out, cap, "%.2f %s", static_cast<double>(val), unit);
    } else if (av < 0.005) {
        std::snprintf(out, cap, "0 %s", unit);
    } else if (av >= 100.0) {
        std::snprintf(out, cap, "%.0f %s", static_cast<double>(val), unit);
    } else if (av >= 10.0) {
        std::snprintf(out, cap, "%.1f %s", static_cast<double>(val), unit);
    } else {
        std::snprintf(out, cap, "%.2f %s", static_cast<double>(val), unit);
    }
    to_dutch_decimal(out);
}

/** Format a live Watt metric cleanly in Dutch notation. */
void format_watts(bool has, float val, char *out, size_t cap) {
    if (!has) {
        std::snprintf(out, cap, "-- W");
        return;
    }
    std::snprintf(out, cap, "%.0f W", static_cast<double>(val));
}

/** Blend an accent hex color with dark matte #0E1013 (~24%) for authentic HomeWizard dark arc tracks. */
uint32_t hw_tint_track(uint32_t hex) {
    const uint32_t r = (((hex >> 16) & 0xFFu) * 24u + 0x0Eu * 76u) / 100u;
    const uint32_t g = (((hex >> 8) & 0xFFu) * 24u + 0x10u * 76u) / 100u;
    const uint32_t b = ((hex & 0xFFu) * 24u + 0x13u * 76u) / 100u;
    return (r << 16) | (g << 8) | b;
}

lv_point_precise_t solar_dotted_pts[2];

/** Render a HomeWizard-style proportional circular arc gauge at an exact center (cx, cy). */
void hw_arc_gauge(lv_obj_t *stage, int cx, int cy, int diameter, int arc_width,
                  uint32_t accent, uint8_t progress_pct,
                  const char *value_str, const char *unit_str,
                  const char *top_label, bool is_hero, bool is_mini) {
    lv_obj_t *box = lv_obj_create(stage);
    clear_box(box);
    lv_obj_set_size(box, diameter, diameter);
    lv_obj_set_pos(box, cx - diameter / 2, cy - diameter / 2);
    lv_obj_set_event_bubble(box, true);

    lv_obj_t *arc = lv_arc_create(box);
    lv_obj_set_size(arc, diameter, diameter);
    lv_obj_center(arc);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_range(arc, 0, 100);
    lv_arc_set_value(arc, progress_pct > 100 ? 100 : progress_pct);
    lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
    lv_obj_set_clickable(arc, false);
    lv_obj_set_event_bubble(arc, true);

    lv_obj_set_style_arc_color(arc, lv_color_hex(hw_tint_track(accent)), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, arc_width, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);

    lv_obj_set_style_arc_color(arc, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc, arc_width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, progress_pct > 0 ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_INDICATOR);

    if (top_label && top_label[0] && !is_hero) {
        if (is_mini) {
            // Place mini-ring label cleanly above the ring so "0 W" sits centered inside.
            lv_obj_t *tl = text(stage, top_label, &ui_font_14, col_muted);
            lv_obj_set_width(tl, diameter + 40);
            lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
            lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
            lv_obj_set_pos(tl, cx - (diameter + 40) / 2, cy - diameter / 2 - 22);
            lv_obj_set_event_bubble(tl, true);
        } else {
            // Place secondary ring label cleanly below the arc so long names never clip into the ring.
            lv_obj_t *tl = text(stage, top_label, &ui_font_14, col_muted);
            lv_obj_set_width(tl, diameter + 48);
            lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
            lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
            lv_obj_set_pos(tl, cx - (diameter + 48) / 2, cy + diameter / 2 + 8);
            lv_obj_set_event_bubble(tl, true);
        }
    }

    const lv_font_t *val_font = is_hero ? &ui_font_28 : (is_mini ? &ui_font_16 : (diameter >= 152 ? &ui_font_24 : &ui_font_20));
    lv_obj_t *vl = text(box, value_str && value_str[0] ? value_str : "--", val_font, col_text);
    lv_obj_set_width(vl, diameter - arc_width * 2 - 10);
    lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(vl, LV_LABEL_LONG_DOT);
    lv_obj_align(vl, LV_ALIGN_CENTER, 0, is_hero ? -12 : (is_mini ? -9 : -10));
    lv_obj_set_event_bubble(vl, true);

    if (unit_str && unit_str[0]) {
        const lv_font_t *unit_font = is_hero ? &ui_font_20 : (is_mini ? &ui_font_14 : &ui_font_16);
        lv_obj_t *ul = text(box, unit_str, unit_font, accent);
        lv_obj_set_width(ul, diameter - arc_width * 2 - 12);
        lv_obj_set_style_text_align(ul, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(ul, LV_ALIGN_CENTER, 0, is_hero ? 22 : (is_mini ? 12 : 18));
        lv_obj_set_event_bubble(ul, true);
    }
}

/** Draw the HomeWizard dotted connector line between the Hero circle and the diagonal Solar mini-circle. */
void hw_solar_dotted_line(lv_obj_t *stage, int hx, int hy, int hr, int sx, int sy, int sr, uint32_t color) {
    const float dx = static_cast<float>(sx - hx);
    const float dy = static_cast<float>(sy - hy);
    const float dist = std::sqrt(dx * dx + dy * dy);
    if (dist < 1.0f) return;
    const float ux = dx / dist;
    const float uy = dy / dist;
    solar_dotted_pts[0] = {
        static_cast<lv_value_precise_t>(hx + ux * static_cast<float>(hr + 6)),
        static_cast<lv_value_precise_t>(hy + uy * static_cast<float>(hr + 6)),
    };
    solar_dotted_pts[1] = {
        static_cast<lv_value_precise_t>(sx - ux * static_cast<float>(sr + 6)),
        static_cast<lv_value_precise_t>(sy - uy * static_cast<float>(sr + 6)),
    };
    lv_obj_t *line = lv_line_create(stage);
    lv_line_set_points(line, solar_dotted_pts, 2);
    lv_obj_set_style_line_color(line, lv_color_hex(color), 0);
    lv_obj_set_style_line_width(line, 3, 0);
    lv_obj_set_style_line_dash_width(line, 6, 0);
    lv_obj_set_style_line_dash_gap(line, 6, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_obj_set_style_line_opa(line, LV_OPA_90, 0);
    lv_obj_set_event_bubble(line, true);
}

/** Render a HomeWizard-style right-side / bottom horizontal metric bar row. */
void hw_metric_bar(lv_obj_t *parent, const PanelEnergyGauge &g, int width) {
    lv_obj_t *item = column(parent, width, LV_SIZE_CONTENT, 6);
    lv_obj_set_style_bg_color(item, lv_color_hex(0x14171D), 0);
    lv_obj_set_style_bg_opa(item, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(item, 1, 0);
    lv_obj_set_style_border_color(item, lv_color_hex(0x232833), 0);
    lv_obj_set_style_radius(item, 14, 0);
    lv_obj_set_style_pad_hor(item, 14, 0);
    lv_obj_set_style_pad_ver(item, 10, 0);
    lv_obj_set_event_bubble(item, true);

    const int inner_w = width - 28;
    lv_obj_t *top = row(item, inner_w, LV_SIZE_CONTENT, 8);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_event_bubble(top, true);
    lv_obj_t *lbl = text(top, g.name[0] ? g.name : g.id, &ui_font_14, col_muted);
    lv_obj_set_width(lbl, 0);
    lv_obj_set_flex_grow(lbl, 1);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_event_bubble(lbl, true);

    char vbuf[48];
    if (g.state[0]) {
        if (g.has_numeric && std::strcmp(g.unit, "W") == 0) {
            std::snprintf(vbuf, sizeof(vbuf), "%.0f", static_cast<double>(g.numeric));
        } else {
            std::snprintf(vbuf, sizeof(vbuf), "%s", g.state);
        }
        to_dutch_decimal(vbuf);
    } else {
        std::snprintf(vbuf, sizeof(vbuf), "--");
    }
    lv_obj_t *val_row = row(top, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 4);
    lv_obj_set_flex_align(val_row, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_event_bubble(val_row, true);
    text(val_row, vbuf, &ui_font_20, col_text);
    if (g.unit[0]) text(val_row, g.unit, &ui_font_14, g.color);

    lv_obj_t *bar = lv_bar_create(item);
    lv_obj_set_size(bar, inner_w, 8);
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, g.progress > 100 ? 100 : g.progress, LV_ANIM_OFF);
    lv_obj_set_style_radius(bar, 4, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 4, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar, lv_color_hex(hw_tint_track(g.color)), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(g.color), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_clickable(bar, false);
    lv_obj_set_event_bubble(bar, true);
}

/** Draw one styled line on the 5-node HA Energieverdeling canvas. */
void draw_flow_line(lv_obj_t *canvas, const lv_point_precise_t *pts, uint32_t count,
                    uint32_t color, int width = 2) {
    lv_obj_t *line = lv_line_create(canvas);
    lv_line_set_points(line, pts, count);
    lv_obj_set_style_line_color(line, lv_color_hex(color), 0);
    lv_obj_set_style_line_width(line, width, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_obj_set_style_line_opa(line, LV_OPA_COVER, 0);
}

/** Register a glowing animated flow dot traveling continuously along a polyline path. */
void add_flow_dot_anim(lv_obj_t *canvas, const lv_point_precise_t *pts, uint32_t count,
                       int diameter, uint32_t color, float speed, float init_phase = 0.0f) {
    if (!pts || count < 2 || flow_dot_count >= 5) return;
    lv_obj_t *dot = lv_obj_create(canvas);
    clear_box(dot);
    lv_obj_set_size(dot, diameter, diameter);
    lv_obj_set_pos(dot, static_cast<int>(pts[0].x) - diameter / 2,
                   static_cast<int>(pts[0].y) - diameter / 2);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(dot, 14, 0);
    lv_obj_set_style_shadow_spread(dot, 2, 0);
    lv_obj_set_style_shadow_color(dot, lv_color_hex(color), 0);
    lv_obj_set_style_shadow_opa(dot, LV_OPA_70, 0);
    flow_dots[flow_dot_count++] = {dot, pts, count, diameter, init_phase, speed};
}

/** Advance all active energy flow dots smoothly along their lines/curves. */
void flow_anim_timer(lv_timer_t *) {
    if (snapshot.ota_active || current != Page::Energy || energy_tab != 0 || flow_dot_count == 0 || slider_dragging) return;
    for (size_t i = 0; i < flow_dot_count; ++i) {
        FlowDotAnim &d = flow_dots[i];
        if (!d.obj || !d.pts || d.count < 2) continue;
        d.phase += d.speed;
        if (d.phase >= 1.0f) d.phase -= 1.0f;
        const float scaled = d.phase * static_cast<float>(d.count - 1);
        uint32_t seg = static_cast<uint32_t>(scaled);
        if (seg >= d.count - 1) seg = d.count - 2;
        const float frac = scaled - static_cast<float>(seg);
        const float x = static_cast<float>(d.pts[seg].x) +
                        frac * static_cast<float>(d.pts[seg + 1].x - d.pts[seg].x);
        const float y = static_cast<float>(d.pts[seg].y) +
                        frac * static_cast<float>(d.pts[seg + 1].y - d.pts[seg].y);
        lv_obj_set_pos(d.obj, static_cast<int>(std::lround(x)) - d.diam / 2,
                       static_cast<int>(std::lround(y)) - d.diam / 2);
    }
}

/** Render a standard single-ring node on the 5-node Energieverdeling canvas. */
lv_obj_t *draw_dist_node(lv_obj_t *canvas, int cx, int cy, int diam, uint32_t ring_col,
                         const char *title_str, bool title_above) {
    lv_obj_t *node = lv_obj_create(canvas);
    clear_box(node);
    lv_obj_set_size(node, diam, diam);
    lv_obj_set_pos(node, cx - diam / 2, cy - diam / 2);
    lv_obj_set_style_radius(node, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(node, lv_color_hex(0x13161B), 0);
    lv_obj_set_style_bg_opa(node, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(node, 4, 0);
    lv_obj_set_style_border_color(node, lv_color_hex(ring_col), 0);

    lv_obj_t *lbl = text(canvas, title_str, &ui_font_16, col_muted);
    lv_obj_set_width(lbl, 160);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(lbl, cx - 80, title_above ? (cy - diam / 2 - 28) : (cy + diam / 2 + 10));
    return node;
}

/** Render the exact 5-node Home Assistant Energieverdeling diagram in our dark theme. */
void render_ha_distribution(lv_obj_t *parent, const PanelEnergyFlow &fl, bool live_mode) {
    // Colors matching HA's native Energieverdeling while staying harmonious on #101114.
    constexpr uint32_t c_low_carbon = 0x2EA866;
    constexpr uint32_t c_solar = 0xE5A033;
    constexpr uint32_t c_gas = 0xC95656;
    constexpr uint32_t c_grid = 0x5694D0;
    constexpr uint32_t c_export = 0xA07FD4;
    constexpr uint32_t c_dim_line = 0x2A2F3A;

    // Static LVGL point arrays for the 5 exact connecting lines on the 660x390 canvas.
    static const lv_point_precise_t pts_low_to_grid[] = {{92, 169}, {92, 219}};
    static const lv_point_precise_t pts_gas_to_home[] = {{568, 169}, {568, 219}};
    static const lv_point_precise_t pts_grid_to_home[] = {{159, 296}, {501, 296}};
    static const lv_point_precise_t pts_solar_to_grid[] = {
        {318, 169}, {316, 199}, {310, 224}, {299, 244}, {285, 258},
        {268, 267}, {248, 272}, {227, 275}, {205, 276}, {182, 276}, {159, 276},
    };
    static const lv_point_precise_t pts_solar_to_home[] = {
        {342, 169}, {344, 199}, {350, 224}, {361, 244}, {375, 258},
        {392, 267}, {412, 272}, {433, 275}, {455, 276}, {478, 276}, {501, 276},
    };

    lv_obj_t *card = column(parent, LV_PCT(100), LV_SIZE_CONTENT, 8);
    style_card(card);
    lv_obj_set_style_pad_ver(card, 18, 0);
    lv_obj_set_style_pad_hor(card, 12, 0);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *title_row = row(card, LV_PCT(100), LV_SIZE_CONTENT, 8);
    lv_obj_set_style_pad_hor(title_row, 8, 0);
    lv_obj_set_flex_align(title_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    text(title_row, "Energieverdeling", &ui_font_24, col_text);
    const char *per_lbl =
        live_mode ? "Actueel (Nu)"
                  : (std::strcmp(fl.period, "week") == 0 ? "Deze week"
                     : std::strcmp(fl.period, "month") == 0 ? "Deze maand"
                     : std::strcmp(fl.period, "year") == 0 ? "Dit jaar"
                                                           : "Vandaag");
    text(title_row, per_lbl, &ui_font_14, col_accent);

    // Fixed 660x390 canvas centered inside the card (fits cleanly in both 800w Portrait and 1280w Landscape).
    lv_obj_t *canvas = lv_obj_create(card);
    clear_box(canvas);
    lv_obj_set_size(canvas, 660, 390);
    lv_obj_set_scrollable(canvas, false);

    // 1. Draw the 5 flow lines behind the circles.
    const bool has_low = !live_mode && fl.has_low_carbon_kwh && fl.low_carbon_kwh > 0.0f;
    const bool has_gas = fl.has_gas_m3 && fl.gas_m3 > 0.0f;
    const bool has_export = live_mode ? (fl.has_grid_w && fl.grid_w < -0.5f)
                                      : (fl.has_return_kwh && fl.return_kwh > 0.0f);
    const bool has_solar_home = live_mode ? (fl.has_solar_w && fl.solar_w > 0.5f)
                                          : (fl.has_solar_to_home_kwh && fl.solar_to_home_kwh > 0.0f);
    const bool has_grid_in = live_mode ? (fl.has_grid_w && fl.grid_w > 0.5f)
                                       : (fl.has_grid_kwh && fl.grid_kwh > 0.0f);

    draw_flow_line(canvas, pts_low_to_grid, 2, has_low ? c_low_carbon : c_dim_line, 2);
    draw_flow_line(canvas, pts_gas_to_home, 2, has_gas ? c_gas : c_dim_line, 2);
    draw_flow_line(canvas, pts_solar_to_grid, 11, has_export ? c_export : c_export, has_export ? 3 : 2);
    draw_flow_line(canvas, pts_solar_to_home, 11, has_solar_home ? c_solar : c_solar, has_solar_home ? 3 : 2);
    draw_flow_line(canvas, pts_grid_to_home, 2, has_grid_in ? c_grid : c_dim_line, 2);

    if (has_low) add_flow_dot_anim(canvas, pts_low_to_grid, 2, 10, c_low_carbon, 0.028f, 0.0f);
    if (has_gas) add_flow_dot_anim(canvas, pts_gas_to_home, 2, 10, c_gas, 0.025f, 0.35f);
    if (has_grid_in) add_flow_dot_anim(canvas, pts_grid_to_home, 2, 12, c_grid, 0.018f, 0.15f);
    if (has_export) add_flow_dot_anim(canvas, pts_solar_to_grid, 11, 10, c_export, 0.020f, 0.5f);
    if (has_solar_home) add_flow_dot_anim(canvas, pts_solar_to_home, 11, 10, c_solar, 0.020f, 0.7f);

    constexpr int diam = 134;

    // 2. Top-Left: Koolstofarm
    lv_obj_t *n_low = draw_dist_node(canvas, 92, 102, diam, c_low_carbon, "Koolstofarm", true);
    lv_obj_t *low_ico = text(n_low, LV_SYMBOL_OK, &ui_font_20, c_low_carbon);
    lv_obj_align(low_ico, LV_ALIGN_CENTER, 0, -22);
    char low_buf[32];
    format_dutch_metric(fl.has_low_carbon_kwh, fl.low_carbon_kwh, "kWh", false, low_buf, sizeof(low_buf));
    lv_obj_t *low_val = text(n_low, low_buf, &ui_font_16, col_text);
    lv_obj_align(low_val, LV_ALIGN_CENTER, 0, 14);

    // 3. Top-Center: Zonne-energie
    lv_obj_t *n_sol = draw_dist_node(canvas, 330, 102, diam, c_solar, "Zonne-energie", true);
    lv_obj_t *sol_ico = text(n_sol, LV_SYMBOL_CHARGE, &ui_font_20, c_solar);
    lv_obj_align(sol_ico, LV_ALIGN_CENTER, 0, -22);
    char sol_buf[32];
    if (live_mode) format_watts(fl.has_solar_w, fl.solar_w, sol_buf, sizeof(sol_buf));
    else format_dutch_metric(fl.has_solar_kwh, fl.solar_kwh, "kWh", false, sol_buf, sizeof(sol_buf));
    lv_obj_t *sol_val = text(n_sol, sol_buf, &ui_font_16, col_text);
    lv_obj_align(sol_val, LV_ALIGN_CENTER, 0, 14);

    // 4. Top-Right: Gas
    lv_obj_t *n_gas = draw_dist_node(canvas, 568, 102, diam, c_gas, "Gas", true);
    lv_obj_t *gas_ico = text(n_gas, LV_SYMBOL_TINT, &ui_font_20, c_gas);
    lv_obj_align(gas_ico, LV_ALIGN_CENTER, 0, -22);
    char gas_buf[32];
    format_dutch_metric(fl.has_gas_m3, fl.gas_m3, "m³", true, gas_buf, sizeof(gas_buf));
    lv_obj_t *gas_val = text(n_gas, gas_buf, &ui_font_16, col_text);
    lv_obj_align(gas_val, LV_ALIGN_CENTER, 0, 14);

    // 5. Bottom-Left: Net (export ← purple + import → blue)
    lv_obj_t *n_grid = draw_dist_node(canvas, 92, 286, diam, c_grid, "Net", false);
    lv_obj_t *grid_ico = text(n_grid, LV_SYMBOL_SHUFFLE, &ui_font_16, col_text);
    lv_obj_align(grid_ico, LV_ALIGN_CENTER, 0, -34);

    char exp_num[24], imp_num[24], exp_line[32], imp_line[32];
    if (live_mode) {
        const float exp_w = (fl.has_grid_w && fl.grid_w < 0.0f) ? std::fabs(fl.grid_w) : 0.0f;
        const float imp_w = (fl.has_grid_w && fl.grid_w > 0.0f) ? fl.grid_w : 0.0f;
        format_watts(fl.has_grid_w, exp_w, exp_num, sizeof(exp_num));
        format_watts(fl.has_grid_w, imp_w, imp_num, sizeof(imp_num));
    } else {
        format_dutch_metric(fl.has_return_kwh, fl.return_kwh, "kWh", false, exp_num, sizeof(exp_num));
        format_dutch_metric(fl.has_grid_kwh, fl.grid_kwh, "kWh", false, imp_num, sizeof(imp_num));
    }
    std::snprintf(exp_line, sizeof(exp_line), "← %s", exp_num);
    std::snprintf(imp_line, sizeof(imp_line), "→ %s", imp_num);

    lv_obj_t *exp_lbl = text(n_grid, exp_line, &ui_font_14, c_export);
    lv_obj_align(exp_lbl, LV_ALIGN_CENTER, 0, -2);
    lv_obj_t *imp_lbl = text(n_grid, imp_line, &ui_font_14, c_grid);
    lv_obj_align(imp_lbl, LV_ALIGN_CENTER, 0, 22);

    // 6. Bottom-Right: Thuis (multi-color proportional ring: green low-carbon + amber solar + blue fossil grid)
    lv_obj_t *n_home = lv_obj_create(canvas);
    clear_box(n_home);
    lv_obj_set_size(n_home, diam, diam);
    lv_obj_set_pos(n_home, 568 - diam / 2, 286 - diam / 2);
    lv_obj_set_style_radius(n_home, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(n_home, lv_color_hex(0x13161B), 0);
    lv_obj_set_style_bg_opa(n_home, LV_OPA_COVER, 0);

    float home_total = 0.0f;
    bool has_home_total = false;
    if (live_mode) {
        has_home_total = fl.has_home_w;
        home_total = fl.home_w;
    } else if (fl.has_home_kwh) {
        has_home_total = true;
        home_total = fl.home_kwh;
    } else if (fl.has_grid_kwh || fl.has_solar_kwh) {
        has_home_total = true;
        home_total = (fl.has_grid_kwh ? fl.grid_kwh : 0.0f) +
                     (fl.has_solar_kwh ? fl.solar_kwh : 0.0f) -
                     (fl.has_return_kwh ? fl.return_kwh : 0.0f);
        if (home_total < 0.0f) home_total = 0.0f;
    }

    int green_deg = 0;
    int amber_deg = 0;
    if (!live_mode && has_home_total && home_total > 0.001f) {
        if (fl.has_low_carbon_kwh && fl.low_carbon_kwh > 0.0f) {
            green_deg = static_cast<int>(std::lround(360.0 * static_cast<double>(fl.low_carbon_kwh) /
                                                     static_cast<double>(home_total)));
            if (green_deg > 360) green_deg = 360;
        }
        if (fl.has_solar_to_home_kwh && fl.solar_to_home_kwh > 0.0f) {
            amber_deg = static_cast<int>(std::lround(360.0 * static_cast<double>(fl.solar_to_home_kwh) /
                                                     static_cast<double>(home_total)));
            if (green_deg + amber_deg > 360) amber_deg = 360 - green_deg;
        }
    } else if (live_mode && has_home_total && home_total > 0.5f && fl.has_solar_w && fl.solar_w > 0.5f) {
        amber_deg = static_cast<int>(std::lround(360.0 * static_cast<double>(fl.solar_w) /
                                                 static_cast<double>(home_total)));
        if (amber_deg > 360) amber_deg = 360;
    }

    auto make_ring_arc = [&](uint32_t bg_col, lv_opa_t bg_opa, uint32_t ind_col, int start_deg, int end_deg) {
        lv_obj_t *arc = lv_arc_create(n_home);
        lv_obj_set_size(arc, diam, diam);
        lv_obj_center(arc);
        lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
        lv_obj_set_clickable(arc, false);
        lv_arc_set_rotation(arc, 140); // Matches HA screenshot: green across top-left/top, blue bottom-right
        lv_arc_set_bg_angles(arc, 0, 360);
        lv_arc_set_angles(arc, start_deg, end_deg);
        lv_obj_set_style_arc_width(arc, 4, LV_PART_MAIN);
        lv_obj_set_style_arc_color(arc, lv_color_hex(bg_col), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(arc, bg_opa, LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc, 4, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(arc, lv_color_hex(ind_col), LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(arc, end_deg > start_deg ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
    };

    make_ring_arc(has_home_total ? c_grid : c_dim_line, LV_OPA_COVER, c_low_carbon, 0, green_deg);
    if (amber_deg > 0) {
        make_ring_arc(c_dim_line, LV_OPA_TRANSP, c_solar, green_deg, green_deg + amber_deg);
    }

    lv_obj_t *home_ico = text(n_home, LV_SYMBOL_HOME, &ui_font_20, col_text);
    lv_obj_align(home_ico, LV_ALIGN_CENTER, 0, -22);
    char home_buf[32];
    if (live_mode) format_watts(has_home_total, home_total, home_buf, sizeof(home_buf));
    else format_dutch_metric(has_home_total, home_total, "kWh", false, home_buf, sizeof(home_buf));
    lv_obj_t *home_val = text(n_home, home_buf, &ui_font_16, col_text);
    lv_obj_align(home_val, LV_ALIGN_CENTER, 0, 14);

    lv_obj_t *home_lbl = text(canvas, "thuis", &ui_font_16, col_muted);
    lv_obj_set_width(home_lbl, 160);
    lv_obj_set_style_text_align(home_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(home_lbl, 568 - 80, 286 + diam / 2 + 10);
}

/** Render the Energy page with HA's exact Energieverdeling (Nu/Vandaag/Week/Maand/Jaar) + Apparaten tab. */
void energy_page(lv_obj_t *body, bool portrait) {
    (void)portrait;
    lv_obj_t *content = column(body, LV_PCT(100), LV_PCT(100), 14);
    lv_obj_set_style_pad_all(content, 24, 0);
    lv_obj_set_scrollable(content, true);

    // Header: moon button (top-left) + Energie title + Verdeling / Apparaten tabs
    lv_obj_t *header = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *hleft = row(header, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(hleft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    moon_button(hleft);
    text(hleft, "Energie.", &ui_font_28, col_text);
    lv_obj_t *tabs = row(header, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 10);
    lv_obj_t *t_flow = button(tabs, "Verdeling", select_energy_tab, reinterpret_cast<void *>(0), energy_tab == 0);
    lv_obj_t *t_devs = button(tabs, "Apparaten", select_energy_tab, reinterpret_cast<void *>(1), energy_tab == 1);
    lv_obj_set_width(t_flow, 136);
    lv_obj_set_width(t_devs, 136);

    const PanelEnergy &en = snapshot.energy;
    const PanelEnergyFlow &fl = en.flow;

    // Period selector: Nu | Vandaag | Week | Maand | Jaar
    lv_obj_t *prow = lv_obj_create(content);
    clear_box(prow);
    lv_obj_set_width(prow, LV_PCT(100));
    lv_obj_set_height(prow, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(prow, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(prow, 8, 0);
    lv_obj_set_style_pad_column(prow, 8, 0);

    constexpr const char *period_labels[5] = {"Nu", "Vandaag", "Week", "Maand", "Jaar"};
    for (int p = 0; p < 5; ++p) {
        lv_obj_t *pb = button(prow, period_labels[p], select_energy_period,
                              reinterpret_cast<void *>(static_cast<uintptr_t>(p)),
                              energy_period_idx == p);
        lv_obj_set_width(pb, LV_SIZE_CONTENT);
        lv_obj_set_height(pb, 40);
        lv_obj_set_style_pad_hor(pb, 18, 0);
    }

    if (energy_tab == 0) {
        const bool live_mode = (energy_period_idx == 0);
        render_ha_distribution(content, fl, live_mode);

        // Summary totals card for the active HA Energy period
        lv_obj_t *summary = column(content, LV_PCT(100), LV_SIZE_CONTENT, 10);
        style_card(summary);
        auto add_line = [&](const char *lbl, const char *val) {
            lv_obj_t *r = row(summary, LV_PCT(100), LV_SIZE_CONTENT, 8);
            lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            text(r, lbl, &ui_font_16, col_muted);
            text(r, val, &ui_font_16, col_text);
        };
        char buf[32];
        format_dutch_metric(fl.has_grid_kwh, fl.grid_kwh, "kWh", false, buf, sizeof(buf));
        add_line("Netafname", buf);
        format_dutch_metric(fl.has_return_kwh, fl.return_kwh, "kWh", false, buf, sizeof(buf));
        add_line("Teruglevering", buf);
        format_dutch_metric(fl.has_solar_kwh, fl.solar_kwh, "kWh", false, buf, sizeof(buf));
        add_line("Zonne-energie", buf);
        if (fl.has_low_carbon_kwh) {
            format_dutch_metric(true, fl.low_carbon_kwh, "kWh", false, buf, sizeof(buf));
            add_line("Koolstofarm", buf);
        }
        format_dutch_metric(fl.has_gas_m3, fl.gas_m3, "m³", true, buf, sizeof(buf));
        add_line("Gasverbruik", buf);
        if (fl.has_water_m3) {
            format_dutch_metric(true, fl.water_m3, "m³", true, buf, sizeof(buf));
            add_line("Waterverbruik", buf);
        }
        if (fl.has_cost_eur) {
            std::snprintf(buf, sizeof(buf), "€ %.2f", static_cast<double>(fl.cost_eur));
            to_dutch_decimal(buf);
        } else {
            std::snprintf(buf, sizeof(buf), "--");
        }
        add_line("Totale kosten", buf);
    } else {
        // Apparaten tab: up to 8 individual energy meters with live star toggle for 2 ambient favorites.
        text(content, "Kies maximaal 2 favorieten (★) die op het rustscherm getoond worden.",
             &ui_font_14, col_muted);
        if (en.device_count == 0) {
            lv_obj_t *empty = column(content, LV_PCT(100), LV_SIZE_CONTENT, 6);
            style_card(empty);
            text(empty, "Nog geen energiemeters ingesteld", &ui_font_20, col_text);
            text(empty,
                 "Voeg individuele apparaten toe in het HA Energie-dashboard of kies ze in Home Control Center → Energie-instellingen.",
                 &ui_font_14, col_muted);
            return;
        }
        for (size_t i = 0; i < en.device_count && i < 20; ++i) {
            const PanelEntity &dev = en.devices[i];
            const bool fav = en.device_favorite[i];
            lv_obj_t *card = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
            style_card(card, fav);
            lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

            lv_obj_t *left = column(card, 0, LV_SIZE_CONTENT, 2);
            lv_obj_set_flex_grow(left, 1);
            lv_obj_t *name_lbl = text(left, dev.name, &ui_font_16, col_text);
            lv_obj_set_width(name_lbl, LV_PCT(100));
            lv_label_set_long_mode(name_lbl, LV_LABEL_LONG_DOT);
            const char *sub_lbl = fav ? "Favoriet op rustscherm"
                                      : (std::strcmp(dev.scope, "live") == 0 ? "Actueel (Nu)" : "Energie-apparaat");
            text(left, sub_lbl, &ui_font_14, fav ? col_accent : col_muted);

            char vbuf[64];
            format_state(dev, vbuf, sizeof(vbuf));
            to_dutch_decimal(vbuf);
            text(card, vbuf, &ui_font_20, col_text);

            lv_obj_t *star = button(card, fav ? "★" : "☆", toggle_energy_fav_cb,
                                    reinterpret_cast<void *>(i), fav);
            lv_obj_set_size(star, 52, 44);
        }
    }
}

/** Render paginated Radio Browser (tiles for favorites, logo-free searchable list for country) or Spotify. */
void render_media_catalog_list(lv_obj_t *parent, bool in_dialog, bool portrait) {
    const bool is_spotify = (media_tab == 1);
    const bool is_radio_favs = (!is_spotify && radio_filter == 0);

    if (!is_spotify) {
        lv_obj_t *frow = lv_obj_create(parent);
        clear_box(frow);
        lv_obj_set_width(frow, LV_PCT(100));
        lv_obj_set_height(frow, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(frow, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_flex_align(frow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(frow, 8, 0);
        lv_obj_set_style_pad_column(frow, 8, 0);

        lv_obj_t *chips = row(frow, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 8);
        lv_obj_t *b_fav = button(chips, "Favorieten", select_radio_filter_cb, reinterpret_cast<void *>(0), radio_filter == 0);
        lv_obj_t *b_all = button(chips, "Zenders", select_radio_filter_cb, reinterpret_cast<void *>(1), radio_filter == 1);
        lv_obj_set_width(b_fav, 122);
        lv_obj_set_height(b_fav, 38);
        lv_obj_set_width(b_all, 108);
        lv_obj_set_height(b_all, 38);

        lv_obj_t *right_c = row(frow, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 8);
        lv_obj_t *dd = lv_dropdown_create(right_c);
        lv_dropdown_set_options(dd, radio_country_options);
        lv_dropdown_set_selected(dd, static_cast<uint32_t>(radio_country_idx));
        lv_obj_set_size(dd, 176, 38);
        lv_obj_set_style_bg_color(dd, lv_color_hex(0x1D2128), 0);
        lv_obj_set_style_border_color(dd, lv_color_hex(col_card_border), 0);
        lv_obj_set_style_text_color(dd, lv_color_hex(col_text), 0);
        lv_obj_set_style_text_font(dd, &ui_font_14, 0);
        lv_obj_set_style_radius(dd, 10, 0);
        lv_obj_add_event_cb(dd, select_radio_country_cb, LV_EVENT_VALUE_CHANGED, nullptr);

        lv_obj_t *ref = button(right_c, LV_SYMBOL_REFRESH, refresh_media_catalog_cb, nullptr, false);
        lv_obj_set_size(ref, 42, 38);
    }

    // Search bar for full Radio Browser station list & Spotify playlists.
    if (!is_radio_favs && !in_dialog) {
        lv_obj_t *srow = row(parent, LV_PCT(100), LV_SIZE_CONTENT, 8);
        lv_obj_set_flex_align(srow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        media_search_field = input_field(
            srow,
            is_spotify ? "Zoek Spotify-afspeellijst..." : "Zoek zender (bijv. Qmusic, NPO, 538)...",
            media_search_buf, false, focus_media_search_cb);
        lv_obj_set_flex_grow(media_search_field, 1);
        lv_obj_add_event_cb(media_search_field, media_search_changed_cb, LV_EVENT_VALUE_CHANGED, nullptr);

        lv_obj_t *go = button(srow, "Zoek", submit_media_search_cb, nullptr, true);
        lv_obj_set_size(go, 88, 46);
        if (media_search_buf[0]) {
            lv_obj_t *clr = button(srow, LV_SYMBOL_CLOSE, clear_media_search_cb, nullptr, false);
            lv_obj_set_size(clr, 46, 46);
        }
    }

    if (snapshot.media_toast[0]) {
        lv_obj_t *toast = lv_obj_create(parent);
        lv_obj_set_width(toast, LV_PCT(100));
        lv_obj_set_height(toast, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(toast, lv_color_hex(col_warn_bg), 0);
        lv_obj_set_style_border_width(toast, 0, 0);
        lv_obj_set_style_radius(toast, 10, 0);
        lv_obj_set_style_pad_all(toast, 10, 0);
        lv_obj_t *tl = text(toast, snapshot.media_toast, &ui_font_14, col_warn_text);
        lv_obj_set_width(tl, LV_PCT(100));
        lv_label_set_long_mode(tl, LV_LABEL_LONG_WRAP);
    }

    if (snapshot.media_catalog_loading) {
        text(parent, is_spotify ? "Spotify-bibliotheek laden..." : "Radio Browser zenders laden...",
             &ui_font_16, col_accent);
        return;
    }

    if (snapshot.media_catalog_message[0]) {
        lv_obj_t *mlbl = text(parent, snapshot.media_catalog_message, &ui_font_14,
                              snapshot.media_catalog_ready ? col_muted : col_warn_text);
        lv_obj_set_width(mlbl, LV_PCT(100));
        lv_label_set_long_mode(mlbl, LV_LABEL_LONG_WRAP);
    }

    const size_t count = snapshot.media_catalog_count < 24 ? snapshot.media_catalog_count : 24;

    if (is_radio_favs) {
        // Radio Favorites: sleek tile grid WITH station logos!
        lv_obj_t *grid = lv_obj_create(parent);
        clear_box(grid);
        lv_obj_set_width(grid, LV_PCT(100));
        lv_obj_set_height(grid, in_dialog ? 300 : LV_SIZE_CONTENT);
        if (in_dialog) lv_obj_set_scrollable(grid, true);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(grid, 10, 0);
        lv_obj_set_style_pad_column(grid, 10, 0);

        const int tile_pct = (in_dialog || portrait) ? 48 : 31;
        for (size_t i = 0; i < count; ++i) {
            const PanelMediaItem &it = snapshot.media_catalog[i];
            lv_obj_t *tile = lv_button_create(grid);
            lv_obj_set_size(tile, LV_PCT(tile_pct), 148);
            style_card(tile, false);
            lv_obj_set_style_pad_all(tile, 12, 0);
            lv_obj_set_style_shadow_width(tile, 0, 0);
            lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(tile, 8, 0);
            lv_obj_add_event_cb(tile, play_catalog_item_cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));

            render_art_thumb(tile, it.art, 68, false);
            lv_obj_t *nlbl = text(tile, it.name, &ui_font_16, col_text);
            lv_obj_set_width(nlbl, LV_PCT(100));
            lv_obj_set_style_text_align(nlbl, LV_TEXT_ALIGN_CENTER, 0);
            lv_label_set_long_mode(nlbl, LV_LABEL_LONG_DOT);

            lv_obj_t *star = button(tile, "★", toggle_radio_fav_cb, reinterpret_cast<void *>(i), true);
            lv_obj_set_floating(star, true);
            lv_obj_set_size(star, 36, 34);
            lv_obj_align(star, LV_ALIGN_TOP_RIGHT, 0, 0);
        }
    } else {
        // Full Radio Browser country list (logo-free) OR Spotify playlists (with cover art).
        lv_obj_t *list = column(parent, LV_PCT(100), in_dialog ? 300 : LV_SIZE_CONTENT, 8);
        if (in_dialog) lv_obj_set_scrollable(list, true);

        for (size_t i = 0; i < count; ++i) {
            const PanelMediaItem &it = snapshot.media_catalog[i];
            lv_obj_t *item_row = row(list, LV_PCT(100), LV_SIZE_CONTENT, 10);
            style_card(item_row, false);
            lv_obj_set_style_pad_ver(item_row, is_spotify ? 8 : 6, 0);
            lv_obj_set_style_pad_hor(item_row, 12, 0);
            lv_obj_set_flex_align(item_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

            lv_obj_t *play_btn = lv_button_create(item_row);
            clear_box(play_btn);
            lv_obj_set_flex_grow(play_btn, 1);
            lv_obj_set_height(play_btn, is_spotify ? 48 : 42);
            lv_obj_set_flex_flow(play_btn, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(play_btn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(play_btn, 10, 0);
            lv_obj_set_style_shadow_width(play_btn, 0, 0);
            lv_obj_add_event_cb(play_btn, play_catalog_item_cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));

            if (is_spotify) {
                render_art_thumb(play_btn, it.art, 44, true);
            } else {
                text(play_btn, LV_SYMBOL_PLAY, &ui_font_16, col_accent);
            }
            lv_obj_t *nlbl = text(play_btn, it.name, &ui_font_16, col_text);
            lv_obj_set_flex_grow(nlbl, 1);
            lv_label_set_long_mode(nlbl, LV_LABEL_LONG_DOT);
            if (is_spotify) {
                text(play_btn, LV_SYMBOL_PLAY, &ui_font_16, 0x1DB954);
            }

            if (!is_spotify) {
                lv_obj_t *star = button(item_row, it.favorite ? "★" : "☆", toggle_radio_fav_cb,
                                        reinterpret_cast<void *>(i), it.favorite);
                lv_obj_set_size(star, 46, 38);
            }
        }
    }

    // Server-side pagination footer
    const int cur_p = snapshot.media_catalog_page >= 1 ? static_cast<int>(snapshot.media_catalog_page) : 1;
    const int tot_p = snapshot.media_catalog_total_pages >= 1 ? static_cast<int>(snapshot.media_catalog_total_pages) : 1;
    if (tot_p > 1) {
        lv_obj_t *pager = row(parent, LV_PCT(100), LV_SIZE_CONTENT, 12);
        lv_obj_set_flex_align(pager, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *prev = button(pager, LV_SYMBOL_LEFT " Vorige", step_media_page_cb,
                                reinterpret_cast<void *>(static_cast<intptr_t>(-1)), cur_p > 1);
        lv_obj_set_size(prev, 136, 42);
        char pbuf[40];
        std::snprintf(pbuf, sizeof(pbuf), "Pagina %d / %d", cur_p, tot_p);
        text(pager, pbuf, &ui_font_16, col_muted);
        lv_obj_t *next = button(pager, "Volgende " LV_SYMBOL_RIGHT, step_media_page_cb,
                                reinterpret_cast<void *>(static_cast<intptr_t>(1)), cur_p < tot_p);
        lv_obj_set_size(next, 146, 42);
    }
}

/** Render modal tik-popups for Volume, Afspelen op (Cast), and Audiobron (Radio/Spotify). */
void render_media_dialog() {
    if (active_media_dialog == MediaDialog::None) return;

    lv_obj_t *overlay = lv_obj_create(root);
    lv_obj_set_floating(overlay, true);
    lv_obj_set_size(overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(overlay, 0, 0);
    lv_obj_set_style_bg_color(overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_70, 0);
    lv_obj_set_style_border_width(overlay, 0, 0);
    lv_obj_set_style_radius(overlay, 0, 0);
    lv_obj_set_flex_flow(overlay, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(overlay, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *dlg = column(overlay, 520, LV_SIZE_CONTENT, 14);
    lv_obj_set_style_max_width(dlg, LV_PCT(92), 0);
    lv_obj_set_style_max_height(dlg, LV_PCT(86), 0);
    lv_obj_set_style_bg_color(dlg, lv_color_hex(0x202226), 0);
    lv_obj_set_style_bg_opa(dlg, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(dlg, 1, 0);
    lv_obj_set_style_border_color(dlg, lv_color_hex(0x343842), 0);
    lv_obj_set_style_radius(dlg, 18, 0);
    lv_obj_set_style_pad_all(dlg, 20, 0);

    const char *dlg_title = active_media_dialog == MediaDialog::Volume
                                ? "Volume"
                                : (active_media_dialog == MediaDialog::Cast ? "Afspelen op" : "Audiobron");
    lv_obj_t *top = row(dlg, LV_PCT(100), LV_SIZE_CONTENT, 10);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    text(top, dlg_title, &ui_font_24, col_text);
    lv_obj_t *close_btn = button(top, LV_SYMBOL_CLOSE, close_media_dialog_cb, nullptr, false);
    lv_obj_set_size(close_btn, 44, 42);

    const PanelMediaPlayer *mp = find_media_player(media_dialog_player_id);

    if (active_media_dialog == MediaDialog::Volume) {
        const int vol = (mp && mp->volume >= 0) ? static_cast<int>(mp->volume) : 0;
        text(dlg, mp ? mp->base.name : "Mediaspeler", &ui_font_16, col_muted);
        char vbig[24];
        std::snprintf(vbig, sizeof(vbig), mp && mp->muted ? "Gedempt" : "%d%%", vol);
        lv_obj_t *big = text(dlg, vbig, &ui_font_28, col_accent);
        lv_obj_set_width(big, LV_PCT(100));
        lv_obj_set_style_text_align(big, LV_TEXT_ALIGN_CENTER, 0);

        lv_obj_t *vrow = row(dlg, LV_PCT(100), LV_SIZE_CONTENT, 12);
        lv_obj_set_flex_align(vrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        text(vrow, LV_SYMBOL_VOLUME_MAX, &ui_font_16, col_muted);
        lv_obj_t *sl = accent_slider(vrow, 0, 100, vol);
        lv_obj_set_flex_grow(sl, 1);
        lv_obj_add_event_cb(sl, media_volume_cb, LV_EVENT_PRESSED, media_dialog_player_id);
        lv_obj_add_event_cb(sl, media_volume_cb, LV_EVENT_VALUE_CHANGED, media_dialog_player_id);
        lv_obj_add_event_cb(sl, media_volume_cb, LV_EVENT_RELEASED, media_dialog_player_id);
        char vp[16];
        std::snprintf(vp, sizeof(vp), "%d%%", vol);
        text(vrow, vp, &ui_font_16, col_text);

        lv_obj_t *steps = row(dlg, LV_PCT(100), LV_SIZE_CONTENT, 10);
        lv_obj_t *bm = button(steps, "− 5%", dialog_volume_step_cb, reinterpret_cast<void *>(static_cast<intptr_t>(-5)), false);
        lv_obj_t *bmu = button(steps, (mp && mp->muted) ? "Geluid aan" : "Dempen", dialog_volume_step_cb,
                               reinterpret_cast<void *>(static_cast<intptr_t>(0)), mp && mp->muted);
        lv_obj_t *bp = button(steps, "+ 5%", dialog_volume_step_cb, reinterpret_cast<void *>(static_cast<intptr_t>(5)), false);
        lv_obj_set_flex_grow(bm, 1);
        lv_obj_set_flex_grow(bmu, 1);
        lv_obj_set_flex_grow(bp, 1);
    } else if (active_media_dialog == MediaDialog::Cast) {
        const char *cur_sel = resolved_media_player_id();
        lv_obj_t *list = column(dlg, LV_PCT(100), 340, 8);
        lv_obj_set_scrollable(list, true);
        if (snapshot.media_player_count == 0) {
            text(list, "Geen beschikbare mediaspelers gevonden in Home Assistant.", &ui_font_14, col_muted);
        }
        for (size_t i = 0; i < snapshot.media_player_count && i < 16; ++i) {
            const PanelMediaPlayer &p = snapshot.media_players[i];
            const bool is_sel = std::strcmp(p.base.id, cur_sel) == 0;
            lv_obj_t *card = lv_button_create(list);
            lv_obj_set_width(card, LV_PCT(100));
            lv_obj_set_height(card, LV_SIZE_CONTENT);
            style_card(card, is_sel);
            lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_shadow_width(card, 0, 0);
            lv_obj_add_event_cb(card, select_cast_player_cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));

            lv_obj_t *meta = column(card, 0, LV_SIZE_CONTENT, 2);
            lv_obj_set_flex_grow(meta, 1);
            char nm[128];
            std::snprintf(nm, sizeof(nm), "%s%s", p.base.name, p.is_default ? " (standaard)" : "");
            text(meta, nm, &ui_font_16, col_text);
            char sb[128], st_buf[48];
            format_state(p.base, st_buf, sizeof(st_buf));
            if (p.spotify_capable) {
                std::snprintf(sb, sizeof(sb), "%s · Spotify Connect", p.title[0] ? p.title : st_buf);
            } else {
                std::snprintf(sb, sizeof(sb), "%s", p.title[0] ? p.title : st_buf);
            }
            text(meta, sb, &ui_font_14, p.spotify_capable ? 0x1DB954 : (is_sel ? col_accent : col_muted));
            text(card, is_sel ? LV_SYMBOL_OK : LV_SYMBOL_RIGHT, &ui_font_16, is_sel ? col_accent : col_muted);
        }
    } else if (active_media_dialog == MediaDialog::Source) {
        char sub[140];
        std::snprintf(sub, sizeof(sub), "Afspelen op %s", mp ? mp->base.name : "geselecteerde speler");
        text(dlg, sub, &ui_font_14, col_accent);

        lv_obj_t *stabs = row(dlg, LV_PCT(100), LV_SIZE_CONTENT, 10);
        lv_obj_t *tr = button(stabs, "Radio", select_media_tab_cb, reinterpret_cast<void *>(0), media_tab != 1);
        lv_obj_t *ts = button(stabs, "Spotify", select_media_tab_cb, reinterpret_cast<void *>(1), media_tab == 1);
        lv_obj_set_flex_grow(tr, 1);
        lv_obj_set_flex_grow(ts, 1);
        render_media_catalog_list(dlg, true, true);
    }

    lv_obj_t *done = button(dlg, "Gereed", close_media_dialog_cb, nullptr, true);
    lv_obj_set_width(done, LV_PCT(100));
}

/** Render the Media page (speaker selector, Radio Browser Favorieten tiles / Zenders + search, Spotify, Nu spelend). */
void media_page(lv_obj_t *body, bool portrait) {
    lv_obj_t *outer = column(body, LV_PCT(100), LV_PCT(100), 0);
    lv_obj_t *content = column(outer, LV_PCT(100), 0, 14);
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_style_pad_all(content, 24, 0);
    lv_obj_set_scrollable(content, true);

    // Header: moon button + Media title + "Afspelen op" speaker selector
    lv_obj_t *header = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *hleft = row(header, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(hleft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    moon_button(hleft);
    text(hleft, "Media.", &ui_font_28, col_text);

    const char *sel_id = resolved_media_player_id();
    const PanelMediaPlayer *sel_mp = find_media_player(sel_id);
    char speaker_lbl[120];
    std::snprintf(speaker_lbl, sizeof(speaker_lbl), LV_SYMBOL_WIFI " %s",
                  sel_mp ? sel_mp->base.name : "Kies speler");
    lv_obj_t *cast_btn = button(header, speaker_lbl, open_media_dialog_cb,
                                reinterpret_cast<void *>(static_cast<uintptr_t>((0xFDu << 2) | static_cast<unsigned>(MediaDialog::Cast))),
                                false);
    lv_obj_set_width(cast_btn, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(cast_btn, 16, 0);

    // Source tabs: Radio | Spotify | Nu spelend
    lv_obj_t *tabs = row(content, LV_PCT(100), LV_SIZE_CONTENT, 10);
    lv_obj_t *t_rad = button(tabs, "Radio", select_media_tab_cb, reinterpret_cast<void *>(0), media_tab == 0);
    lv_obj_t *t_spo = button(tabs, "Spotify", select_media_tab_cb, reinterpret_cast<void *>(1), media_tab == 1);
    lv_obj_t *t_now = button(tabs, "Nu spelend", select_media_tab_cb, reinterpret_cast<void *>(2), media_tab == 2);
    lv_obj_set_flex_grow(t_rad, 1);
    lv_obj_set_flex_grow(t_spo, 1);
    lv_obj_set_flex_grow(t_now, 1);

    if (media_tab == 0 || media_tab == 1) {
        render_media_catalog_list(content, false, portrait);
        if (media_search_kb_open && media_search_field) {
            keyboard = lv_keyboard_create(outer);
            lv_obj_set_size(keyboard, LV_PCT(100), portrait ? 300 : 230);
            lv_obj_set_style_bg_color(keyboard, lv_color_hex(0x16181D), 0);
            lv_obj_set_style_text_font(keyboard, &ui_font_20, LV_PART_ITEMS);
            lv_keyboard_set_textarea(keyboard, media_search_field);
            lv_obj_add_event_cb(keyboard, submit_media_search_cb, LV_EVENT_READY, nullptr);
            lv_obj_add_event_cb(keyboard, close_media_kb_cb, LV_EVENT_CANCEL, nullptr);
        }
    } else {
        size_t active_cnt = 0;
        for (size_t i = 0; i < snapshot.media_player_count && i < 16; ++i) {
            const PanelMediaPlayer &p = snapshot.media_players[i];
            const bool is_playing = std::strcmp(p.base.state, "playing") == 0;
            const bool is_paused = std::strcmp(p.base.state, "paused") == 0;
            if (!is_playing && !is_paused) continue;
            ++active_cnt;

            lv_obj_t *card = column(content, LV_PCT(100), LV_SIZE_CONTENT, 10);
            style_card(card, is_playing);

            lv_obj_t *top = row(card, LV_PCT(100), LV_SIZE_CONTENT, 10);
            lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            render_art_thumb(top, p.art, 60, p.spotify_capable);
            lv_obj_t *meta = column(top, 0, LV_SIZE_CONTENT, 2);
            lv_obj_set_flex_grow(meta, 1);
            text(meta, p.base.name, &ui_font_14, col_accent);
            lv_obj_t *tl = text(meta, p.title[0] ? p.title : (is_playing ? "Speelt af" : "Gepauzeerd"),
                                &ui_font_20, col_text);
            lv_obj_set_width(tl, LV_PCT(100));
            lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);
            if (p.artist[0]) text(meta, p.artist, &ui_font_14, col_muted);

            lv_obj_t *ctrls = row(top, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 6);
            auto mk = [&](const char *sym, unsigned op, bool pri) {
                lv_obj_t *b = button(ctrls, sym, indexed_player_action,
                                     reinterpret_cast<void *>(static_cast<uintptr_t>((i << 4) | op)), pri);
                lv_obj_set_size(b, 44, 42);
            };
            mk(LV_SYMBOL_PREV, 0, false);
            mk(is_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY, 1, true);
            mk(LV_SYMBOL_NEXT, 2, false);
            mk(LV_SYMBOL_STOP, 3, false);

            if (p.volume >= 0) {
                lv_obj_t *vrow = row(card, LV_PCT(100), LV_SIZE_CONTENT, 10);
                lv_obj_set_flex_align(vrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
                text(vrow, LV_SYMBOL_VOLUME_MAX, &ui_font_16, col_muted);
                lv_obj_t *sl = accent_slider(vrow, 0, 100, p.volume);
                lv_obj_set_flex_grow(sl, 1);
                lv_obj_add_event_cb(sl, media_volume_cb, LV_EVENT_PRESSED, const_cast<char *>(p.base.id));
                lv_obj_add_event_cb(sl, media_volume_cb, LV_EVENT_VALUE_CHANGED, const_cast<char *>(p.base.id));
                lv_obj_add_event_cb(sl, media_volume_cb, LV_EVENT_RELEASED, const_cast<char *>(p.base.id));
                char vb[16];
                std::snprintf(vb, sizeof(vb), "%d%%", static_cast<int>(p.volume));
                text(vrow, vb, &ui_font_14, col_muted);
            }
        }
        if (active_cnt == 0) {
            lv_obj_t *empty = column(content, LV_PCT(100), LV_SIZE_CONTENT, 6);
            style_card(empty);
            text(empty, "Geen actieve media", &ui_font_20, col_text);
            text(empty, "Kies een zender bij Radio of een afspeellijst bij Spotify om muziek te starten.",
                 &ui_font_14, col_muted);
        }
    }
}

/** Render the HomeWizard-inspired Ambient screen with hero Energy ring, optional solar mini-ring, 0-5 rings, bars, favorites, and lockscreen media. */
void ambient(lv_obj_t *body, bool portrait) {
    lv_obj_set_clickable(body, true);
    lv_obj_add_event_cb(body, select_page, LV_EVENT_CLICKED,
                        reinterpret_cast<void *>(static_cast<uintptr_t>(Page::Home)));
    lv_obj_t *content = column(body, LV_PCT(100), LV_PCT(100), 10);
    lv_obj_set_style_pad_all(content, 18, 0);
    lv_obj_set_event_bubble(content, true);

    // Compact top ambient bar: Live clock & Dutch date, Weather, Agenda & climate widgets.
    lv_obj_t *header = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_event_bubble(header, true);

    lv_obj_t *clk_col = column(header, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 2);
    lv_obj_set_event_bubble(clk_col, true);
    text(clk_col, snapshot.ambient.time[0] ? snapshot.ambient.time : "--:--", &ui_font_28, col_text);
    text(clk_col, snapshot.ambient.date[0] ? snapshot.ambient.date : (snapshot.display_name[0] ? snapshot.display_name : "Home Control"),
         &ui_font_14, col_muted);

    if (snapshot.ambient.agenda_count > 0) {
        lv_obj_t *ag_col = column(header, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 2);
        lv_obj_set_event_bubble(ag_col, true);
        for (size_t a = 0; a < snapshot.ambient.agenda_count && a < 2; ++a) {
            const PanelAgendaItem &it = snapshot.ambient.agenda[a];
            char line[88];
            if (!it.all_day && it.start[0]) std::snprintf(line, sizeof(line), "• %s %s", it.start, it.summary);
            else std::snprintf(line, sizeof(line), "• %s", it.summary);
            lv_obj_t *al = text(ag_col, line, &ui_font_14, col_text);
            lv_label_set_long_mode(al, LV_LABEL_LONG_DOT);
        }
    }

    lv_obj_t *right_col = column(header, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 2);
    lv_obj_set_flex_align(right_col, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_event_bubble(right_col, true);
    if (snapshot.ambient.has_weather && snapshot.ambient.weather_temp[0]) {
        char wb[48];
        std::snprintf(wb, sizeof(wb), "%s", snapshot.ambient.weather_temp);
        to_dutch_decimal(wb);
        text(right_col, wb, &ui_font_24, col_accent);
        char ws[64];
        if (snapshot.ambient.weather_range[0]) {
            std::snprintf(ws, sizeof(ws), "%s · %s", snapshot.ambient.weather_cond, snapshot.ambient.weather_range);
        } else {
            std::snprintf(ws, sizeof(ws), "%s", snapshot.ambient.weather_cond);
        }
        text(right_col, ws, &ui_font_14, col_muted);
    } else {
        char climate_line[220] = "";
        size_t w_shown = 0;
        char w_parts[2][100]{};
        for (size_t i = 0; i < snapshot.entity_count && i < 72 && w_shown < 2; ++i) {
            if (snapshot.groups[i] != PanelGroup::Widget) continue;
            char vb[40];
            format_state(snapshot.entities[i], vb, sizeof(vb));
            std::snprintf(w_parts[w_shown], sizeof(w_parts[w_shown]), "%.56s %s", snapshot.entities[i].name, vb);
            ++w_shown;
        }
        if (w_shown == 1) std::snprintf(climate_line, sizeof(climate_line), "%s", w_parts[0]);
        else if (w_shown == 2) std::snprintf(climate_line, sizeof(climate_line), "%s  ·  %s", w_parts[0], w_parts[1]);
        if (climate_line[0]) text(right_col, climate_line, &ui_font_16, col_accent);
    }

    // Prepare HomeWizard Hero, Solar mini-ring, Secondary rings (0..5), and Bars (0..3).
    // Keep gauge scratch structs static so ambient() never overflows the 4 KiB main/LVGL task stack.
    const PanelEnergy &en = snapshot.energy;
    static PanelEnergyGauge hero;
    hero = {};
    if (en.has_hero) {
        hero = en.hero;
    } else {
        // Backwards-compatible fallback if HA is still on v0.0.9.
        hero.goal = 5000.0f;
        hero.import_color = 0xA855F7;
        hero.export_color = 0x22C55E;
        std::strcpy(hero.name, "Energie");
        std::strcpy(hero.unit, "W");
        if (en.flow.has_grid_w) {
            hero.has_numeric = true;
            hero.numeric = en.flow.grid_w;
            hero.exporting = en.flow.grid_w < 0.0f;
            const float abs_w = std::fabs(en.flow.grid_w);
            std::snprintf(hero.state, sizeof(hero.state), "%.0f", static_cast<double>(abs_w));
            hero.progress = static_cast<uint8_t>(std::fmin(100.0f, (abs_w / hero.goal) * 100.0f));
        } else if (en.flow.has_home_w) {
            hero.has_numeric = true;
            hero.numeric = en.flow.home_w;
            std::snprintf(hero.state, sizeof(hero.state), "%.0f", static_cast<double>(en.flow.home_w));
            hero.progress = static_cast<uint8_t>(std::fmin(100.0f, (en.flow.home_w / hero.goal) * 100.0f));
        }
        hero.color = hero.exporting ? hero.export_color : hero.import_color;
        hero.has_today_import = en.flow.has_grid_kwh;
        hero.today_import_kwh = en.flow.grid_kwh;
        hero.has_today_export = en.flow.has_return_kwh;
        hero.today_export_kwh = en.flow.return_kwh;
    }
    const uint32_t hero_col = hero.exporting ? hero.export_color : hero.import_color;

    const PanelEnergyGauge &solar = en.solar_ring;
    const bool show_solar = solar.enabled;

    static PanelEnergyGauge rings[5];
    size_t ring_count = en.ring_count;
    if (ring_count > 5) ring_count = 5;
    if (ring_count > 0) {
        for (size_t i = 0; i < ring_count; ++i) rings[i] = en.rings[i];
    } else if (!en.has_hero && en.circle_count > 0) {
        constexpr uint32_t pal[5] = {0x38BDF8, 0xF43F5E, 0x34D399, 0xF59E0B, 0xFB923C};
        for (size_t i = 0; i < en.circle_count && ring_count < 5; ++i) {
            if (std::strcmp(en.circles[i].unit, "W") == 0 && i == 0) continue;
            PanelEnergyGauge &dst = rings[ring_count];
            dst = {};
            std::snprintf(dst.name, sizeof(dst.name), "%.64s", en.circles[i].name);
            std::snprintf(dst.state, sizeof(dst.state), "%.32s", en.circles[i].state);
            std::snprintf(dst.unit, sizeof(dst.unit), "%.16s", en.circles[i].unit);
            dst.color = pal[ring_count % 5];
            dst.progress = en.circles[i].state[0] ? 40 : 0;
            ++ring_count;
        }
    }

    const int stage_w = portrait ? 764 : 1126;
    const int stage_h = portrait ? (snapshot.has_active_media ? 700 : 790)
                                 : (snapshot.has_active_media ? 470 : 560);

    lv_obj_t *stage = lv_obj_create(content);
    clear_box(stage);
    lv_obj_set_size(stage, stage_w, stage_h);
    lv_obj_set_style_bg_color(stage, lv_color_hex(0x0A0C0F), 0);
    lv_obj_set_style_bg_opa(stage, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(stage, 24, 0);
    lv_obj_set_style_border_width(stage, 1, 0);
    lv_obj_set_style_border_color(stage, lv_color_hex(0x1E232D), 0);
    lv_obj_set_event_bubble(stage, true);

    auto format_gauge_val = [](const PanelEnergyGauge &g, char *out, size_t cap) {
        if (!g.state[0]) {
            std::snprintf(out, cap, "--");
            return;
        }
        // Round live wattage readings to whole integers for crisp HomeWizard-style readability.
        if (g.has_numeric && std::strcmp(g.unit, "W") == 0) {
            std::snprintf(out, cap, "%.0f", static_cast<double>(g.numeric));
        } else {
            std::snprintf(out, cap, "%s", g.state);
        }
        to_dutch_decimal(out);
    };

    auto draw_hero_block = [&](int hx, int hy, int h_diam, int solar_dx, int solar_dy) {
        const int hr = h_diam / 2;
        if (show_solar) {
            const int sr_diam = portrait ? 96 : 94;
            const int sr = sr_diam / 2;
            int sx = hx + solar_dx;
            int sy = hy + solar_dy;
            if (sx - sr < 14) sx = sr + 14;
            if (sx + sr > stage_w - 14) sx = stage_w - sr - 14;
            if (sy - sr < 14) sy = sr + 14;
            hw_solar_dotted_line(stage, hx, hy, hr, sx, sy, sr, solar.color);
            char sv[32];
            format_gauge_val(solar, sv, sizeof(sv));
            hw_arc_gauge(stage, sx, sy, sr_diam, 8, solar.color, solar.progress, sv,
                         solar.unit[0] ? solar.unit : "W", "Zon", false, true);
        }

        char hv[32];
        format_gauge_val(hero, hv, sizeof(hv));
        hw_arc_gauge(stage, hx, hy, h_diam, h_diam >= 230 ? 18 : 15, hero_col, hero.progress,
                     hv, hero.unit[0] ? hero.unit : "W", "", true, false);

        // HomeWizard today export/import line directly under Hero circle: ↑11,8  ↓14,5 kWh
        lv_obj_t *sub_row = row(stage, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 10);
        lv_obj_set_flex_align(sub_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_event_bubble(sub_row, true);

        char exp_b[24] = "↑ --";
        char imp_b[24] = "↓ --";
        if (hero.has_today_export) {
            std::snprintf(exp_b, sizeof(exp_b), "↑%.1f", static_cast<double>(hero.today_export_kwh));
            to_dutch_decimal(exp_b);
        }
        if (hero.has_today_import) {
            std::snprintf(imp_b, sizeof(imp_b), "↓%.1f", static_cast<double>(hero.today_import_kwh));
            to_dutch_decimal(imp_b);
        }
        text(sub_row, exp_b, &ui_font_16, hero.export_color);
        text(sub_row, imp_b, &ui_font_16, hero.import_color);
        text(sub_row, "kWh", &ui_font_14, col_muted);
        lv_obj_update_layout(sub_row);
        const int sw = lv_obj_get_width(sub_row);
        lv_obj_set_pos(sub_row, hx - sw / 2, hy + hr + 12);
    };

    const bool is_center = (std::strcmp(en.layout, "hero_center") == 0);
    const bool is_top = (std::strcmp(en.layout, "hero_top") == 0);
    const bool is_even = (std::strcmp(en.layout, "grid_even") == 0 ||
                          std::strcmp(en.layout, "grid_2") == 0 ||
                          std::strcmp(en.layout, "grid_3") == 0 ||
                          std::strcmp(en.layout, "single_row") == 0);

    if (is_center) {
        const int h_diam = portrait ? 236 : 228;
        const int hx = stage_w / 2;
        const int hy = portrait ? (stage_h / 2 - 20) : (stage_h / 2 - 12);
        draw_hero_block(hx, hy, h_diam, portrait ? 168 : 162, portrait ? -116 : -118);

        const int r_diam = portrait ? (ring_count <= 4 ? 156 : 144) : (ring_count <= 4 ? 152 : 136);
        const int arc_w = r_diam >= 150 ? 12 : 10;
        const int p_slots[5][2] = {
            {152, 138},
            {stage_w - 152, 138},
            {152, stage_h - 165},
            {stage_w - 152, stage_h - 165},
            {stage_w / 2, stage_h - 92},
        };
        const int l_slots[5][2] = {
            {168, hy - 96},
            {168, hy + 100},
            {stage_w - 168, hy - 96},
            {stage_w - 168, hy + 100},
            {hx - h_diam / 2 - 96, hy - h_diam / 2 + 12},
        };
        for (size_t i = 0; i < ring_count; ++i) {
            const int rx = portrait ? p_slots[i][0] : l_slots[i][0];
            const int ry = portrait ? p_slots[i][1] : l_slots[i][1];
            char rv[32];
            format_gauge_val(rings[i], rv, sizeof(rv));
            hw_arc_gauge(stage, rx, ry, r_diam, arc_w, rings[i].color, rings[i].progress,
                         rv, rings[i].unit, rings[i].name, false, false);
        }
    } else if (is_top || (portrait && !is_even)) {
        // Hero centered at top + rings cleanly arranged below (+ optional bars at bottom in portrait).
        const bool show_bars = (en.bar_count > 0);
        const int h_diam = portrait ? 256 : 206;
        const int hx = stage_w / 2;
        const int hy = portrait ? (show_bars ? 156 : 170) : 120;
        draw_hero_block(hx, hy, h_diam, portrait ? 196 : 164, portrait ? -72 : -54);

        if (ring_count > 0) {
            const int cols = portrait ? (ring_count <= 2 ? static_cast<int>(ring_count) : (ring_count <= 4 ? 2 : 3))
                                      : static_cast<int>(ring_count);
            const int rows = (static_cast<int>(ring_count) + cols - 1) / cols;
            const int r_diam = portrait ? (cols >= 3 ? 148 : 168) : (ring_count >= 5 ? 138 : 154);
            const int arc_w = r_diam >= 160 ? 13 : 11;
            const int start_y = portrait ? (show_bars ? 448 : 492) : (stage_h - (show_bars ? 158 : 104));
            const int row_step = portrait ? (show_bars ? 184 : 216) : 0;
            for (size_t i = 0; i < ring_count; ++i) {
                const int row_idx = static_cast<int>(i) / cols;
                const int col_idx = static_cast<int>(i) % cols;
                const int in_row = (row_idx == rows - 1) ? (static_cast<int>(ring_count) - row_idx * cols) : cols;
                const int cell_w = (stage_w - 48) / in_row;
                const int rx = 24 + cell_w * col_idx + cell_w / 2;
                const int ry = start_y + row_idx * row_step;
                char rv[32];
                format_gauge_val(rings[i], rv, sizeof(rv));
                hw_arc_gauge(stage, rx, ry, r_diam, arc_w, rings[i].color, rings[i].progress,
                             rv, rings[i].unit, rings[i].name, false, false);
            }
        }
        if (show_bars) {
            lv_obj_t *brow = row(stage, stage_w - 48, LV_SIZE_CONTENT, 14);
            lv_obj_set_flex_align(brow, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_pos(brow, 24, stage_h - 90);
            lv_obj_set_event_bubble(brow, true);
            const int bw = ((stage_w - 48) - static_cast<int>(en.bar_count - 1) * 14) / static_cast<int>(en.bar_count);
            for (size_t b = 0; b < en.bar_count && b < 3; ++b) {
                hw_metric_bar(brow, en.bars[b], bw);
            }
        }
    } else if (is_even) {
        // Equal-sized proportional arc circles (Hero + secondary rings).
        static PanelEnergyGauge all[6];
        all[0] = hero;
        all[0].color = hero_col;
        if (!all[0].name[0]) std::strcpy(all[0].name, hero.exporting ? "Teruglevering" : "Energie");
        size_t total = 1;
        for (size_t i = 0; i < ring_count && total < 6; ++i) all[total++] = rings[i];

        const int cols = portrait ? 2 : (total <= 3 ? static_cast<int>(total) : (total == 4 ? 2 : 3));
        const int rows = (static_cast<int>(total) + cols - 1) / cols;
        const int cell_w = (stage_w - 40) / cols;
        const int cell_h = (stage_h - 40) / rows;
        int diam = (cell_w < cell_h ? cell_w : cell_h) - 26;
        if (diam > 210) diam = 210;
        if (diam < 130) diam = 130;
        for (size_t i = 0; i < total; ++i) {
            const int r_idx = static_cast<int>(i) / cols;
            const int c_idx = static_cast<int>(i) % cols;
            const int in_row = (r_idx == rows - 1) ? (static_cast<int>(total) - r_idx * cols) : cols;
            const int rw = (stage_w - 40) / in_row;
            const int cx = 20 + rw * c_idx + rw / 2;
            const int cy = 20 + cell_h * r_idx + cell_h / 2;
            char vbuf[32];
            format_gauge_val(all[i], vbuf, sizeof(vbuf));
            hw_arc_gauge(stage, cx, cy, diam, 13, all[i].color, all[i].progress,
                         vbuf, all[i].unit, all[i].name, false, false);
        }
    } else {
        // Default: hw_left (HomeWizard Energy Display classic in Landscape!).
        const bool has_bars = en.bar_count > 0;
        const int h_diam = has_bars ? 242 : 260;
        const int hx = has_bars ? 210 : 250;
        const int hy = stage_h / 2 - 14;
        draw_hero_block(hx, hy, h_diam, has_bars ? 162 : 176, -124);

        const int zone_x = has_bars ? 430 : 480;
        const int zone_w = has_bars ? 340 : (stage_w - 510);
        if (ring_count == 1) {
            char rv[32];
            format_gauge_val(rings[0], rv, sizeof(rv));
            hw_arc_gauge(stage, zone_x + zone_w / 2, stage_h / 2, 184, 14, rings[0].color,
                         rings[0].progress, rv, rings[0].unit, rings[0].name, false, false);
        } else if (ring_count == 2) {
            const int d2 = has_bars ? 164 : 182;
            if (has_bars) {
                // Exact HomeWizard photo: 2 stacked rings in middle column + 3 metric bars on right!
                for (size_t i = 0; i < 2; ++i) {
                    char rv[32];
                    format_gauge_val(rings[i], rv, sizeof(rv));
                    hw_arc_gauge(stage, zone_x + zone_w / 2,
                                 i == 0 ? (stage_h / 2 - 102) : (stage_h / 2 + 102),
                                 d2, 13, rings[i].color, rings[i].progress, rv, rings[i].unit,
                                 rings[i].name, false, false);
                }
            } else {
                for (size_t i = 0; i < 2; ++i) {
                    char rv[32];
                    format_gauge_val(rings[i], rv, sizeof(rv));
                    hw_arc_gauge(stage, zone_x + (zone_w / 2) * static_cast<int>(i) + zone_w / 4,
                                 stage_h / 2, d2, 14, rings[i].color, rings[i].progress, rv,
                                 rings[i].unit, rings[i].name, false, false);
                }
            }
        } else if (ring_count >= 3) {
            const int cols = has_bars ? 2 : (ring_count <= 4 ? 2 : 3);
            const int rows = (static_cast<int>(ring_count) + cols - 1) / cols;
            const int r_diam = has_bars ? (ring_count >= 4 ? 132 : 144) : (ring_count >= 5 ? 148 : 162);
            const int arc_w = r_diam >= 150 ? 12 : 10;
            const int row_gap = rows > 1 ? (r_diam + 30) : 0;
            const int base_y = stage_h / 2 - ((rows - 1) * row_gap) / 2;
            for (size_t i = 0; i < ring_count; ++i) {
                const int r_idx = static_cast<int>(i) / cols;
                const int c_idx = static_cast<int>(i) % cols;
                const int in_row = (r_idx == rows - 1) ? (static_cast<int>(ring_count) - r_idx * cols) : cols;
                const int cw = zone_w / in_row;
                const int rx = zone_x + cw * c_idx + cw / 2;
                const int ry = base_y + r_idx * row_gap;
                char rv[32];
                format_gauge_val(rings[i], rv, sizeof(rv));
                hw_arc_gauge(stage, rx, ry, r_diam, arc_w, rings[i].color, rings[i].progress,
                             rv, rings[i].unit, rings[i].name, false, false);
            }
        }

        if (has_bars) {
            const int bx = stage_w - 306;
            const int bw = 276;
            lv_obj_t *bcol = column(stage, bw, LV_SIZE_CONTENT, 28);
            lv_obj_set_event_bubble(bcol, true);
            for (size_t b = 0; b < en.bar_count && b < 3; ++b) {
                hw_metric_bar(bcol, en.bars[b], bw);
            }
            lv_obj_update_layout(bcol);
            const int bh = lv_obj_get_height(bcol);
            lv_obj_set_pos(bcol, bx, (stage_h - bh) / 2);
        }
    }

    // Ensure configured metric bars (e.g. Gas Kosten / Electra Kosten) are ALWAYS visible
    // below the stage when the selected layout (hero_center / grid_even) doesn't place them inside.
    if ((is_center || is_even) && en.bar_count > 0) {
        lv_obj_t *extra_bars = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
        lv_obj_set_flex_align(extra_bars, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_event_bubble(extra_bars, true);
        const int eb_total = portrait ? 764 : 1126;
        const int ebw = (eb_total - static_cast<int>(en.bar_count - 1) * 12) / static_cast<int>(en.bar_count);
        for (size_t b = 0; b < en.bar_count && b < 3; ++b) {
            hw_metric_bar(extra_bars, en.bars[b], ebw);
        }
    }

    // 2 favorite individual energy meters rendered as bounded pill cards (zero overlap/clipping).
    lv_obj_t *fav_wrap = portrait ? column(content, LV_PCT(100), LV_SIZE_CONTENT, 8)
                                  : row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
    lv_obj_set_event_bubble(fav_wrap, true);
    size_t fav_shown = 0;
    for (size_t i = 0; i < en.device_count && i < 20 && fav_shown < 2; ++i) {
        if (!en.device_favorite[i]) continue;
        lv_obj_t *pill = row(fav_wrap, portrait ? LV_PCT(100) : 0, LV_SIZE_CONTENT, 10);
        if (!portrait) lv_obj_set_flex_grow(pill, 1);
        lv_obj_set_style_bg_color(pill, lv_color_hex(0x13161C), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(pill, 1, 0);
        lv_obj_set_style_border_color(pill, lv_color_hex(0x232833), 0);
        lv_obj_set_style_radius(pill, 12, 0);
        lv_obj_set_style_pad_hor(pill, 14, 0);
        lv_obj_set_style_pad_ver(pill, 10, 0);
        lv_obj_set_flex_align(pill, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_event_bubble(pill, true);

        char nbuf[112];
        std::snprintf(nbuf, sizeof(nbuf), LV_SYMBOL_CHARGE "  %s", en.devices[i].name);
        lv_obj_t *nl = text(pill, nbuf, &ui_font_14, col_muted);
        lv_obj_set_width(nl, 0);
        lv_obj_set_flex_grow(nl, 1);
        lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
        lv_obj_set_event_bubble(nl, true);

        char vbuf[48];
        format_state(en.devices[i], vbuf, sizeof(vbuf));
        to_dutch_decimal(vbuf);
        lv_obj_t *vl = text(pill, vbuf, &ui_font_14, col_text);
        lv_obj_set_event_bubble(vl, true);
        ++fav_shown;
    }
    if (fav_shown == 0) {
        text(fav_wrap, "Kies tot 2 favoriete apparaten via Energie of het HA zijmenu", &ui_font_14, col_muted);
    }

    // Active lockscreen media bar (matching prototype/app.js ambient mediaBar with tik-popups).
    if (snapshot.has_active_media) {
        const PanelMediaPlayer &am = snapshot.active_media;
        const bool playing = std::strcmp(am.base.state, "playing") == 0;
        lv_obj_t *mbar = row(content, LV_PCT(100), LV_SIZE_CONTENT, 8);
        style_card(mbar, true);
        lv_obj_set_style_pad_ver(mbar, 10, 0);
        lv_obj_set_style_pad_hor(mbar, 14, 0);
        lv_obj_set_flex_align(mbar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        // Do NOT bubble clicks from the media bar to ambient->Home!
        lv_obj_set_event_bubble(mbar, false);

        render_art_thumb(mbar, am.art, 52, am.spotify_capable);

        lv_obj_t *meta_btn = lv_button_create(mbar);
        clear_box(meta_btn);
        lv_obj_set_flex_grow(meta_btn, 1);
        lv_obj_set_height(meta_btn, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(meta_btn, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(meta_btn, 2, 0);
        lv_obj_set_style_shadow_width(meta_btn, 0, 0);
        lv_obj_add_event_cb(meta_btn, open_media_dialog_cb, LV_EVENT_CLICKED,
                            reinterpret_cast<void *>(static_cast<uintptr_t>((0xFEu << 2) | static_cast<unsigned>(MediaDialog::Source))));

        lv_obj_t *t_lbl = text(meta_btn, am.title[0] ? am.title : am.base.name, &ui_font_16, col_text);
        lv_obj_set_width(t_lbl, LV_PCT(100));
        lv_label_set_long_mode(t_lbl, LV_LABEL_LONG_DOT);
        char sub_m[208];
        if (am.artist[0]) std::snprintf(sub_m, sizeof(sub_m), "%s · %s", am.artist, am.base.name);
        else std::snprintf(sub_m, sizeof(sub_m), "%s · %s", playing ? "Speelt af" : "Gepauzeerd", am.base.name);
        lv_obj_t *s_lbl = text(meta_btn, sub_m, &ui_font_14, col_accent);
        lv_obj_set_width(s_lbl, LV_PCT(100));
        lv_label_set_long_mode(s_lbl, LV_LABEL_LONG_DOT);

        lv_obj_t *btns = row(mbar, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 6);
        lv_obj_t *b_prev = button(btns, LV_SYMBOL_PREV, active_media_action, const_cast<char *>("media_previous_track"), false);
        lv_obj_t *b_pp = button(btns, playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY, active_media_action, const_cast<char *>("media_play_pause"), true);
        lv_obj_t *b_next = button(btns, LV_SYMBOL_NEXT, active_media_action, const_cast<char *>("media_next_track"), false);
        lv_obj_t *b_stop = button(btns, LV_SYMBOL_STOP, active_media_action, const_cast<char *>("media_stop"), false);
        lv_obj_t *b_cast = button(btns, LV_SYMBOL_WIFI, open_media_dialog_cb,
                                  reinterpret_cast<void *>(static_cast<uintptr_t>((0xFEu << 2) | static_cast<unsigned>(MediaDialog::Cast))), false);
        lv_obj_t *b_vol = button(btns, LV_SYMBOL_VOLUME_MAX, open_media_dialog_cb,
                                 reinterpret_cast<void *>(static_cast<uintptr_t>((0xFEu << 2) | static_cast<unsigned>(MediaDialog::Volume))), false);
        lv_obj_t *const mbs[] = {b_prev, b_pp, b_next, b_stop, b_cast, b_vol};
        for (lv_obj_t *mb : mbs) lv_obj_set_size(mb, 44, 42);
    }

    char footer_line[160];
    if (snapshot.stale) {
        std::snprintf(footer_line, sizeof(footer_line), "Home Assistant offline  ·  gegevens mogelijk verouderd");
    } else {
        std::snprintf(footer_line, sizeof(footer_line), "Home Assistant verbonden  ·  %s",
                      snapshot.area[0] ? snapshot.area : "Tik voor Home");
    }
    text(content, footer_line, &ui_font_14, col_muted);
}

/** Render secondary placeholder pages and the More/settings page with Portrait/Landscape toggle. */
void placeholder(lv_obj_t *body) {
    lv_obj_t *content = column(body, LV_PCT(100), LV_PCT(100), 16);
    lv_obj_set_style_pad_all(content, 24, 0);
    lv_obj_set_scrollable(content, true);
    lv_obj_t *hrow = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(hrow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    moon_button(hrow);
    text(hrow, page_title(current), &ui_font_28, col_text);
    if (current != Page::More) {
        text(content, "Deze pagina volgt in een volgende fase.", &ui_font_16, col_muted);
        return;
    }

    // Screen orientation selector (persisted in NVS, reboots cleanly into new orientation).
    lv_obj_t *rot_card = column(content, LV_PCT(100), LV_SIZE_CONTENT, 10);
    style_card(rot_card);
    text(rot_card, "Schermstand (oriëntatie)", &ui_font_20, col_accent);
    text(rot_card, "Kies landschap (1280×800) of portret (800×1280). Het paneel herstart kort om de nieuwe stand toe te passen.",
         &ui_font_14, col_muted);

    lv_obj_t *rot_row = lv_obj_create(rot_card);
    clear_box(rot_row);
    lv_obj_set_width(rot_row, LV_PCT(100));
    lv_obj_set_height(rot_row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(rot_row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(rot_row, 8, 0);
    lv_obj_set_style_pad_column(rot_row, 8, 0);

    constexpr struct {
        const char *label;
        int deg;
    } orientations[] = {
        {"Landschap (90°)", 90},
        {"Portret (0°)", 0},
        {"Landschap (270°)", 270},
        {"Portret (180°)", 180},
    };
    for (const auto &o : orientations) {
        const bool active = (snapshot.rotation_degrees == o.deg);
        lv_obj_t *btn = button(rot_row, o.label, select_rotation,
                               reinterpret_cast<void *>(static_cast<uintptr_t>(o.deg)), active);
        lv_obj_set_width(btn, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(btn, 18, 0);
    }

    // Backlight brightness & ambient timeout (synced bidirectionally with Home Assistant Sidebar).
    lv_obj_t *disp_card = column(content, LV_PCT(100), LV_SIZE_CONTENT, 10);
    style_card(disp_card);
    text(disp_card, "Helderheid & Rustscherm (synct met HA)", &ui_font_20, col_accent);
    char b_lbl[64];
    std::snprintf(b_lbl, sizeof(b_lbl), "Schermhelderheid: %u%%",
                  static_cast<unsigned>(snapshot.brightness_pct ? snapshot.brightness_pct : 100));
    text(disp_card, b_lbl, &ui_font_14, col_muted);
    lv_obj_t *bri_row = row(disp_card, LV_PCT(100), LV_SIZE_CONTENT, 8);
    constexpr int bri_opts[4] = {25, 50, 75, 100};
    for (int bp : bri_opts) {
        char lbl[12];
        std::snprintf(lbl, sizeof(lbl), "%d%%", bp);
        const bool active = (snapshot.brightness_pct == bp);
        lv_obj_t *btn = button(bri_row, lbl, select_brightness,
                               reinterpret_cast<void *>(static_cast<uintptr_t>(bp)), active);
        lv_obj_set_width(btn, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(btn, 20, 0);
    }

    char t_lbl[72];
    std::snprintf(t_lbl, sizeof(t_lbl), "Terug naar rustscherm na: %u sec",
                  static_cast<unsigned>(snapshot.idle_timeout_s ? snapshot.idle_timeout_s : 60));
    text(disp_card, t_lbl, &ui_font_14, col_muted);
    lv_obj_t *to_row = row(disp_card, LV_PCT(100), LV_SIZE_CONTENT, 8);
    constexpr int to_opts[4] = {30, 60, 120, 300};
    for (int sec : to_opts) {
        char lbl[16];
        std::snprintf(lbl, sizeof(lbl), "%ds", sec);
        const bool active = (snapshot.idle_timeout_s == sec);
        lv_obj_t *btn = button(to_row, lbl, select_idle_timeout,
                               reinterpret_cast<void *>(static_cast<uintptr_t>(sec)), active);
        lv_obj_set_width(btn, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(btn, 20, 0);
    }

    char tz_lbl[72];
    std::snprintf(tz_lbl, sizeof(tz_lbl), "Tijdzone: %s",
                  snapshot.timezone[0] ? snapshot.timezone : "Europe/Amsterdam");
    text(disp_card, tz_lbl, &ui_font_14, col_muted);
    lv_obj_t *tz_row = lv_obj_create(disp_card);
    clear_box(tz_row);
    lv_obj_set_width(tz_row, LV_PCT(100));
    lv_obj_set_height(tz_row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(tz_row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(tz_row, 8, 0);
    lv_obj_set_style_pad_column(tz_row, 8, 0);
    static constexpr const char *tz_opts[] = {
        "Europe/Amsterdam", "Europe/Brussels", "Europe/Berlin",
        "Europe/Paris", "Europe/London", "UTC",
    };
    const char *cur_tz = snapshot.timezone[0] ? snapshot.timezone : "Europe/Amsterdam";
    for (const char *tz : tz_opts) {
        lv_obj_t *tb = button(tz_row, tz, select_timezone_cb, const_cast<char *>(tz),
                              std::strcmp(cur_tz, tz) == 0);
        lv_obj_set_width(tb, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(tb, 14, 0);
    }

    // Firmware & wireless OTA update card (check & start updates directly from the screen).
    lv_obj_t *ota_card = column(content, LV_PCT(100), LV_SIZE_CONTENT, 10);
    style_card(ota_card, snapshot.ota_update_available);
    text(ota_card, "Firmware & Draadloze updates (OTA)", &ui_font_20, col_accent);
    char ota_line[160];
    if (snapshot.ota_update_available && snapshot.ota_latest_version[0]) {
        std::snprintf(ota_line, sizeof(ota_line), "Geïnstalleerd: %s  ·  Nieuwe versie beschikbaar: %s",
                      PANEL_FW_VERSION, snapshot.ota_latest_version);
    } else if (snapshot.ota_latest_version[0]) {
        std::snprintf(ota_line, sizeof(ota_line), "Geïnstalleerd: %s  ·  Laatste op GitHub: %s (up-to-date)",
                      PANEL_FW_VERSION, snapshot.ota_latest_version);
    } else {
        std::snprintf(ota_line, sizeof(ota_line), "Geïnstalleerd: %s  ·  Dual-OTA met automatische rollback actief",
                      PANEL_FW_VERSION);
    }
    text(ota_card, ota_line, &ui_font_14, snapshot.ota_update_available ? col_text : col_muted);
    if (snapshot.ota_message[0] && !snapshot.ota_active) {
        text(ota_card, snapshot.ota_message, &ui_font_14, col_warn_text);
    }
    lv_obj_t *ota_row = row(ota_card, LV_PCT(100), LV_SIZE_CONTENT, 10);
    lv_obj_t *chk_btn = button(ota_row, "Controleer op updates", check_ota_cb, nullptr, false);
    lv_obj_set_width(chk_btn, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(chk_btn, 18, 0);
    if (snapshot.ota_update_available && snapshot.ota_latest_version[0]) {
        char upd_lbl[64];
        std::snprintf(upd_lbl, sizeof(upd_lbl), "Update naar %s installeren", snapshot.ota_latest_version);
        lv_obj_t *upd_btn = button(ota_row, upd_lbl, start_ota_cb, nullptr, true);
        lv_obj_set_width(upd_btn, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(upd_btn, 20, 0);
    }

    // Pairing info card.
    lv_obj_t *info = column(content, LV_PCT(100), LV_SIZE_CONTENT, 8);
    style_card(info);
    text(info, "Huidige koppeling", &ui_font_20, col_accent);
    char line[256];
    std::snprintf(line, sizeof(line), "Scherm: %s", snapshot.display_name[0] ? snapshot.display_name : "-");
    text(info, line);
    std::snprintf(line, sizeof(line), "Kamer: %s", snapshot.area[0] ? snapshot.area : "-");
    text(info, line);
    std::snprintf(line, sizeof(line), "Home Assistant: %s", snapshot.origin[0] ? snapshot.origin : "-");
    text(info, line);
    std::snprintf(line, sizeof(line), "Wifi: %s (%s)",
                  snapshot.wifi_ssid[0] ? snapshot.wifi_ssid : "-",
                  snapshot.wifi_connected ? "verbonden" : "niet verbonden");
    text(info, line);
    std::snprintf(line, sizeof(line), "Opslag: %s",
                  snapshot.storage_encrypted ? "Versleutelde NVS" : "Standaard NVS (ontwikkelbord)");
    text(info, line);
    std::snprintf(line, sizeof(line), "Firmware: %s (Dual-OTA + auto-rollback)", PANEL_FW_VERSION);
    text(info, line, &ui_font_14, col_accent);

    status_label = text(content, "", &ui_font_14, col_warn_text);
    lv_obj_t *reset_btn = button(
        content,
        reset_confirm ? "Nogmaals tikken om koppeling te wissen" : "Koppeling resetten en wizard herstarten",
        reset_setup, nullptr, reset_confirm);
    lv_obj_set_width(reset_btn, LV_PCT(100));
}

/** Alarm page callbacks (multi-panel Ring & Tuya + mandatory 6-10 digit PIN keypad). */
void select_alarm_panel_cb(lv_event_t *event) {
    selected_alarm_idx = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
    alarm_local_msg[0] = '\0';
    render();
    last_touch = lv_tick_get();
}

void select_alarm_mode_cb(lv_event_t *event) {
    const char *act = static_cast<const char *>(lv_event_get_user_data(event));
    if (act) {
        std::snprintf(alarm_pending_action, sizeof(alarm_pending_action), "%s", act);
        alarm_local_msg[0] = '\0';
        render();
    }
    last_touch = lv_tick_get();
}

void alarm_pin_key_cb(lv_event_t *event) {
    const auto key = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    const size_t len = std::strlen(alarm_pin_buf);
    if (key == 10) {
        if (len > 0) alarm_pin_buf[len - 1] = '\0';
        alarm_local_msg[0] = '\0';
    } else if (key == 11) {
        if (len < 6 || len > 10) {
            std::snprintf(alarm_local_msg, sizeof(alarm_local_msg), "Voer 6 tot 10 cijfers in.");
        } else if (!alarm_pending_action[0]) {
            std::snprintf(alarm_local_msg, sizeof(alarm_local_msg), "Kies eerst een alarmstand (Uit/Thuis/Afwezig/Nacht).");
        } else if (selected_alarm_idx >= 0 && static_cast<size_t>(selected_alarm_idx) < snapshot.security.panel_count) {
            const char *eid = snapshot.security.panels[selected_alarm_idx].id;
            panel_alarm_command(eid, alarm_pending_action, alarm_pin_buf);
            alarm_pin_buf[0] = '\0';
            std::snprintf(alarm_local_msg, sizeof(alarm_local_msg), "Code controleren...");
        }
    } else if (key <= 9 && len < 10) {
        alarm_pin_buf[len] = static_cast<char>('0' + key);
        alarm_pin_buf[len + 1] = '\0';
        alarm_local_msg[0] = '\0';
    }
    render();
    last_touch = lv_tick_get();
}

const char *alarm_state_nl(const char *st) {
    if (!st || !st[0]) return "Onbekend";
    if (std::strcmp(st, "disarmed") == 0) return "Uitgeschakeld";
    if (std::strcmp(st, "armed_home") == 0) return "Thuis";
    if (std::strcmp(st, "armed_away") == 0) return "Afwezig";
    if (std::strcmp(st, "armed_night") == 0) return "Nacht";
    if (std::strcmp(st, "armed_vacation") == 0) return "Vakantie";
    if (std::strcmp(st, "arming") == 0) return "Inschakelen...";
    if (std::strcmp(st, "pending") == 0) return "Inloopvertraging";
    if (std::strcmp(st, "triggered") == 0) return "ALARM!";
    return st;
}

/** Render the Beveiliging / Alarm page supporting Ring & Tuya panels with mandatory 6-10 digit PIN. */
void alarm_page(lv_obj_t *body, bool portrait) {
    lv_obj_t *content = column(body, LV_PCT(100), LV_PCT(100), 14);
    lv_obj_set_style_pad_all(content, 24, 0);
    lv_obj_set_scrollable(content, true);

    lv_obj_t *hdr = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *hl = row(hdr, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(hl, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    moon_button(hl);
    text(hl, "Alarm.", &ui_font_28, col_text);
    lv_obj_t *rb = button(hdr, LV_SYMBOL_REFRESH, [](lv_event_t *) { panel_fetch_security(); last_touch = lv_tick_get(); }, nullptr, false);
    lv_obj_set_size(rb, 44, 40);

    const PanelSecurityState &sec = snapshot.security;
    if (sec.loading && !sec.loaded) {
        text(content, "Alarmpanelen laden (Ring & Tuya)...", &ui_font_16, col_accent);
        return;
    }
    if (sec.panel_count == 0) {
        lv_obj_t *ec = column(content, LV_PCT(100), LV_SIZE_CONTENT, 8);
        style_card(ec);
        text(ec, "Geen alarmpanelen gevonden", &ui_font_20, col_text);
        text(ec, "Koppel Ring of Tuya Alarm in Home Assistant (alarm_control_panel.*).", &ui_font_14, col_muted);
        return;
    }

    if (selected_alarm_idx < 0 || static_cast<size_t>(selected_alarm_idx) >= sec.panel_count) {
        selected_alarm_idx = 0;
    }

    // Selector cards for ALL alarm panels (e.g. Ring AND Tuya).
    lv_obj_t *pgrid = lv_obj_create(content);
    clear_box(pgrid);
    lv_obj_set_width(pgrid, LV_PCT(100));
    lv_obj_set_height(pgrid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pgrid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(pgrid, 10, 0);
    lv_obj_set_style_pad_column(pgrid, 10, 0);
    for (size_t i = 0; i < sec.panel_count && i < 6; ++i) {
        const PanelAlarmInfo &p = sec.panels[i];
        const bool sel = (static_cast<int>(i) == selected_alarm_idx);
        const bool trig = std::strcmp(p.state, "triggered") == 0;
        lv_obj_t *pc = lv_button_create(pgrid);
        lv_obj_set_width(pc, LV_PCT(sec.panel_count == 1 ? 100 : (portrait ? 48 : 32)));
        lv_obj_set_height(pc, LV_SIZE_CONTENT);
        style_card(pc, sel);
        lv_obj_set_style_pad_all(pc, 14, 0);
        lv_obj_set_flex_flow(pc, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(pc, 4, 0);
        lv_obj_add_event_cb(pc, select_alarm_panel_cb, LV_EVENT_CLICKED,
                            reinterpret_cast<void *>(static_cast<intptr_t>(i)));
        text(pc, p.name, &ui_font_20, col_text);
        text(pc, alarm_state_nl(p.state), &ui_font_16, trig ? 0xEF4444 : (sel ? col_accent : col_muted));
    }

    // Mode selection buttons.
    const PanelAlarmInfo &ap = sec.panels[selected_alarm_idx];
    lv_obj_t *mrow = lv_obj_create(content);
    clear_box(mrow);
    lv_obj_set_width(mrow, LV_PCT(100));
    lv_obj_set_height(mrow, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mrow, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(mrow, 8, 0);
    lv_obj_set_style_pad_column(mrow, 8, 0);

    static constexpr struct {
        const char *label;
        const char *action;
        uint8_t mask;
    } modes[] = {
        {"Uit", "alarm_disarm", 0},
        {"Thuis", "alarm_arm_home", 1},
        {"Afwezig", "alarm_arm_away", 2},
        {"Nacht", "alarm_arm_night", 4},
        {"Vakantie", "alarm_arm_vacation", 8},
    };
    for (const auto &m : modes) {
        if (m.mask != 0 && (ap.mode_mask & m.mask) == 0) continue;
        lv_obj_t *mb = button(mrow, m.label, select_alarm_mode_cb, const_cast<char *>(m.action),
                              std::strcmp(alarm_pending_action, m.action) == 0);
        lv_obj_set_width(mb, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(mb, 20, 0);
    }

    // Mandatory 6-10 digit PIN keypad.
    lv_obj_t *kp_card = column(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
    style_card(kp_card, true);
    lv_obj_set_flex_align(kp_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    char dots[32]{};
    const size_t plen = std::strlen(alarm_pin_buf);
    for (size_t i = 0; i < 10; ++i) {
        dots[i * 2] = (i < plen) ? '*' : (i < 6 ? '_' : '.');
        dots[i * 2 + 1] = ' ';
    }
    dots[20] = '\0';
    text(kp_card, dots, &ui_font_28, col_accent);

    char info_line[140];
    if (alarm_local_msg[0]) {
        std::snprintf(info_line, sizeof(info_line), "%s", alarm_local_msg);
    } else if (sec.feedback[0]) {
        std::snprintf(info_line, sizeof(info_line), "%s", sec.feedback);
    } else if (sec.user_count == 0) {
        std::snprintf(info_line, sizeof(info_line), "Voeg eerst een gebruiker (6-10 cijfers) toe in HA.");
    } else {
        std::snprintf(info_line, sizeof(info_line), "Verplichte code (6-10 cijfers) · %u gebruiker(s)",
                      static_cast<unsigned>(sec.user_count));
    }
    text(kp_card, info_line, &ui_font_14, sec.feedback_error ? col_warn_text : col_muted);

    lv_obj_t *kp_grid = lv_obj_create(kp_card);
    clear_box(kp_grid);
    lv_obj_set_size(kp_grid, 336, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(kp_grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(kp_grid, 8, 0);
    lv_obj_set_style_pad_column(kp_grid, 8, 0);

    static constexpr struct {
        const char *lbl;
        uintptr_t key;
    } keys[] = {
        {"1", 1}, {"2", 2}, {"3", 3},
        {"4", 4}, {"5", 5}, {"6", 6},
        {"7", 7}, {"8", 8}, {"9", 9},
        {LV_SYMBOL_BACKSPACE, 10}, {"0", 0}, {LV_SYMBOL_OK, 11},
    };
    for (const auto &k : keys) {
        lv_obj_t *kb = button(kp_grid, k.lbl, alarm_pin_key_cb, reinterpret_cast<void *>(k.key), k.key == 11);
        lv_obj_set_size(kb, 104, 54);
    }

    // Open security sensors list.
    if (sec.sensor_count > 0) {
        char stitle[64];
        std::snprintf(stitle, sizeof(stitle), "Sensoren (%u open)", static_cast<unsigned>(sec.open_count));
        text(content, stitle, &ui_font_20, sec.open_count > 0 ? 0xF59E0B : col_text);
        lv_obj_t *sgrid = lv_obj_create(content);
        clear_box(sgrid);
        lv_obj_set_width(sgrid, LV_PCT(100));
        lv_obj_set_height(sgrid, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(sgrid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(sgrid, 8, 0);
        lv_obj_set_style_pad_column(sgrid, 8, 0);
        for (size_t i = 0; i < sec.sensor_count && i < 16; ++i) {
            const PanelSecuritySensor &s = sec.sensors[i];
            lv_obj_t *sc = row(sgrid, LV_PCT(portrait ? 48 : 31), 54, 8);
            style_card(sc, s.open);
            lv_obj_set_flex_align(sc, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_t *sn = text(sc, s.name, &ui_font_14, s.open ? col_text : col_muted);
            lv_obj_set_flex_grow(sn, 1);
            lv_label_set_long_mode(sn, LV_LABEL_LONG_DOT);
            text(sc, s.open ? "Open" : "Dicht", &ui_font_14, s.open ? 0xF59E0B : col_accent);
        }
    }
}

/** On-demand camera state: never auto-loads all cameras; loads only the selected camera on click. */
char active_cam_id[129] = {};
char cam_fs_name[65] = {};
uint8_t active_cam_mode = 0; // 0 = idle, 1 = laatste opname, 2 = live bekijken
bool cam_fullscreen = false;
bool cam_fs_mounted = false;
lv_obj_t *cam_fs_img = nullptr;
lv_obj_t *cam_fs_status = nullptr;
lv_obj_t *cam_list_obj = nullptr;
lv_coord_t cam_scroll_y = 0;
lv_obj_t *active_body_obj = nullptr;
Page last_scroll_page = Page::Ambient;
lv_coord_t saved_scroll_y = 0;
lv_image_dsc_t cam_fs_dsc{};
uint32_t last_cam_live_tick = 0;
uint32_t cam_fs_last_rev = 0;
uint32_t cam_last_ok_tick = 0;

/** Update the fullscreen live image widget in-place without rebuilding the screen tree. */
void cam_fs_refresh_frame() {
    if (!cam_fs_img || !active_cam_id[0]) return;
    const uint8_t *px = nullptr;
    uint16_t w = 0, h = 0;
    if (!panel_get_camera_snap(active_cam_id, px, w, h) || !px || w == 0 || h == 0) {
        if (cam_fs_status) {
            lv_label_set_text(cam_fs_status, "Wachten op camerabeeld...");
            lv_obj_clear_flag(cam_fs_status, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    if (cam_fs_status) lv_obj_add_flag(cam_fs_status, LV_OBJ_FLAG_HIDDEN);
    cam_fs_dsc = {};
    cam_fs_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    cam_fs_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    cam_fs_dsc.header.w = w;
    cam_fs_dsc.header.h = h;
    cam_fs_dsc.header.stride = w * 2;
    cam_fs_dsc.data_size = static_cast<uint32_t>(w) * h * 2;
    cam_fs_dsc.data = px;
    lv_image_set_src(cam_fs_img, &cam_fs_dsc);
    lv_obj_invalidate(cam_fs_img);
    cam_fs_last_rev = snapshot.camera_snap_rev;
    cam_last_ok_tick = lv_tick_get();
}

/** Render the Camera's page with per-camera on-demand buttons (Laatste opname / Live bekijken). */
void cameras_page(lv_obj_t *body, bool portrait) {
    lv_obj_t *content = column(body, LV_PCT(100), LV_PCT(100), 14);
    lv_obj_set_style_pad_all(content, 24, 0);
    lv_obj_set_scrollable(content, true);
    cam_list_obj = content;

    lv_obj_t *hdr = row(content, LV_PCT(100), LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *hl = row(hdr, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 12);
    lv_obj_set_flex_align(hl, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    moon_button(hl);
    text(hl, "Camera's.", &ui_font_28, col_text);
    lv_obj_t *rb = button(hdr, LV_SYMBOL_REFRESH, [](lv_event_t *) {
        panel_fetch_cameras();
        last_touch = lv_tick_get();
    }, nullptr, false);
    lv_obj_set_size(rb, 44, 40);

    if (snapshot.cameras_loading && !snapshot.cameras_loaded) {
        text(content, "Camera's laden...", &ui_font_16, col_accent);
        return;
    }
    if (snapshot.camera_count == 0) {
        lv_obj_t *ec = column(content, LV_PCT(100), LV_SIZE_CONTENT, 8);
        style_card(ec);
        text(ec, "Geen camera's gevonden", &ui_font_20, col_text);
        text(ec, "Koppel camera.* entiteiten in Home Assistant.", &ui_font_14, col_muted);
        return;
    }

    lv_obj_t *cgrid = lv_obj_create(content);
    clear_box(cgrid);
    lv_obj_set_width(cgrid, LV_PCT(100));
    lv_obj_set_height(cgrid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(cgrid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(cgrid, 14, 0);
    lv_obj_set_style_pad_column(cgrid, 14, 0);

    for (size_t i = 0; i < snapshot.camera_count && i < 8; ++i) {
        const PanelCameraInfo &c = snapshot.cameras[i];
        bool is_sel = false;
        bool is_live = false;
        const char *sel_vid = nullptr;
        for (size_t v = 0; v < c.view_count && v < 3; ++v) {
            if (active_cam_id[0] && std::strcmp(active_cam_id, c.views[v].id) == 0 && active_cam_mode > 0) {
                is_sel = true;
                is_live = (active_cam_mode == 2 && c.views[v].live);
                sel_vid = c.views[v].id;
                break;
            }
        }

        lv_obj_t *card = column(cgrid, portrait ? LV_PCT(100) : 350, LV_SIZE_CONTENT, 10);
        style_card(card, is_sel);
        lv_obj_set_style_pad_all(card, 14, 0);

        lv_obj_t *top = row(card, LV_PCT(100), LV_SIZE_CONTENT, 8);
        lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        text(top, c.name, &ui_font_16, col_text);
        if (is_live) text(top, "LIVE", &ui_font_14, col_accent);
        else if (is_sel) text(top, "Opname", &ui_font_14, col_muted);

        if (is_sel && sel_vid) {
            const uint8_t *px = nullptr;
            uint16_t w = 0, h = 0;
            const size_t slot = i % 4;
            if (panel_get_camera_snap(sel_vid, px, w, h) && px && w > 0 && h > 0) {
                cam_dsc_pool[slot] = {};
                cam_dsc_pool[slot].header.magic = LV_IMAGE_HEADER_MAGIC;
                cam_dsc_pool[slot].header.cf = LV_COLOR_FORMAT_RGB565;
                cam_dsc_pool[slot].header.w = w;
                cam_dsc_pool[slot].header.h = h;
                cam_dsc_pool[slot].header.stride = w * 2;
                cam_dsc_pool[slot].data_size = static_cast<uint32_t>(w) * h * 2;
                cam_dsc_pool[slot].data = px;
                std::snprintf(cam_dsc_ids[slot], sizeof(cam_dsc_ids[slot]), "%s", sel_vid);

                lv_obj_t *img = lv_image_create(card);
                lv_image_set_src(img, &cam_dsc_pool[slot]);
                lv_obj_set_size(img, 320, 180);
                lv_obj_set_style_radius(img, 10, 0);
                lv_obj_set_style_clip_corner(img, true, 0);
                lv_obj_set_clickable(img, true);
                lv_obj_add_event_cb(img, [](lv_event_t *ev) {
                    const auto idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev));
                    if (idx < snapshot.camera_count) {
                        std::snprintf(cam_fs_name, sizeof(cam_fs_name), "%s", snapshot.cameras[idx].name);
                        cam_fullscreen = true;
                        cam_fs_mounted = false;
                        render_now();
                    }
                    last_touch = lv_tick_get();
                }, LV_EVENT_CLICKED, reinterpret_cast<void *>(i));
            } else {
                lv_obj_t *ph = lv_obj_create(card);
                clear_box(ph);
                lv_obj_set_size(ph, 320, 180);
                lv_obj_set_style_bg_color(ph, lv_color_hex(0x14171D), 0);
                lv_obj_set_style_bg_opa(ph, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(ph, 10, 0);
                lv_obj_t *pl = text(ph, "Beeld laden...", &ui_font_14, col_accent);
                lv_obj_center(pl);
            }
        }

        lv_obj_t *btns = row(card, LV_PCT(100), LV_SIZE_CONTENT, 8);
        if (is_sel) {
            lv_obj_t *fs_btn = button(btns, LV_SYMBOL_EYE_OPEN " Groot", [](lv_event_t *ev) {
                const auto idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev));
                if (idx < snapshot.camera_count) {
                    std::snprintf(cam_fs_name, sizeof(cam_fs_name), "%s", snapshot.cameras[idx].name);
                    cam_fullscreen = true;
                    cam_fs_mounted = false;
                    render_now();
                }
                last_touch = lv_tick_get();
            }, reinterpret_cast<void *>(i), false);
            lv_obj_set_width(fs_btn, LV_SIZE_CONTENT);
            lv_obj_set_style_pad_hor(fs_btn, 12, 0);
        }
        const size_t vcnt = c.view_count > 0 ? (c.view_count > 3 ? 3 : c.view_count) : 1;
        for (size_t v = 0; v < vcnt; ++v) {
            const char *vlabel = c.views[v].label[0] ? c.views[v].label : "Bekijken";
            const bool v_active = (is_sel && sel_vid && std::strcmp(sel_vid, c.views[v].id) == 0);
            const bool v_is_live_btn = c.views[v].live;
            const uintptr_t packed = (static_cast<uintptr_t>(i) << 4) | static_cast<uintptr_t>(v);
            char btxt[40];
            if (v_active && v_is_live_btn) std::snprintf(btxt, sizeof(btxt), "Stop live");
            else std::snprintf(btxt, sizeof(btxt), "%s", vlabel);

            lv_obj_t *vb = button(btns, btxt, [](lv_event_t *ev) {
                const auto p = reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev));
                const size_t ci = p >> 4;
                const size_t vi = p & 0x0Fu;
                if (ci < snapshot.camera_count && vi < snapshot.cameras[ci].view_count) {
                    const PanelCameraView &vw = snapshot.cameras[ci].views[vi];
                    if (active_cam_mode == 2 && std::strcmp(active_cam_id, vw.id) == 0) {
                        active_cam_mode = 0;
                        active_cam_id[0] = '\0';
                        cam_fullscreen = false;
                        cam_fs_mounted = false;
                    } else {
                        if (cam_list_obj) cam_scroll_y = lv_obj_get_scroll_y(cam_list_obj);
                        std::snprintf(active_cam_id, sizeof(active_cam_id), "%s", vw.id);
                        std::snprintf(cam_fs_name, sizeof(cam_fs_name), "%s", snapshot.cameras[ci].name);
                        active_cam_mode = vw.live ? 2 : 1;
                        cam_fullscreen = true;
                        cam_fs_mounted = false;
                        last_cam_live_tick = lv_tick_get();
                        cam_last_ok_tick = lv_tick_get();
                        panel_fetch_camera_snap(active_cam_id);
                    }
                    render_now();
                }
                last_touch = lv_tick_get();
            }, reinterpret_cast<void *>(packed), v_active);
            lv_obj_set_flex_grow(vb, 1);
        }
    }
    if (cam_scroll_y > 0) {
        lv_obj_update_layout(content);
        lv_obj_scroll_to_y(content, cam_scroll_y, LV_ANIM_OFF);
    }
}

void render_now() {
    flow_dot_count = 0;

    // Preserve scroll position across periodic HA state refreshes on the same page.
    if (snapshot_valid && snapshot.stage == PanelStage::Ready && active_body_obj && current == last_scroll_page) {
        lv_obj_t *sc = lv_obj_get_child(active_body_obj, 0);
        if (sc && lv_obj_has_flag(sc, LV_OBJ_FLAG_SCROLLABLE)) {
            saved_scroll_y = lv_obj_get_scroll_y(sc);
        }
    } else {
        saved_scroll_y = 0;
        last_scroll_page = current;
    }
    active_body_obj = nullptr;

    // Keep fullscreen camera overlay mounted and update frames in-place for smooth live playback.
    if (cam_fullscreen && current == Page::Cameras && active_cam_id[0] && active_cam_mode > 0) {
        if (cam_fs_mounted && cam_fs_img) {
            if (snapshot.camera_snap_rev != cam_fs_last_rev) cam_fs_refresh_frame();
            return;
        }
        lv_obj_clean(root);
        cam_fs_mounted = true;
        const int disp_w = lv_display_get_horizontal_resolution(nullptr);
        const int disp_h = lv_display_get_vertical_resolution(nullptr);
        lv_obj_t *ov = lv_obj_create(root);
        clear_box(ov);
        lv_obj_set_size(ov, disp_w, disp_h);
        lv_obj_set_style_bg_color(ov, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(ov, LV_OPA_COVER, 0);

        cam_fs_img = lv_image_create(ov);
        cam_fs_refresh_frame();
        const uint32_t base_w = cam_fs_dsc.header.w ? cam_fs_dsc.header.w : 480U;
        const uint32_t base_h = cam_fs_dsc.header.h ? cam_fs_dsc.header.h : 270U;
        const uint32_t sx = (static_cast<uint32_t>(disp_w) * 256U) / base_w;
        const uint32_t sy = (static_cast<uint32_t>(disp_h - 104) * 256U) / base_h;
        const uint32_t sc = (sx < sy) ? sx : sy;
        lv_image_set_scale(cam_fs_img, static_cast<uint32_t>(sc));
        lv_obj_align(cam_fs_img, LV_ALIGN_CENTER, 0, 22);

        cam_fs_status = text(ov, "Live WebRTC verbinden...", &ui_font_16, col_muted);
        lv_obj_align(cam_fs_status, LV_ALIGN_CENTER, 0, 22);
        if (cam_fs_dsc.data) lv_obj_add_flag(cam_fs_status, LV_OBJ_FLAG_HIDDEN);

        lv_obj_t *top = row(ov, disp_w - 48, LV_SIZE_CONTENT, 12);
        lv_obj_set_pos(top, 24, 16);
        lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *left = row(top, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 10);
        lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        text(left, cam_fs_name[0] ? cam_fs_name : "Camera", &ui_font_20, col_text);
        if (active_cam_mode == 2) text(left, "LIVE", &ui_font_14, col_accent);

        lv_obj_t *rbtns = row(top, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 10);
        lv_obj_set_style_pad_right(rbtns, 4, 0);
        if (active_cam_mode == 2) {
            lv_obj_t *sb = button(rbtns, "Stop live", [](lv_event_t *) {
                active_cam_mode = 0;
                active_cam_id[0] = '\0';
                cam_fullscreen = false;
                cam_fs_mounted = false;
                cam_fs_img = nullptr;
                cam_fs_status = nullptr;
                render_now();
                last_touch = lv_tick_get();
            }, nullptr, false);
            lv_obj_set_width(sb, LV_SIZE_CONTENT);
            lv_obj_set_style_pad_hor(sb, 16, 0);
        }
        lv_obj_t *cb = button(rbtns, LV_SYMBOL_CLOSE " Sluiten", [](lv_event_t *) {
            cam_fullscreen = false;
            cam_fs_mounted = false;
            cam_fs_img = nullptr;
            cam_fs_status = nullptr;
            render_now();
            last_touch = lv_tick_get();
        }, nullptr, true);
        lv_obj_set_width(cb, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(cb, 16, 0);
        return;
    }
    cam_fs_mounted = false;
    cam_fs_img = nullptr;
    cam_fs_status = nullptr;
    cam_list_obj = nullptr;

    // Keep the OTA overlay mounted and update widgets in-place so LVGL NEVER flashes blue
    // by clearing the MIPI-DSI framebuffer repeatedly during flash erase/write!
    if (snapshot_valid && snapshot.ota_active) {
        if (!ota_overlay_mounted || !ota_bar_obj) {
            lv_obj_clean(root);
            ota_overlay_mounted = true;
            lv_obj_t *ov = lv_obj_create(root);
            clear_box(ov);
            lv_obj_set_size(ov, LV_PCT(100), LV_PCT(100));
            lv_obj_set_style_bg_color(ov, lv_color_hex(0x0B0D11), 0);
            lv_obj_set_style_bg_opa(ov, LV_OPA_COVER, 0);
            lv_obj_set_flex_flow(ov, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(ov, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(ov, 18, 0);

            lv_obj_t *card = column(ov, 540, LV_SIZE_CONTENT, 16);
            style_card(card, true);
            lv_obj_set_style_pad_all(card, 28, 0);
            lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

            char ota_title[64];
            std::snprintf(ota_title, sizeof(ota_title), "Firmware bijwerken (%s)",
                          snapshot.ota_version[0] ? snapshot.ota_version : "OTA");
            text(card, ota_title, &ui_font_24, col_text);
            ota_msg_lbl = text(card, snapshot.ota_message[0] ? snapshot.ota_message : "Bezig met downloaden...",
                               &ui_font_16, col_accent);

            ota_bar_obj = lv_bar_create(card);
            lv_obj_set_size(ota_bar_obj, 460, 14);
            lv_bar_set_range(ota_bar_obj, 0, 100);
            lv_bar_set_value(ota_bar_obj, snapshot.ota_progress > 100 ? 100 : snapshot.ota_progress, LV_ANIM_OFF);
            lv_obj_set_style_radius(ota_bar_obj, 7, LV_PART_MAIN);
            lv_obj_set_style_radius(ota_bar_obj, 7, LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(ota_bar_obj, lv_color_hex(0x202630), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(ota_bar_obj, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_bg_color(ota_bar_obj, lv_color_hex(0x38BDF8), LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(ota_bar_obj, LV_OPA_COVER, LV_PART_INDICATOR);

            char pct_txt[24];
            std::snprintf(pct_txt, sizeof(pct_txt), "%u%%", static_cast<unsigned>(snapshot.ota_progress));
            ota_pct_lbl = text(card, pct_txt, &ui_font_28, col_text);
            text(card, "Schakel de stroom niet uit — scherm herstart automatisch.", &ui_font_14, col_muted);
        }
        return;
    }

    ota_overlay_mounted = false;
    ota_bar_obj = nullptr;
    ota_pct_lbl = nullptr;
    ota_msg_lbl = nullptr;
    lv_obj_clean(root);
    status_label = nullptr;
    first_field = nullptr;
    port_field = nullptr;
    secret_field = nullptr;
    for (size_t i = 0; i < 8; ++i) {
        code_boxes[i] = nullptr;
        code_labels[i] = nullptr;
    }
    wifi_list = nullptr;
    keyboard = nullptr;
    media_search_field = nullptr;

    if (snapshot_valid && snapshot.stage != PanelStage::Ready) {
        wizard();
        return;
    }

    const bool portrait = lv_display_get_horizontal_resolution(nullptr) <
                          lv_display_get_vertical_resolution(nullptr);
    lv_obj_set_flex_flow(root, portrait ? LV_FLEX_FLOW_COLUMN_REVERSE : LV_FLEX_FLOW_ROW);

    lv_obj_t *nav = lv_obj_create(root);
    clear_box(nav);
    lv_obj_set_style_bg_color(nav, lv_color_hex(col_nav), 0);
    lv_obj_set_style_bg_opa(nav, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(nav, 6, 0);
    lv_obj_set_size(nav, portrait ? LV_PCT(100) : 118, portrait ? 88 : LV_PCT(100));
    lv_obj_set_flex_flow(nav, portrait ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(nav, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    const char *icons[] = {LV_SYMBOL_HOME, LV_SYMBOL_DIRECTORY, LV_SYMBOL_CHARGE, LV_SYMBOL_AUDIO,
                           LV_SYMBOL_WARNING, LV_SYMBOL_IMAGE, LV_SYMBOL_CALL, LV_SYMBOL_SETTINGS};
    for (unsigned i = 0; i < 8; ++i) {
        Page page = static_cast<Page>(i + 1);
        const bool is_active = (current == page);
        lv_obj_t *btn = lv_button_create(nav);
        lv_obj_set_size(btn, portrait ? LV_PCT(12) : 104, portrait ? 76 : LV_PCT(11));
        lv_obj_set_style_bg_color(btn, lv_color_hex(is_active ? col_active_bg : col_nav), 0);
        lv_obj_set_style_border_width(btn, is_active ? 1 : 0, 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(col_accent), 0);
        lv_obj_set_style_radius(btn, 10, 0);
        lv_obj_set_style_shadow_width(btn, 0, 0);
        lv_obj_add_event_cb(btn, select_page, LV_EVENT_CLICKED,
                            reinterpret_cast<void *>(static_cast<uintptr_t>(page)));
        lv_obj_t *label = text(btn, icons[i], &ui_font_14, is_active ? col_accent : col_text);
        if (current != Page::Ambient) lv_label_set_text_fmt(label, "%s\n%s", icons[i], page_title(page));
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(label);
    }

    lv_obj_t *body = lv_obj_create(root);
    clear_box(body);
    lv_obj_set_flex_grow(body, 1);
    if (portrait) lv_obj_set_width(body, LV_PCT(100));
    else lv_obj_set_height(body, LV_PCT(100));

    if (current == Page::Ambient) {
        ambient(body, portrait);
        render_media_dialog();
    } else if (current == Page::Home) {
        home(body, portrait);
        render_light_dialog();
        render_media_dialog();
    } else if (current == Page::Rooms) {
        rooms_page(body, portrait);
        render_light_dialog();
        render_media_dialog();
    } else if (current == Page::Energy) {
        energy_page(body, portrait);
    } else if (current == Page::Media) {
        media_page(body, portrait);
        render_media_dialog();
    } else if (current == Page::Alarm) {
        alarm_page(body, portrait);
    } else if (current == Page::Cameras) {
        cameras_page(body, portrait);
    } else {
        placeholder(body);
    }

    // Restore scroll position when refreshing the same page.
    active_body_obj = body;
    if (saved_scroll_y > 0) {
        lv_obj_t *sc = lv_obj_get_child(body, 0);
        if (sc && lv_obj_has_flag(sc, LV_OBJ_FLAG_SCROLLABLE)) {
            lv_obj_update_layout(sc);
            lv_obj_scroll_to_y(sc, saved_scroll_y, LV_ANIM_OFF);
        }
    }
}

/** Poll snapshot updates from the worker task and handle idle return to Ambient. */
void ui_timer(lv_timer_t *) {
    const PanelStage old_stage = snapshot.stage;
    const uint32_t old_revision = snapshot.revision;
    const bool old_ota_active = snapshot.ota_active;
    const uint8_t old_ota_pct = snapshot.ota_progress;
    panel_get_snapshot(snapshot);
    const bool first = !snapshot_valid;
    snapshot_valid = true;

    // Smooth in-place OTA progress updates (no full-screen clear -> zero blue flash!).
    if (snapshot.ota_active) {
        if (!old_ota_active || !ota_overlay_mounted) {
            render();
        } else if (snapshot.ota_progress != old_ota_pct) {
            if (ota_bar_obj) lv_bar_set_value(ota_bar_obj, snapshot.ota_progress > 100 ? 100 : snapshot.ota_progress, LV_ANIM_OFF);
            if (ota_pct_lbl) lv_label_set_text_fmt(ota_pct_lbl, "%u%%", static_cast<unsigned>(snapshot.ota_progress));
            if (ota_msg_lbl && snapshot.ota_message[0]) lv_label_set_text(ota_msg_lbl, snapshot.ota_message);
        }
        return;
    }
    if (old_ota_active && !snapshot.ota_active) {
        render();
        return;
    }

    if (snapshot.stage != PanelStage::Ready) wizard_seen = true;
    if (!first && old_stage != snapshot.stage && snapshot.stage == PanelStage::Ready && wizard_seen) {
        current = Page::Home;
        wizard_seen = false;
        last_touch = lv_tick_get();
    }

    const bool needs_render =
        first || old_stage != snapshot.stage ||
        (old_revision != snapshot.revision &&
         (snapshot.stage == PanelStage::ProfileSelect ||
          (snapshot.stage == PanelStage::Ready &&
           (current == Page::Ambient || current == Page::Home || current == Page::Rooms ||
            current == Page::Energy || current == Page::Media || current == Page::Alarm ||
            current == Page::Cameras || current == Page::More))));

    bool user_scrolling = false;
    if (active_body_obj) {
        lv_obj_t *sc = lv_obj_get_child(active_body_obj, 0);
        if (sc && lv_obj_is_scrolling(sc)) user_scrolling = true;
    }

    if (needs_render) {
        if (slider_dragging || media_search_kb_open || user_scrolling) {
            pending_rerender = true;
        } else {
            pending_rerender = false;
            render();
        }
    } else if (pending_rerender && !slider_dragging && !media_search_kb_open && !user_scrolling) {
        pending_rerender = false;
        render();
    } else if (old_revision != snapshot.revision && snapshot.stage != PanelStage::Ready) {
        if (status_label) lv_label_set_text(status_label, snapshot.message);
        if (snapshot.stage == PanelStage::WifiSetup && wifi_list) populate_wifi_list();
    }

    if (snapshot.stage != PanelStage::Ready) return;
    if (current == Page::Cameras && active_cam_mode == 2 && active_cam_id[0]) {
        const uint32_t now_tick = lv_tick_get();
        // Back off to 2.5s if no frame has arrived in >3s (e.g. Ring HTTP 204), avoiding HA spam.
        const uint32_t interval_ms = (now_tick - cam_last_ok_tick > 3000u) ? 2500u : 350u;
        if (now_tick - last_cam_live_tick >= interval_ms) {
            last_cam_live_tick = now_tick;
            panel_fetch_camera_snap(active_cam_id);
        }
        if (cam_fullscreen && cam_fs_mounted && cam_fs_img && snapshot.camera_snap_rev != cam_fs_last_rev) {
            cam_fs_refresh_frame();
        }
    } else if (current != Page::Cameras && active_cam_mode == 2) {
        active_cam_mode = 0;
        cam_fullscreen = false;
        cam_fs_mounted = false;
        cam_fs_img = nullptr;
        cam_fs_status = nullptr;
    }
    const uint32_t eff_idle_ms =
        (snapshot.idle_timeout_s >= 15 && snapshot.idle_timeout_s <= 600)
            ? static_cast<uint32_t>(snapshot.idle_timeout_s) * 1000u
            : default_idle_ms;
    if (current != Page::Ambient && !dialog_light_id[0] && !cam_fullscreen &&
        active_media_dialog == MediaDialog::None && !media_search_kb_open &&
        idle_expired(lv_tick_get(), last_touch, eff_idle_ms)) {
        current = Page::Ambient;
        if (energy_period_idx > 1) {
            energy_period_idx = 1;
            panel_set_energy_period("day");
        }
        ESP_LOGI("ui", "event=idle_ambient");
        render();
    }
}
} // namespace

void ui_init() {
    snapshot_ptr = static_cast<PanelSnapshot *>(
        heap_caps_calloc(1, sizeof(PanelSnapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!snapshot_ptr) {
        ESP_LOGE("ui", "event=ui_psram_alloc_failed");
        return;
    }
    root = lv_screen_active();
    lv_obj_set_style_bg_color(root, lv_color_hex(col_bg), 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_set_style_pad_gap(root, 0, 0);
    lv_obj_set_scrollable(root, false);
    lv_obj_add_event_cb(root, activity, LV_EVENT_PRESSED, nullptr);
    last_touch = lv_tick_get();
    panel_get_snapshot(snapshot);
    snapshot_valid = true;
    wizard_seen = snapshot.stage != PanelStage::Ready;
    render_now();
    lv_timer_create(ui_timer, 300, nullptr);
    lv_timer_create(flow_anim_timer, 45, nullptr);
}

bool ui_capture_screenshot_jpeg(uint8_t **out_buf, size_t *out_len, int *out_w, int *out_h,
                                char *out_page, size_t page_cap) {
    if (!out_buf || !out_len) return false;
    *out_buf = nullptr;
    *out_len = 0;

    if (!lvgl_display_lock(1000)) return false;
    lv_obj_t *scr = lv_screen_active();
    if (!scr) {
        lvgl_display_unlock();
        return false;
    }
    lv_obj_update_layout(scr);
    const int w = static_cast<int>(lv_obj_get_width(scr));
    const int h = static_cast<int>(lv_obj_get_height(scr));
    if (w <= 0 || h <= 0) {
        lvgl_display_unlock();
        return false;
    }
    if (out_page && page_cap > 0) {
        std::snprintf(out_page, page_cap, "%s", page_title(current));
    }
    const size_t raw_size = static_cast<size_t>(w) * static_cast<size_t>(h) * 2U;
    uint8_t *raw_buf = static_cast<uint8_t *>(heap_caps_malloc(raw_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!raw_buf) {
        lvgl_display_unlock();
        return false;
    }
    lv_draw_buf_t dbuf{};
    lv_draw_buf_init(&dbuf, w, h, LV_COLOR_FORMAT_RGB565, static_cast<uint32_t>(w) * 2U, raw_buf, static_cast<uint32_t>(raw_size));
    const lv_result_t snap_res = lv_snapshot_take_to_draw_buf(scr, LV_COLOR_FORMAT_RGB565, &dbuf);
    lvgl_display_unlock();

    if (snap_res != LV_RESULT_OK) {
        heap_caps_free(raw_buf);
        return false;
    }

    constexpr size_t jpeg_cap = 512U * 1024U;
    uint8_t *jpeg_buf = static_cast<uint8_t *>(heap_caps_malloc(jpeg_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!jpeg_buf) {
        heap_caps_free(raw_buf);
        return false;
    }

    jpeg_enc_config_t cfg = DEFAULT_JPEG_ENC_CONFIG();
    cfg.width = w;
    cfg.height = h;
    cfg.src_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    cfg.subsampling = JPEG_SUBSAMPLE_420;
    cfg.quality = 75;
    cfg.rotate = JPEG_ROTATE_0D;
    cfg.task_enable = false;

    jpeg_enc_handle_t enc = nullptr;
    jpeg_error_t jerr = jpeg_enc_open(&cfg, &enc);
    int jpeg_size = 0;
    if (jerr == JPEG_ERR_OK && enc) {
        jerr = jpeg_enc_process(enc, raw_buf, static_cast<int>(raw_size), jpeg_buf, static_cast<int>(jpeg_cap), &jpeg_size);
        jpeg_enc_close(enc);
    }
    heap_caps_free(raw_buf);

    if (jerr != JPEG_ERR_OK || jpeg_size <= 0) {
        heap_caps_free(jpeg_buf);
        return false;
    }
    *out_buf = jpeg_buf;
    *out_len = static_cast<size_t>(jpeg_size);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    return true;
}
