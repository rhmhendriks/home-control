#include "display.h"
#include "display_rotation.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "panel_logs.h"
#include "panel_service.h"
#include "panel_storage.h"
#include "ui.h"

/** Initialize storage/rotation, display, background worker, and LVGL UI. */
extern "C" void app_main(void) {
    panel_logs_init();
    panel_storage_init();
    const int rotation = panel_storage_load_rotation();
    demo_display_rotation_set_degrees(rotation);
    ESP_LOGI("home_control", "event=boot_rotation degrees=%d reset=%s", rotation, panel_logs_reset_reason());

    const esp_err_t result = display_init();
    if (result != ESP_OK) {
        ESP_LOGE("home_control", "event=display_init_failed error=%s", esp_err_to_name(result));
        return;
    }
    if (!panel_service_start()) {
        ESP_LOGE("home_control", "event=panel_service_start_failed");
    }
    if (!lvgl_display_lock(1000)) {
        ESP_LOGE("home_control", "event=ui_lock_failed");
        return;
    }
    ui_init();
    lvgl_display_unlock();
    ESP_LOGI("home_control",
             "event=ui_ready rotation=%d internal_free=%zu internal_largest=%zu "
             "psram_total=%zu psram_free=%zu",
             rotation,
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             heap_caps_get_total_size(MALLOC_CAP_SPIRAM),
             heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}
