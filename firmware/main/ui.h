#pragma once
#include <cstddef>
#include <cstdint>
/** Create the offline ambient screen and navigation on the LVGL task. */
void ui_init();
/** Capture the current LVGL screen into a PSRAM-allocated JPEG buffer (caller frees via heap_caps_free). */
bool ui_capture_screenshot_jpeg(uint8_t **out_buf, size_t *out_len, int *out_w, int *out_h,
                                char *out_page, size_t page_cap);
