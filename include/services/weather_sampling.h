#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>

#include "services/weather.h"
#include "ui/radar_theme.h"

namespace services::weather {

constexpr int kTile = 256;
constexpr int kMaxTilesPerAxis = 3;
constexpr double kPi = 3.141592653589793;
constexpr double kMercatorLimit = 85.05112878;

struct Sampling {
  int x[kSide];
  int y[kSide];
  int zoom;
};

/**
 * RainViewer "Universal Blue" tiles with the snow mask: snow comes in its own
 * blues (B = 255, R < G) and is redrawn lavender (light) to violet (heavy);
 * cores of 55 dBZ and up (pink and white, R = B = 255) turn magenta, to read
 * as hail. Rain keeps its colours.
 */
inline void recolourPrecip(uint8_t& r, uint8_t& g, uint8_t& b) {
  if (b != 255) return;
  if (r < g) {
    const int t = 255 - g;
    r = static_cast<uint8_t>(235 - t / 2);
    g = static_cast<uint8_t>(220 - t / 2 - t / 4);
    b = static_cast<uint8_t>(255 - t / 4);
  } else if (r == 255) {
    g = static_cast<uint8_t>(g / 4);
  }
}

inline bool project(View view, Sampling& sample) {
  // Invert the renderer's local, cosine-scaled projection before Mercator.
  if (fabs(view.lat) > kMercatorLimit) return false;
  const double cos_lat = cos(view.lat * kPi / 180);
  const double deg_per_px = view.outer_km / (111.0 * ui::radar::kGridOuterRadius);
  const bool wide = view.outer_km > 40;
  // Project once at native detail. Halving floored world pixels gives the
  // same coordinates as projecting again at the next coarser zoom.
  constexpr int world = kTile << 7;
  int min_y = world, max_y = 0;
  for (int i = 0; i < kSide; ++i) {
    const double screen = i * kStep + kStep / 2 - ui::radar::kCenterX;
    const double lon = view.lon + screen * deg_per_px / cos_lat;
    const double lat = view.lat - screen * deg_per_px;
    sample.x[i] = static_cast<int>(floor((lon + 180) * world / 360));
    sample.y[i] = -1;
    if (fabs(lat) <= kMercatorLimit) {
      const double merc = asinh(tan(lat * kPi / 180));
      sample.y[i] = std::min(world - 1, std::max(0, static_cast<int>((1 - merc / kPi) * world / 2)));
      min_y = std::min(min_y, sample.y[i]);
      max_y = std::max(max_y, sample.y[i]);
    }
  }
  if (min_y == world) return false;
  bool reduced = false;
  for (int zoom = 7; zoom >= 0; --zoom) {
    const int first = sample.x[0], last = sample.x[kSide - 1];
    const int span = (kMaxTilesPerAxis - 1) * kTile;
    const bool native = max_y - min_y < span && last - first < span;
    const int columns = int(floor(double(last)/kTile) - floor(double(first)/kTile)) + 1;
    const int rows = max_y/kTile - min_y/kTile + 1;
    if ((!wide && native) || (wide && reduced && columns * rows <= 4)) {
      sample.zoom = zoom;
      return true;
    }
    reduced |= native;
    for (int& x : sample.x) x = (x - (x < 0)) / 2;
    for (int& y : sample.y) if (y >= 0) y /= 2;
    min_y /= 2;
    max_y /= 2;
  }
  return false;
}

}  // namespace services::weather
