#pragma once

/** Provisioning record persisted atomically in NVS (encrypted when available). */
struct PanelCredentials {
    char ssid[33];
    char password[65];
    char origin[193];
    char token[97];
    bool verify_tls;
};

/** Initialize persistent storage, preferring encrypted panel_nvs and falling back to standard nvs. */
bool panel_storage_init();
/** Return true if credentials are stored in an encrypted NVS partition. */
bool panel_storage_is_encrypted();
/** Read and validate the persisted credential record. */
bool panel_storage_load(PanelCredentials &out);
/** Atomically commit the current credentials. */
bool panel_storage_save(const PanelCredentials &credentials);
/** Erase the persisted credential record. */
bool panel_storage_clear();
/** Load persisted display rotation angle in degrees (0, 90, 180, or 270). */
int panel_storage_load_rotation();
/** Persist display rotation angle in degrees (0, 90, 180, or 270). */
bool panel_storage_save_rotation(int degrees);
