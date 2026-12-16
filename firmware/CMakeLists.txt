# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.22)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/main/project_include.cmake")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(home_control)

# The P4 v3.x factory driver pulses the reset line here; it does not send
# E0=88. On this board that register write fails and prevents touch startup.
# Patch only the pinned driver's build copy, keeping its firmware asset intact.
if(TARGET __idf_guition__esp_lcd_touch_gsl3680)
    set(touch_target __idf_guition__esp_lcd_touch_gsl3680)
    idf_component_get_property(touch_dir guition__esp_lcd_touch_gsl3680 COMPONENT_DIR)
    set(touch_source "${touch_dir}/esp_lcd_touch_gsl3680.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${touch_source}")
    file(READ "${touch_source}" touch_code)
    set(old_reset [=[    ESP_RETURN_ON_ERROR(gsl3680_write(tp, 0xe0, 0x88), TAG, "Reset write failed");]=])
    set(board_reset [=[    if (tp->config.rst_gpio_num != GPIO_NUM_NC) {
        ESP_RETURN_ON_ERROR(gpio_set_level(tp->config.rst_gpio_num, tp->config.levels.reset), TAG, "Reset failed");
        vTaskDelay(pdMS_TO_TICKS(20));
        ESP_RETURN_ON_ERROR(gpio_set_level(tp->config.rst_gpio_num, !tp->config.levels.reset), TAG, "Reset release failed");
        vTaskDelay(pdMS_TO_TICKS(20));
    }]=])
    string(REPLACE "${old_reset}" "${board_reset}" patched_touch "${touch_code}")
    if(patched_touch STREQUAL touch_code)
        message(FATAL_ERROR "GSL3680 reset patch no longer matches the pinned driver")
    endif()
    set(patched_source "${CMAKE_CURRENT_BINARY_DIR}/gsl3680_jc8012p4a1.c")
    file(CONFIGURE OUTPUT "${patched_source}" CONTENT "${patched_touch}" @ONLY)
    set_property(TARGET ${touch_target} PROPERTY SOURCES "${patched_source}")
endif()
