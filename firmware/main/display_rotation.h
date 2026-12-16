#pragma once

#include "esp_lv_adapter.h"
#include "dev_display_lcd.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Set the active rotation angle in degrees (0, 90, 180, 270) before display_init(). */
void demo_display_rotation_set_degrees(int degrees);
/** Return the active rotation angle in degrees. */
int demo_display_rotation_get_degrees(void);
esp_err_t demo_display_rotation_configure(const dev_display_lcd_config_t *lcd,
                                          esp_lv_adapter_display_config_t *config);
esp_err_t demo_display_rotation_attach(lv_display_t *display);
void demo_display_rotation_touch(esp_lv_adapter_touch_config_t *config);
void demo_display_rotation_cleanup(void);

#ifdef __cplusplus
}
#endif
