#pragma once
#include <cstdint>
static inline bool lvgl_display_lock(uint32_t) { return true; }
static inline void lvgl_display_unlock() {}
