// Host stand-in for esp_heap_caps.h (host tests only).
#pragma once

#include <cstddef>
#include <cstdlib>

constexpr unsigned MALLOC_CAP_8BIT = 1u << 2;
constexpr unsigned MALLOC_CAP_SPIRAM = 1u << 10;
constexpr unsigned MALLOC_CAP_INTERNAL = 1u << 11;

/** Largest PSRAM block the test pretends is free. */
extern size_t host_psram_largest;

inline void* heap_caps_malloc(size_t size, unsigned) {
  return size <= host_psram_largest ? std::malloc(size) : nullptr;
}
inline size_t heap_caps_get_largest_free_block(unsigned) { return host_psram_largest; }
