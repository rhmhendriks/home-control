#pragma once
#include <cstdint>

/** Pages supported by the first, offline UI slice. */
enum class Page : uint8_t { Ambient, Home, Rooms, Energy, Media, Alarm, Cameras, Assist, More };
/** Return to ambient after the configured touch inactivity interval, including tick wraparound. */
bool idle_expired(uint32_t now, uint32_t last_touch, uint32_t timeout);
/** Dutch page title; unknown values are explicitly identified. */
const char *page_title(Page page);
