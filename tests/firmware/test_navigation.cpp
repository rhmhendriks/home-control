#include "navigation.h"
#include <cassert>
#include <cstring>
int main() {
    assert(!idle_expired(59999, 0, 60000));
    assert(idle_expired(60000, 0, 60000));
    assert(idle_expired(20, UINT32_MAX - 10, 30));
    assert(std::strcmp(page_title(Page::Home), "Home") == 0);
    assert(std::strcmp(page_title(static_cast<Page>(255)), "Onbekend") == 0);
}
