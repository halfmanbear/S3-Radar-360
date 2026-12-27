#pragma once

#include <cstddef>
#include <cstdint>

#include "data/aircraft_icons.h"

/** The built-in world map needs some 400 KB of flash: RD03 (and the PC preview) only. */
#define PLANE_RADAR_WORLD_MAP PLANE_RADAR_TYPE_ICONS

/**
 * Coarse world map for the wide ranges (scripts/build_world_map.py, from
 * Natural Earth 1:50m). Coordinates are int16 in units of 180/32768 degree.
 */
namespace data::world_map {

constexpr float kDegPerUnit = 180.0f / 32768.0f;

/** A short run of points with its bounding box. */
struct Line {
  uint8_t layer;   // ui::map::Layer: coast, lake or border
  uint8_t count;   // points in the run
  uint32_t first;  // index of its first point (pairs of lon, lat in kPoints)
  int16_t min_lon, min_lat, max_lon, max_lat;
};

struct City {
  int16_t lon, lat;
  uint8_t rank;  // 3 big city or capital, 2 city
  const char* name;
};

#if PLANE_RADAR_WORLD_MAP
extern const int16_t kPoints[];
extern const Line kLines[];
extern const size_t kLineCount;
/** Most important first. */
extern const City kCities[];
extern const size_t kCityCount;
#endif

}  // namespace data::world_map
