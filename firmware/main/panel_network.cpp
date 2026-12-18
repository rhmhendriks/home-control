#include "panel_network.h"
#include "panel_ota.h"

#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "mbedtls/platform_util.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <vector>

namespace {
constexpr EventBits_t has_ip = BIT0;
constexpr EventBits_t sta_started = BIT1;
constexpr EventBits_t sta_disconnected = BIT2;
const char *tag = "panel_net";
EventGroupHandle_t station_events;
esp_netif_t *station;
bool wifi_initialized;
bool wifi_started;
bool time_started;
volatile uint8_t last_reason;

/** Track station lifecycle, DHCP leases, and disconnect reason codes. */
void station_event(void *, esp_event_base_t base, int32_t id, void *event_data) {
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto *got = static_cast<ip_event_got_ip_t *>(event_data);
        xEventGroupClearBits(station_events, sta_disconnected);
        xEventGroupSetBits(station_events, has_ip);
        if (got) {
            ESP_LOGI(tag, "event=wifi_got_ip ip=" IPSTR, IP2STR(&got->ip_info.ip));
        } else {
            ESP_LOGI(tag, "event=wifi_got_ip");
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        xEventGroupSetBits(station_events, sta_started);
        ESP_LOGI(tag, "event=wifi_sta_started");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const auto *disc = static_cast<wifi_event_sta_disconnected_t *>(event_data);
        last_reason = disc ? disc->reason : 0;
        xEventGroupClearBits(station_events, has_ip);
        xEventGroupSetBits(station_events, sta_disconnected);
        ESP_LOGW(tag, "event=wifi_disconnected reason=%u", static_cast<unsigned>(last_reason));
    }
}

/** Initialize shared TCP/IP and Wi-Fi Remote (ESP32-C6) infrastructure and start STA once. */
esp_err_t ensure_wifi_started() {
    if (!station) {
        esp_err_t result = esp_netif_init();
        if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) return result;
        result = esp_event_loop_create_default();
        if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) return result;
        if (!station_events) station_events = xEventGroupCreate();
        if (!station_events) return ESP_ERR_NO_MEM;
        station = esp_netif_create_default_wifi_sta();
        if (!station) return ESP_ERR_NO_MEM;
        result = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, station_event, nullptr);
        if (result != ESP_OK) return result;
        result = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_START, station_event, nullptr);
        if (result != ESP_OK) return result;
        result = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, station_event, nullptr);
        if (result != ESP_OK) return result;
    }
    if (!wifi_initialized) {
        wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
        config.nvs_enable = 0;
        esp_err_t result = esp_wifi_init(&config);
        if (result != ESP_OK) {
            ESP_LOGE(tag, "event=wifi_init_failed error=%s", esp_err_to_name(result));
            return result;
        }
        result = esp_wifi_set_storage(WIFI_STORAGE_RAM);
        if (result == ESP_OK) result = esp_wifi_set_mode(WIFI_MODE_STA);
        if (result != ESP_OK) {
            ESP_LOGE(tag, "event=wifi_mode_failed error=%s", esp_err_to_name(result));
            esp_wifi_deinit();
            return result;
        }
        wifi_initialized = true;
        ESP_LOGI(tag, "event=wifi_initialized");
    }
    if (!wifi_started) {
        xEventGroupClearBits(station_events, sta_started | has_ip | sta_disconnected);
        const esp_err_t result = esp_wifi_start();
        if (result != ESP_OK) {
            ESP_LOGE(tag, "event=wifi_start_failed error=%s", esp_err_to_name(result));
            return result;
        }
        wifi_started = true;
        xEventGroupWaitBits(station_events, sta_started, pdFALSE, pdTRUE, pdMS_TO_TICKS(3000));
    }
    return ESP_OK;
}

/** Synchronize wall-clock time via SNTP when TLS certificate verification is enabled. */
bool network_time() {
    if (!time_started) {
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        if (esp_netif_sntp_init(&config) != ESP_OK) return false;
        time_started = true;
    }
    constexpr time_t earliest_valid = 1735689600; // 2025-01-01 UTC
    return std::time(nullptr) >= earliest_valid ||
           (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(7000)) == ESP_OK &&
            std::time(nullptr) >= earliest_valid);
}
} // namespace

esp_err_t panel_wifi_scan(PanelWifiNetwork *out, size_t max_count, size_t &found) {
    found = 0;
    if (!out || max_count == 0) return ESP_ERR_INVALID_ARG;

    esp_err_t result = ensure_wifi_started();
    if (result != ESP_OK) return result;

    // Stop any pending reconnect attempt before starting an active scan.
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(100));

    wifi_scan_config_t scan_cfg{};
    scan_cfg.show_hidden = false;
    scan_cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    result = esp_wifi_scan_start(&scan_cfg, true);
    if (result != ESP_OK) {
        ESP_LOGE(tag, "event=wifi_scan_failed error=%s", esp_err_to_name(result));
        return result;
    }

    uint16_t ap_count = 0;
    result = esp_wifi_scan_get_ap_num(&ap_count);
    if (result != ESP_OK) return result;
    if (ap_count == 0) {
        ESP_LOGW(tag, "event=wifi_scan_empty");
        return ESP_OK;
    }

    const uint16_t fetch_count = std::min<uint16_t>(ap_count, 32);
    std::vector<wifi_ap_record_t> records(fetch_count);
    uint16_t fetched = fetch_count;
    result = esp_wifi_scan_get_ap_records(&fetched, records.data());
    if (result != ESP_OK) return result;

    // Sort strongest RSSI first and deduplicate by SSID.
    std::sort(records.begin(), records.begin() + fetched,
              [](const wifi_ap_record_t &a, const wifi_ap_record_t &b) { return a.rssi > b.rssi; });

    for (uint16_t i = 0; i < fetched && found < max_count; ++i) {
        const auto &ap = records[i];
        char ssid[33]{};
        const size_t len = strnlen(reinterpret_cast<const char *>(ap.ssid), 32);
        if (len == 0) continue;
        std::memcpy(ssid, ap.ssid, len);
        ssid[len] = '\0';

        bool duplicate = false;
        for (size_t j = 0; j < found; ++j) {
            if (std::strcmp(out[j].ssid, ssid) == 0) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;

        std::strcpy(out[found].ssid, ssid);
        out[found].rssi = ap.rssi;
        out[found].open = (ap.authmode == WIFI_AUTH_OPEN);
        ++found;
    }

    ESP_LOGI(tag, "event=wifi_scan_done raw=%u unique=%zu", static_cast<unsigned>(fetched), found);
    return ESP_OK;
}

esp_err_t panel_wifi_connect(const char *ssid, const char *password, uint8_t *disconnect_reason) {
    if (disconnect_reason) *disconnect_reason = 0;
    if (!ssid || !ssid[0] || !password) return ESP_ERR_INVALID_ARG;
    const size_t ssid_len = std::strlen(ssid);
    const size_t pass_len = std::strlen(password);
    if (ssid_len >= sizeof(wifi_sta_config_t::ssid) || pass_len >= sizeof(wifi_sta_config_t::password)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t result = ensure_wifi_started();
    if (result != ESP_OK) return result;

    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(150));

    wifi_config_t config{};
    std::memcpy(config.sta.ssid, ssid, ssid_len);
    if (pass_len > 0) {
        std::memcpy(config.sta.password, password, pass_len);
        config.sta.threshold.authmode = WIFI_AUTH_WPA_PSK;
        config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    } else {
        config.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }
    config.sta.pmf_cfg.capable = true;
    config.sta.pmf_cfg.required = false;

    result = esp_wifi_set_config(WIFI_IF_STA, &config);
    mbedtls_platform_zeroize(&config, sizeof(config));
    if (result != ESP_OK) {
        ESP_LOGE(tag, "event=wifi_set_config_failed error=%s", esp_err_to_name(result));
        return result;
    }

    last_reason = 0;
    xEventGroupClearBits(station_events, has_ip | sta_disconnected);
    result = esp_wifi_connect();
    if (result != ESP_OK) {
        ESP_LOGE(tag, "event=wifi_connect_call_failed error=%s", esp_err_to_name(result));
        return result;
    }

    // Wait up to 15s for DHCP IP, retrying once if an early transient disconnect occurs.
    const int64_t deadline = esp_timer_get_time() + 15000000;
    int retries = 0;
    while (esp_timer_get_time() < deadline) {
        const EventBits_t bits = xEventGroupWaitBits(
            station_events, has_ip | sta_disconnected, pdFALSE, pdFALSE, pdMS_TO_TICKS(1000));
        if (bits & has_ip) {
            return ESP_OK;
        }
        if (bits & sta_disconnected) {
            const uint8_t reason = last_reason;
            if (disconnect_reason) *disconnect_reason = reason;
            // Fail fast on clear credential/not-found errors instead of waiting 15s.
            if (reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                reason == WIFI_REASON_HANDSHAKE_TIMEOUT || reason == WIFI_REASON_NO_AP_FOUND ||
                reason == WIFI_REASON_MIC_FAILURE || reason == WIFI_REASON_INVALID_PMKID) {
                return ESP_FAIL;
            }
            if (++retries <= 1) {
                xEventGroupClearBits(station_events, sta_disconnected);
                esp_wifi_connect();
            } else {
                return ESP_FAIL;
            }
        }
    }
    if (disconnect_reason) *disconnect_reason = last_reason;
    return ESP_ERR_TIMEOUT;
}

bool panel_wifi_reconnect() {
    if (!wifi_started || !station_events) return false;
    if (xEventGroupGetBits(station_events) & has_ip) return true;
    xEventGroupClearBits(station_events, sta_disconnected);
    const esp_err_t result = esp_wifi_connect();
    if (result != ESP_OK && result != ESP_ERR_WIFI_STATE) return false;
    return (xEventGroupWaitBits(station_events, has_ip, pdFALSE, pdTRUE, pdMS_TO_TICKS(10000)) & has_ip) != 0;
}

bool panel_wifi_is_connected() {
    return wifi_started && station_events && (xEventGroupGetBits(station_events) & has_ip) != 0;
}

void panel_wifi_disconnect() {
    if (wifi_started) {
        esp_wifi_disconnect();
    }
    if (station_events) xEventGroupClearBits(station_events, has_ip | sta_disconnected);
}

int panel_http_request(const char *origin, const char *route, const char *payload,
                       const char *token, char *response, size_t capacity,
                       bool verify_tls,
                       char *err_detail, size_t err_capacity) {
    auto set_err = [&](const char *msg) {
        if (err_detail && err_capacity > 0) {
            std::snprintf(err_detail, err_capacity, "%s", msg ? msg : "");
        }
    };
    set_err("");

    if (!origin || !route || !response || capacity < 2) {
        set_err("ongeldige parameters");
        return 0;
    }

    const bool is_https = (std::strncmp(origin, "https://", 8) == 0);
    if (is_https && verify_tls && !network_time()) {
        ESP_LOGW(tag, "event=time_sync_failed");
        set_err("SNTP tijdsynchronisatie mislukt voor HTTPS verify");
        return 0;
    }

    char url[384];
    if (std::snprintf(url, sizeof(url), "%s%s", origin, route) >= static_cast<int>(sizeof(url))) {
        set_err("URL te lang");
        return 0;
    }

    esp_http_client_config_t config{};
    config.url = url;
    config.method = payload ? HTTP_METHOD_POST : HTTP_METHOD_GET;
    if (is_https && verify_tls) {
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.skip_cert_common_name_check = false;
    } else {
        config.skip_cert_common_name_check = true;
    }
    config.buffer_size = 4096;
    config.buffer_size_tx = 2048;
    config.disable_auto_redirect = true;
    config.max_authorization_retries = -1;
    config.timeout_ms = 12000;

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        set_err("HTTP-client init mislukt");
        return 0;
    }

    int status = 0;
    do {
        if (esp_http_client_set_header(client, "Accept", "application/json") != ESP_OK) {
            set_err("header-fout");
            break;
        }
        if (payload && esp_http_client_set_header(client, "Content-Type", "application/json") != ESP_OK) {
            set_err("header-fout");
            break;
        }
        if (token && esp_http_client_set_header(client, "X-Home-Control-Token", token) != ESP_OK) {
            set_err("header-fout");
            break;
        }
        esp_http_client_set_header(client, "X-HCC-Firmware", PANEL_FW_VERSION);

        const int length = payload ? static_cast<int>(std::strlen(payload)) : 0;
        const esp_err_t open_err = esp_http_client_open(client, length);
        if (open_err != ESP_OK) {
            ESP_LOGW(tag, "event=http_open_failed url=%s err=%s", url, esp_err_to_name(open_err));
            if (std::strstr(origin, ".local") != nullptr) {
                set_err("kan .local niet vinden; gebruik het IP-adres (bijv. http://192.168.x.x:8123)");
            } else {
                char msg[96];
                std::snprintf(msg, sizeof(msg), "verbinding mislukt (%s)", esp_err_to_name(open_err));
                set_err(msg);
            }
            break;
        }

        int sent = 0;
        while (sent < length) {
            const int count = esp_http_client_write(client, payload + sent, length - sent);
            if (count <= 0) break;
            sent += count;
        }
        if (sent != length) {
            ESP_LOGW(tag, "event=http_write_failed sent=%d expected=%d", sent, length);
            set_err("versturen mislukt");
            break;
        }

        const int64_t declared = esp_http_client_fetch_headers(client);
        if (declared < 0 && !esp_http_client_is_chunked_response(client)) {
            ESP_LOGW(tag, "event=http_fetch_headers_failed declared=%lld", static_cast<long long>(declared));
            set_err("geen geldig HTTP-antwoord (headers)");
            break;
        }

        status = esp_http_client_get_status_code(client);
        if (status != 200) {
            ESP_LOGW(tag, "event=http_non_200 url=%s status=%d", url, status);
            // Read short error JSON body (if any) so caller can surface helpful HA messages (e.g. HTTP 400).
            if (status >= 400 && status < 600) {
                const int err_read = esp_http_client_read(client, response, capacity - 1);
                if (err_read > 0) response[err_read] = '\0';
                else response[0] = '\0';
            }
            if (status >= 300 && status < 400) {
                set_err("server stuurt door (3xx); probeer https://");
            } else if (status == 404) {
                set_err("HTTP 404: endpoint niet gevonden (HA herstart na installatie?)");
            } else {
                char msg[64];
                std::snprintf(msg, sizeof(msg), "HTTP %d", status);
                set_err(msg);
            }
            break;
        }

        status = 0;
        if (declared >= static_cast<int64_t>(capacity)) {
            ESP_LOGW(tag, "event=http_response_too_large bytes=%lld", static_cast<long long>(declared));
            set_err("antwoord te groot");
            break;
        }

        size_t used = 0;
        bool read_error = false;
        const int64_t deadline = esp_timer_get_time() + 10000000;
        while (used < capacity - 1 && esp_timer_get_time() < deadline) {
            const int count = esp_http_client_read(client, response + used, capacity - 1 - used);
            if (count < 0) {
                read_error = true;
                break;
            }
            if (count == 0) break;
            used += static_cast<size_t>(count);
        }

        const bool complete = esp_http_client_is_complete_data_received(client) ||
                              (declared > 0 && static_cast<int64_t>(used) == declared);
        if (!read_error && used > 0 && !std::memchr(response, '\0', used) && complete) {
            response[used] = '\0';
            status = 200;
        } else {
            ESP_LOGW(tag, "event=http_read_incomplete used=%zu declared=%lld read_err=%d complete=%d",
                     used, static_cast<long long>(declared), read_error ? 1 : 0, complete ? 1 : 0);
            set_err("onvolledig antwoord ontvangen");
        }
    } while (false);

    esp_http_client_cleanup(client);
    return status;
}

int panel_http_get_binary(const char *origin, const char *route, const char *token,
                          uint8_t *out, size_t capacity, size_t &out_len,
                          bool verify_tls) {
    out_len = 0;
    if (!origin || !route || !out || capacity == 0) return 0;

    const bool is_https = (std::strncmp(origin, "https://", 8) == 0);
    if (is_https && verify_tls && !network_time()) return 0;

    char url[256];
    if (std::snprintf(url, sizeof(url), "%s%s", origin, route) >= static_cast<int>(sizeof(url))) return 0;

    esp_http_client_config_t config{};
    config.url = url;
    config.method = HTTP_METHOD_GET;
    if (is_https && verify_tls) {
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.skip_cert_common_name_check = false;
    } else {
        config.skip_cert_common_name_check = true;
    }
    config.buffer_size = 2048;
    config.buffer_size_tx = 1024;
    config.disable_auto_redirect = true;
    config.timeout_ms = 6000;

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return 0;

    int status = 0;
    do {
        if (token && esp_http_client_set_header(client, "X-Home-Control-Token", token) != ESP_OK) break;
        if (esp_http_client_open(client, 0) != ESP_OK) break;
        const int64_t declared = esp_http_client_fetch_headers(client);
        if (declared < 0 && !esp_http_client_is_chunked_response(client)) break;
        status = esp_http_client_get_status_code(client);
        if (status != 200) break;
        if (declared > static_cast<int64_t>(capacity)) {
            status = 0;
            break;
        }
        size_t used = 0;
        const int64_t deadline = esp_timer_get_time() + 6000000;
        while (used < capacity && esp_timer_get_time() < deadline) {
            const int n = esp_http_client_read(client, reinterpret_cast<char *>(out + used), capacity - used);
            if (n < 0) {
                status = 0;
                break;
            }
            if (n == 0) break;
            used += static_cast<size_t>(n);
        }
        if (status == 200) out_len = used;
    } while (false);

    esp_http_client_cleanup(client);
    return status;
}

int panel_http_post_binary(const char *origin, const char *route, const char *token,
                           const char *content_type, const uint8_t *data, size_t len,
                           bool verify_tls) {
    if (!origin || !route || !data || len == 0) return 0;

    const bool is_https = (std::strncmp(origin, "https://", 8) == 0);
    if (is_https && verify_tls && !network_time()) return 0;

    char url[256];
    if (std::snprintf(url, sizeof(url), "%s%s", origin, route) >= static_cast<int>(sizeof(url))) return 0;

    esp_http_client_config_t config{};
    config.url = url;
    config.method = HTTP_METHOD_POST;
    if (is_https && verify_tls) {
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.skip_cert_common_name_check = false;
    } else {
        config.skip_cert_common_name_check = true;
    }
    config.buffer_size = 1024;
    config.buffer_size_tx = 4096;
    config.disable_auto_redirect = true;
    config.timeout_ms = 12000;

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return 0;

    int status = 0;
    do {
        if (content_type && esp_http_client_set_header(client, "Content-Type", content_type) != ESP_OK) break;
        if (token && esp_http_client_set_header(client, "X-Home-Control-Token", token) != ESP_OK) break;
        esp_http_client_set_header(client, "X-HCC-Firmware", PANEL_FW_VERSION);
        if (esp_http_client_open(client, static_cast<int>(len)) != ESP_OK) break;
        size_t sent = 0;
        while (sent < len) {
            const size_t chunk = (len - sent > 4096) ? 4096 : (len - sent);
            const int n = esp_http_client_write(client, reinterpret_cast<const char *>(data + sent), static_cast<int>(chunk));
            if (n <= 0) break;
            sent += static_cast<size_t>(n);
        }
        if (sent != len) break;
        const int64_t declared = esp_http_client_fetch_headers(client);
        if (declared < 0 && !esp_http_client_is_chunked_response(client)) break;
        status = esp_http_client_get_status_code(client);
    } while (false);

    esp_http_client_cleanup(client);
    return status;
}
