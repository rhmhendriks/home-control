#pragma once
#include <cstdlib>
#include <cstddef>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define MALLOC_CAP_8BIT 4
static inline void *heap_caps_malloc(size_t n, int) { return std::malloc(n); }
static inline void *heap_caps_calloc(size_t c, size_t n, int) { return std::calloc(c, n); }
static inline void heap_caps_free(void *p) { std::free(p); }
static inline size_t heap_caps_get_free_size(int) { return 24u * 1024u * 1024u; }
static inline size_t heap_caps_get_total_size(int) { return 32u * 1024u * 1024u; }
