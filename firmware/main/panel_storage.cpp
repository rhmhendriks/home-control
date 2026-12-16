#include "panel_storage.h"
#include "panel_protocol.h"

#include "esp_log.h"
#include "esp_partition.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#if defined(CONFIG_NVS_ENCRYPTION) && CONFIG_NVS_ENCRYPTION
#include "nvs_sec_provider.h"
#endif
#include <cstring>

namespace {
constexpr char encrypted_partition[] = "panel_nvs";
constexpr char ns[] = "home_control";
constexpr char key_v2[] = "credentials_v2";
constexpr char key_v1[] = "credentials_v1";
const char *tag = "panel_store";
nvs_handle_t handle;
bool available;
bool encrypted;

/** Try opening a pre-provisioned encrypted NVS partition without burning eFuses. */
bool init_encrypted_partition() {
#if defined(CONFIG_NVS_ENCRYPTION) && CONFIG_NVS_ENCRYPTION
    if (!esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS,
                                  encrypted_partition)) {
        return false;
    }
    const nvs_sec_config_hmac_t config{static_cast<hmac_key_id_t>(CONFIG_HCC_STORAGE_HMAC_KEY)};
    nvs_sec_scheme_t *scheme = nullptr;
    if (nvs_sec_provider_register_hmac(&config, &scheme) != ESP_OK) return false;
    nvs_sec_cfg_t keys{};
    esp_err_t result = nvs_flash_read_security_cfg_v2(scheme, &keys);
    if (result == ESP_OK) result = nvs_flash_secure_init_partition(encrypted_partition, &keys);
    mbedtls_platform_zeroize(&keys, sizeof(keys));
    nvs_sec_provider_deregister(scheme);
    if (result != ESP_OK) return false;
    if (nvs_open_from_partition(encrypted_partition, ns, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    available = true;
    encrypted = true;
    return true;
#else
    (void)encrypted_partition;
    return false;
#endif
}

/** Fall back to the standard factory NVS partition when encrypted NVS is not provisioned. */
bool init_standard_partition() {
    esp_err_t result = nvs_flash_init();
    if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        if (nvs_flash_erase() != ESP_OK) return false;
        result = nvs_flash_init();
    }
    if (result != ESP_OK) return false;
    if (nvs_open(ns, NVS_READWRITE, &handle) != ESP_OK) return false;
    available = true;
    encrypted = false;
    return true;
}
} // namespace

bool panel_storage_init() {
    if (available) return true;
    if (init_encrypted_partition()) {
        ESP_LOGI(tag, "event=storage_ready mode=encrypted partition=%s", encrypted_partition);
        return true;
    }
    if (init_standard_partition()) {
        ESP_LOGW(tag, "event=storage_ready mode=standard_nvs encrypted=false");
        return true;
    }
    ESP_LOGE(tag, "event=storage_init_failed");
    return false;
}

bool panel_storage_is_encrypted() { return encrypted; }

bool panel_storage_load(PanelCredentials &out) {
    if (!available) return false;
    out = {};
    struct LegacyCredentialsV1 {
        char ssid[33];
        char password[65];
        char origin[193];
        char token[97];
    };
    bool loaded = false;
    size_t size = sizeof(out);
    if (nvs_get_blob(handle, key_v2, &out, &size) == ESP_OK && size == sizeof(out)) {
        loaded = true;
    } else {
        LegacyCredentialsV1 legacy{};
        size = sizeof(legacy);
        if (nvs_get_blob(handle, key_v1, &legacy, &size) == ESP_OK && size == sizeof(legacy)) {
            std::memcpy(out.ssid, legacy.ssid, sizeof(out.ssid));
            std::memcpy(out.password, legacy.password, sizeof(out.password));
            std::memcpy(out.origin, legacy.origin, sizeof(out.origin));
            std::memcpy(out.token, legacy.token, sizeof(out.token));
            out.verify_tls = false;
            loaded = true;
        }
        mbedtls_platform_zeroize(&legacy, sizeof(legacy));
    }
    if (loaded &&
        std::memchr(out.ssid, 0, sizeof(out.ssid)) && out.ssid[0] &&
        std::memchr(out.password, 0, sizeof(out.password)) &&
        std::memchr(out.origin, 0, sizeof(out.origin)) &&
        std::memchr(out.token, 0, sizeof(out.token)) &&
        panel_valid_secret(out.token, 22, sizeof(out.token) - 1)) {
        char origin[sizeof(out.origin)];
        if (panel_normalize_origin(out.origin, origin, sizeof(origin)) &&
            std::strcmp(out.origin, origin) == 0) {
            return true;
        }
    }
    mbedtls_platform_zeroize(&out, sizeof(out));
    return false;
}

bool panel_storage_save(const PanelCredentials &credentials) {
    if (!available) return false;
    const esp_err_t result = nvs_set_blob(handle, key_v2, &credentials, sizeof(credentials));
    return result == ESP_OK && nvs_commit(handle) == ESP_OK;
}

bool panel_storage_clear() {
    if (!available) return true;
    const esp_err_t r1 = nvs_erase_key(handle, key_v1);
    const esp_err_t r2 = nvs_erase_key(handle, key_v2);
    const bool ok1 = (r1 == ESP_OK || r1 == ESP_ERR_NVS_NOT_FOUND);
    const bool ok2 = (r2 == ESP_OK || r2 == ESP_ERR_NVS_NOT_FOUND);
    return ok1 && ok2 && nvs_commit(handle) == ESP_OK;
}

int panel_storage_load_rotation() {
    int32_t degrees = CONFIG_DEMO_LCD_ROTATION_DEGREES;
    if (available && nvs_get_i32(handle, "rotation_deg", &degrees) == ESP_OK) {
        if (degrees == 0 || degrees == 90 || degrees == 180 || degrees == 270) {
            return static_cast<int>(degrees);
        }
    }
    return CONFIG_DEMO_LCD_ROTATION_DEGREES;
}

bool panel_storage_save_rotation(int degrees) {
    if (!available) return false;
    if (degrees != 0 && degrees != 90 && degrees != 180 && degrees != 270) return false;
    return nvs_set_i32(handle, "rotation_deg", static_cast<int32_t>(degrees)) == ESP_OK &&
           nvs_commit(handle) == ESP_OK;
}
