#include "panel_logs.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace {
constexpr size_t ring_cap = 16384;

char *ring_buf = nullptr;
size_t ring_head = 0;
size_t ring_used = 0;
vprintf_like_t orig_vprintf = nullptr;
portMUX_TYPE ring_mux = portMUX_INITIALIZER_UNLOCKED;

void ring_append(const char *data, size_t len) {
    if (!ring_buf || !data || len == 0) return;
    portENTER_CRITICAL(&ring_mux);
    for (size_t i = 0; i < len; ++i) {
        ring_buf[ring_head] = data[i];
        ring_head = (ring_head + 1) % ring_cap;
        if (ring_used < ring_cap) ++ring_used;
    }
    portEXIT_CRITICAL(&ring_mux);
}

int log_vprintf_hook(const char *fmt, va_list args) {
    char line[256];
    va_list copy;
    va_copy(copy, args);
    const int n = std::vsnprintf(line, sizeof(line), fmt, copy);
    va_end(copy);
    if (n > 0) {
        const size_t clamped = (static_cast<size_t>(n) >= sizeof(line)) ? (sizeof(line) - 1) : static_cast<size_t>(n);
        ring_append(line, clamped);
    }
    return orig_vprintf ? orig_vprintf(fmt, args) : 0;
}
} // namespace

void panel_logs_init() {
    if (ring_buf) return;
    ring_buf = static_cast<char *>(heap_caps_calloc(1, ring_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!ring_buf) return;
    orig_vprintf = esp_log_set_vprintf(log_vprintf_hook);
}

const char *panel_logs_reset_reason() {
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "poweron";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "int_wdt";
    case ESP_RST_TASK_WDT: return "task_wdt";
    case ESP_RST_WDT: return "wdt";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_DEEPSLEEP: return "deepsleep";
    case ESP_RST_EXT: return "external";
    default: return "unknown";
    }
}

size_t panel_logs_copy(char *dst, size_t cap) {
    if (!dst || cap == 0) return 0;
    if (!ring_buf) {
        dst[0] = '\0';
        return 0;
    }
    portENTER_CRITICAL(&ring_mux);
    const size_t to_copy = (ring_used < cap - 1) ? ring_used : (cap - 1);
    const size_t start = (ring_head + ring_cap - to_copy) % ring_cap;
    for (size_t i = 0; i < to_copy; ++i) {
        dst[i] = ring_buf[(start + i) % ring_cap];
    }
    dst[to_copy] = '\0';
    portEXIT_CRITICAL(&ring_mux);
    return to_copy;
}
