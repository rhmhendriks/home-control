#include <string.h>
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_board_device.h"
#include "esp_board_manager.h"
#include "esp_board_manager_includes.h"
#include "esp_board_periph.h"
#include "dev_ledc_ctrl.h"
#include "periph_ledc.h"
#include "esp_lv_adapter.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if CONFIG_GUITION_TOUCH_RESISTIVE
#include "guition_touch.h"
#endif
#include "display.h"
#include "display_rotation.h"
#include "display_buffers.h"
#include "display_color.h"
#include "display_perf.h"

static const char *TAG = "Display";
static lv_display_t *s_disp;
static lv_indev_t *s_touch_indev;

#if CONFIG_ESP_BOARD_JC8012P4A1
/** Wake GSL3680 before Board Manager's I2C address probe, including after a warm reset. */
static esp_err_t prepare_jc8012_touch(const char *name)
{
    dev_lcd_touch_config_t *touch = NULL;
    esp_err_t result = esp_board_manager_get_device_config(name, (void **)&touch);
    if (result != ESP_OK) return result;
    if (!touch || touch->touch_config.rst_gpio_num == GPIO_NUM_NC) {
        return ESP_ERR_INVALID_STATE;
    }

    dev_lcd_touch_config_t config = *touch;
    config.sub_cfg.i2c.io_i2c_config.scl_speed_hz = 400000; // Guition's factory rate
    result = esp_board_device_override_config(name, &config, sizeof(config));
    if (result != ESP_OK) return result;

    const gpio_num_t reset = config.touch_config.rst_gpio_num;
    const gpio_config_t output = {
        .pin_bit_mask = 1ULL << reset,
        .mode = GPIO_MODE_OUTPUT,
    };
    result = gpio_config(&output);
    if (result != ESP_OK) return result;
    result = gpio_set_level(reset, config.touch_config.levels.reset);
    if (result != ESP_OK) return result;
    vTaskDelay(pdMS_TO_TICKS(20));
    result = gpio_set_level(reset, !config.touch_config.levels.reset);
    if (result == ESP_OK) vTaskDelay(pdMS_TO_TICKS(50));
    return result;
}
#endif

esp_err_t display_init(void)
{
    if (s_disp) {
        return ESP_ERR_INVALID_STATE;
    }
    bool lcd_ready = false, touch_ready = false, brightness_ready = false;
    bool adapter_ready = false;
#if CONFIG_GUITION_TOUCH_RESISTIVE
    const char *touch_name = "lcd_touch_resistive";
#elif CONFIG_GUITION_TOUCH_NONE
    const char *touch_name = NULL;
#else
    const char *touch_name = "lcd_touch";
#endif
    dev_display_lcd_handles_t *lcd = NULL;
    dev_display_lcd_config_t *lcd_cfg = NULL;
    esp_lcd_touch_handle_t touch = NULL;
    esp_err_t ret = demo_display_color_configure();
    if (ret != ESP_OK) {
        return ret;
    }
    ret = esp_board_manager_init_device_by_name("display_lcd");
    if (ret != ESP_OK) {
        return ret;
    }
    lcd_ready = true;
    ret = esp_board_manager_get_device_handle("display_lcd", (void **)&lcd);
    if (ret != ESP_OK || !lcd || !lcd->panel_handle) {
        if (ret == ESP_OK) ret = ESP_ERR_INVALID_STATE;
        goto fail;
    }
    ret = esp_board_manager_get_device_config("display_lcd", (void **)&lcd_cfg);
    if (ret != ESP_OK || !lcd_cfg) {
        if (ret == ESP_OK) ret = ESP_ERR_INVALID_STATE;
        goto fail;
    }

    if (touch_name && esp_board_manager_check_name(touch_name)) {
#if CONFIG_ESP_BOARD_JC8012P4A1
        ret = prepare_jc8012_touch(touch_name);
#else
        ret = ESP_OK;
#endif
        if (ret == ESP_OK) ret = esp_board_manager_init_device_by_name(touch_name);
        if (ret == ESP_OK) {
            touch_ready = true;
#if CONFIG_ESP_BOARD_DEV_LCD_TOUCH_SUPPORT
            dev_lcd_touch_handles_t *device = NULL;
            ret = esp_board_manager_get_device_handle(touch_name, (void **)&device);
            if (ret == ESP_OK && device) touch = device->touch_handle;
#endif
        }
        if (!touch) {
            ESP_LOGW(TAG, "event=touch_unavailable error=%s", esp_err_to_name(ret));
        }
    }

    esp_lv_adapter_display_config_t display_config;
    if (strcmp(lcd_cfg->sub_type, ESP_BOARD_DEVICE_LCD_SUB_TYPE_DSI) == 0) {
        display_config = ESP_LV_ADAPTER_DISPLAY_MIPI_DEFAULT_CONFIG(
            lcd->panel_handle, lcd->io_handle, lcd_cfg->lcd_width, lcd_cfg->lcd_height, ESP_LV_ADAPTER_ROTATE_0);
    } else if (strcmp(lcd_cfg->sub_type, ESP_BOARD_DEVICE_LCD_SUB_TYPE_SPI) == 0) {
#if CONFIG_SPIRAM
        if (strcmp(lcd_cfg->chip, "axs15231b") == 0) {
            // AXS QSPI video mode cannot address dirty rectangles. Submit one
            // complete frame; IDF splits this transfer while keeping CS active.
            display_config = ESP_LV_ADAPTER_DISPLAY_SPI_WITH_PSRAM_TE_HIGH_PERFORMANCE_CONFIG(
                lcd->panel_handle, lcd->io_handle, lcd_cfg->lcd_width, lcd_cfg->lcd_height,
                CONFIG_DEMO_LCD_ROTATION_DEGREES, 38, 40000000, 4, 16);
            // ASYNC_FULL rotates into a persistent full-frame staging buffer.
            // Disable adapter row submissions: each would restart AXS RAMWR.
            display_config.te_sync.bounce_buffer_enabled = false;
            display_config.te_sync.bounce_buffer_rows = 0;
            display_config.te_sync.time_tvdl_ms = 13;
            display_config.te_sync.time_tvdh_ms = 3;
            display_config.te_sync.intr_type = GPIO_INTR_NEGEDGE;
        } else {
            display_config = ESP_LV_ADAPTER_DISPLAY_SPI_WITH_PSRAM_DEFAULT_CONFIG(
                lcd->panel_handle, lcd->io_handle, lcd_cfg->lcd_width, lcd_cfg->lcd_height, ESP_LV_ADAPTER_ROTATE_0);
        }
#else
        // Draw-buffer tuning is applied after selecting the display interface.
        display_config = ESP_LV_ADAPTER_DISPLAY_SPI_WITHOUT_PSRAM_DEFAULT_CONFIG(
            lcd->panel_handle, lcd->io_handle, lcd_cfg->lcd_width, lcd_cfg->lcd_height, ESP_LV_ADAPTER_ROTATE_0);
#endif
    } else if (strncmp(lcd_cfg->sub_type, ESP_BOARD_DEVICE_LCD_SUB_TYPE_RGB, 3) == 0) {
        display_config = ESP_LV_ADAPTER_DISPLAY_RGB_DEFAULT_CONFIG(
            lcd->panel_handle, lcd->io_handle, lcd_cfg->lcd_width, lcd_cfg->lcd_height, ESP_LV_ADAPTER_ROTATE_0);
        // S3 board configs allocate two panel frame buffers, matching Arduino.
#if CONFIG_IDF_TARGET_ESP32S3
        display_config.tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_DIRECT;
#endif
        display_config.profile.use_psram = true;
        display_config.profile.buffer_height = lcd_cfg->lcd_height;
    } else {
        ret = ESP_ERR_NOT_SUPPORTED;
        goto fail;
    }

    ret = demo_display_rotation_configure(lcd_cfg, &display_config);
    if (ret != ESP_OK) goto fail;
    ret = demo_display_buffers_configure(lcd_cfg, &display_config);
    if (ret != ESP_OK) goto fail;

    esp_lv_adapter_config_t adapter_config = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter_config.stack_in_psram = false;
    ret = esp_lv_adapter_init(&adapter_config);
    if (ret != ESP_OK) goto fail;
    adapter_ready = true;
    s_disp = esp_lv_adapter_register_display(&display_config);
    if (!s_disp) {
        ESP_LOGE(TAG, "Display registration failed; free internal=%zu, largest internal block=%zu, free PSRAM=%zu",
                 heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                 heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                 heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        ret = ESP_ERR_NO_MEM;
        goto fail;
    }
    if (strcmp(lcd_cfg->sub_type, ESP_BOARD_DEVICE_LCD_SUB_TYPE_DSI) == 0 &&
        display_config.profile.rotation != ESP_LV_ADAPTER_ROTATE_0) {
        const bool partial = display_config.tear_avoid_mode == ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_PARTIAL ||
                             display_config.tear_avoid_mode == ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL;
        const size_t draw_bytes = (size_t)lcd_cfg->lcd_width * (LV_COLOR_DEPTH / 8) *
                                  (partial ? display_config.profile.buffer_height : lcd_cfg->lcd_height);
        ESP_LOGI(TAG, "MIPI depth=%d, rotation=%d, mode=%d, sw_draw_units=%d, draw=%zu bytes (%s), free internal=%zu, free PSRAM=%zu",
                 LV_COLOR_DEPTH, display_config.profile.rotation, display_config.tear_avoid_mode,
                 LV_DRAW_SW_DRAW_UNIT_CNT, draw_bytes,
                 partial ? "internal strip" : "PSRAM panel frame",
                 heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                 heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
#if CONFIG_IDF_TARGET_ESP32P4
        ESP_LOGI(TAG, "P4 L2 cache=%u KiB, line=%u bytes",
                 (unsigned)(CONFIG_CACHE_L2_CACHE_SIZE / 1024),
                 (unsigned)CONFIG_CACHE_L2_CACHE_LINE_SIZE);
#endif
    }
    ret = demo_display_rotation_attach(s_disp);
    if (ret != ESP_OK) goto fail;
    ret = demo_display_perf_attach(s_disp);
    if (ret != ESP_OK) goto fail;
    if (touch) {
        esp_lv_adapter_touch_config_t touch_config = {
            .disp = s_disp, .handle = touch, .scale = { .x = 1.0f, .y = 1.0f },
            .multi_touch = {
                .mode = CONFIG_DEMO_TOUCH_POINTERS == 1 ? ESP_LV_ADAPTER_TOUCH_MODE_SINGLE : ESP_LV_ADAPTER_TOUCH_MODE_MULTI_CONTROL,
                .pointers = CONFIG_DEMO_TOUCH_POINTERS,
            },
        };
        demo_display_rotation_touch(&touch_config);
        s_touch_indev = esp_lv_adapter_register_touch(&touch_config);
        if (!s_touch_indev) {
            ret = ESP_ERR_NO_MEM;
            goto fail;
        }
    }
    ret = esp_lv_adapter_start();
    if (ret != ESP_OK) goto fail;
    if (esp_board_manager_check_name("lcd_brightness")) {
        ret = esp_board_manager_init_device_by_name("lcd_brightness");
        if (ret != ESP_OK) goto fail;
        brightness_ready = true;
    }
    ESP_LOGI(TAG, "event=display_registered width=%d height=%d touch=%s",
             (int)lv_display_get_horizontal_resolution(s_disp),
             (int)lv_display_get_vertical_resolution(s_disp),
             s_touch_indev ? "ready" : "unavailable");
    return ESP_OK;

fail:
    ESP_LOGE(TAG, "Display initialization failed: %s", esp_err_to_name(ret));
    // Keep hardware alive if the adapter cannot release outstanding transfers.
    if (adapter_ready) {
        esp_err_t cleanup = esp_lv_adapter_deinit();
        if (cleanup != ESP_OK) {
            ESP_LOGE(TAG, "Adapter cleanup failed: %s", esp_err_to_name(cleanup));
            return ret;
        }
    }
    s_disp = NULL;
    s_touch_indev = NULL;
    demo_display_rotation_cleanup();
#if CONFIG_GUITION_TOUCH_RESISTIVE
    esp_err_t pending_cleanup = guition_touch_bmgr_recover();
    if (pending_cleanup != ESP_OK) {
        ESP_LOGE(TAG, "Pending touch cleanup failed: %s", esp_err_to_name(pending_cleanup));
    }
#endif
    const char *names[] = {"lcd_brightness", touch_name, "display_lcd"};
    const bool ready[] = {brightness_ready, touch_ready, lcd_ready};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (ready[i]) {
            esp_err_t cleanup = esp_board_manager_deinit_device_by_name(names[i]);
            if (cleanup != ESP_OK) {
                ESP_LOGE(TAG, "Cleanup of %s failed: %s", names[i], esp_err_to_name(cleanup));
            }
        }
    }
    return ret;
}

esp_err_t display_set_brightness(int percent)
{
    if (percent < 5) percent = 5;
    if (percent > 100) percent = 100;
    if (!esp_board_manager_check_name("lcd_brightness")) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    periph_ledc_handle_t *ledc_handle = NULL;
    dev_ledc_ctrl_config_t *ctrl_cfg = NULL;
    periph_ledc_config_t *ledc_cfg = NULL;
    esp_err_t ret = esp_board_manager_get_device_handle("lcd_brightness", (void **)&ledc_handle);
    if (ret != ESP_OK || !ledc_handle) return ret != ESP_OK ? ret : ESP_ERR_INVALID_STATE;
    ret = esp_board_manager_get_device_config("lcd_brightness", (void **)&ctrl_cfg);
    if (ret != ESP_OK || !ctrl_cfg || !ctrl_cfg->ledc_name) return ret != ESP_OK ? ret : ESP_ERR_INVALID_STATE;
    ret = esp_board_periph_get_config(ctrl_cfg->ledc_name, (void **)&ledc_cfg);
    if (ret != ESP_OK || !ledc_cfg) return ret != ESP_OK ? ret : ESP_ERR_INVALID_STATE;

    const uint32_t max_duty = (1U << (uint32_t)ledc_cfg->duty_resolution) - 1U;
    const uint32_t duty = ((uint32_t)percent * max_duty) / 100U;
    ret = ledc_set_duty(ledc_handle->speed_mode, ledc_handle->channel, duty);
    if (ret != ESP_OK) return ret;
    ret = ledc_update_duty(ledc_handle->speed_mode, ledc_handle->channel);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "event=brightness_set percent=%d duty=%" PRIu32, percent, duty);
    }
    return ret;
}

bool lvgl_display_lock(int timeout_ms)
{
    return esp_lv_adapter_lock(timeout_ms) == ESP_OK;
}

void lvgl_display_unlock(void)
{
    esp_lv_adapter_unlock();
}
