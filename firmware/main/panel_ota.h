#pragma once

#include <cstddef>
#include <cstdint>

/** Canonical semantic firmware version reported to Home Assistant and checked against GitHub Releases. */
constexpr const char *PANEL_FW_VERSION = "v0.5.3";

/** Progress callback invoked during streaming OTA download & verification. */
using PanelOtaProgressFn = void (*)(const char *status, uint8_t progress_pct, const char *message);

/** Return true if the currently booted OTA partition is awaiting post-boot health confirmation. */
bool panel_ota_is_pending_verify();

/** Confirm that the new firmware booted, initialized display/Wi-Fi, and reached HA; cancels rollback. */
void panel_ota_confirm_valid_boot();

/** Immediately mark a pending-verify OTA image invalid and reboot back into the previous working slot. */
void panel_ota_rollback_now();

/**
 * Stream a firmware binary over LAN from Home Assistant into the inactive OTA partition,
 * verify its SHA-256 digest and ESP32-P4 image integrity, and set it as the next boot partition.
 * Returns true when ready to reboot into the new slot.
 */
bool panel_ota_perform(const char *origin,
                       const char *path,
                       const char *token,
                       bool verify_tls,
                       const char *expected_sha256,
                       size_t expected_size,
                       PanelOtaProgressFn progress_cb,
                       char *err_out,
                       size_t err_cap);
