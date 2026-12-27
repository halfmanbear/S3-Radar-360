#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "data/aircraft_icons.h"

/** ICAO type designator -> icon shape (see scripts/build_aircraft_types.py). */
namespace data::aircraft_types {

#if PLANE_RADAR_TYPE_ICONS
struct TypeEntry {
  char code[5];
  uint8_t shape;
};

extern const TypeEntry kTypes[];
extern const size_t kTypeCount;

/** Shape for an ICAO type designator such as "A320", or `fallback` if unknown. */
inline uint8_t shapeForType(const char* code, uint8_t fallback) {
  if (code == nullptr || code[0] == '\0') return fallback;
  size_t lo = 0, hi = kTypeCount;
  while (lo < hi) {
    const size_t mid = (lo + hi) / 2;
    const int c = strcmp(kTypes[mid].code, code);
    if (c == 0) return kTypes[mid].shape;
    if (c < 0) lo = mid + 1; else hi = mid;
  }
  return fallback;
}
#else
inline uint8_t shapeForType(const char*, uint8_t fallback) { return fallback; }
#endif

}  // namespace data::aircraft_types
