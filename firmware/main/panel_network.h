#pragma once

#include "esp_err.h"
#include "panel_service.h"
#include <cstddef>
#include <cstdint>

/** Scan nearby 2.4 GHz Wi-Fi networks, deduplicated and sorted by RSSI. */
esp_err_t panel_wifi_scan(PanelWifiNetwork *out, size_t max_count, size_t &found);
/** Connect the Wi-Fi station via the ESP32-C6 coprocessor using RAM-only driver storage. */
esp_err_t panel_wifi_connect(const char *ssid, const char *password, uint8_t *disconnect_reason = nullptr);
/** Ensure the configured station has an IPv4 lease, reconnecting if needed. */
bool panel_wifi_reconnect();
/** Return true if the station currently holds an IPv4 lease. */
bool panel_wifi_is_connected();
/** Stop the Wi-Fi station and clear link state. */
void panel_wifi_disconnect();
/** Send an HTTP or HTTPS JSON request, returning the HTTP status code or 0 on transport error. */
int panel_http_request(const char *origin, const char *route, const char *payload,
                       const char *token, char *response, size_t capacity,
                       bool verify_tls = false,
                       char *err_detail = nullptr, size_t err_capacity = 0);
/** Fetch a bounded binary payload (e.g. pre-scaled RGB565 cover art) over HTTP/HTTPS. */
int panel_http_get_binary(const char *origin, const char *route, const char *token,
                          uint8_t *out, size_t capacity, size_t &out_len,
                          bool verify_tls = false);
/** Upload a raw binary payload (e.g. JPEG screenshot) via HTTP/HTTPS POST. */
int panel_http_post_binary(const char *origin, const char *route, const char *token,
                           const char *content_type, const uint8_t *data, size_t len,
                           bool verify_tls = false);
