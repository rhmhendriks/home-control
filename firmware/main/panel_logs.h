#pragma once

#include <cstddef>

/** Install the PSRAM log ring buffer hook (preserves normal serial logging). */
void panel_logs_init();

/** Return a short human-readable boot/reset reason string. */
const char *panel_logs_reset_reason();

/** Copy the latest captured log lines into dst (null-terminated). Returns bytes written. */
size_t panel_logs_copy(char *dst, size_t cap);
