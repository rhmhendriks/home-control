#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t display_init(void);
esp_err_t display_set_brightness(int percent);
bool lvgl_display_lock(int timeout_ms);
void lvgl_display_unlock();

#ifdef __cplusplus
}
#endif
