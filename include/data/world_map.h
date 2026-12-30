#pragma once

#include <cstddef>
#include <cstdint>

/**
 * Coarse world map for the wide ranges (scripts/build_world_map.py, from
 * Natural Earth 1:10m). Coordinates are in units of 180/32768 degree: each
 * run's first point as int16, the rest as int8 steps from the point before.
 */
namespace data::world_map {

constexpr float kDegPerUnit = 180.0f / 32768.0f;

/** A short run of points with its bounding box. */
struct Line {
  uint8_t layer;   // ui::map::Layer: coast, lake, river or border
  uint8_t detail;  // 1 = minor feature, drawn only up to radar::kWorldDetailMaxOuterKm
  uint8_t count;   // points in the run
  uint32_t first;  // index of its first step (pairs of lon, lat in kSteps)
  int16_t lon, lat;  // first point; each later one adds a step
  int16_t min_lon, min_lat, max_lon, max_lat;
};

struct City {
  int16_t lon, lat;
  uint8_t rank;  // 3 big city or capital, 2 city
  const char* name;
};

/** count - 1 (lon, lat) steps per line, from its first point. */
extern const int8_t kSteps[];
extern const Line kLines[];
extern const size_t kLineCount;
/** Most important first. */
extern const City kCities[];
extern const size_t kCityCount;

}  // namespace data::world_map
