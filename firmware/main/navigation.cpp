#include "navigation.h"
bool idle_expired(uint32_t now, uint32_t last_touch, uint32_t timeout) {
    return static_cast<uint32_t>(now - last_touch) >= timeout;
}
const char *page_title(Page page) {
    switch (page) {
    case Page::Ambient: return "Rustscherm";
    case Page::Home: return "Home";
    case Page::Rooms: return "Kamers";
    case Page::Energy: return "Energie";
    case Page::Media: return "Media";
    case Page::Alarm: return "Alarm";
    case Page::Cameras: return "Camera's";
    case Page::Assist: return "Assist";
    case Page::More: return "Meer";
    }
    return "Onbekend";
}
