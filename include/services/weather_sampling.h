#pragma once

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "services/weather.h"
#include "ui/radar_theme.h"

namespace services::weather {

constexpr int kTile = 256;
constexpr int kMaxTilesPerAxis = 3;
constexpr double kPi = 3.141592653589793;
constexpr double kMercatorLimit = 85.05112878;

// Fractional bits kept on projected coordinates and interpolation weights.
constexpr int kFracBits = 8;
constexpr int kOne = 1 << kFracBits;

/** Cell centres in world pixels at `zoom`, with kFracBits of fraction. A row
 *  beyond the Mercator limit has y = -1. Both axes increase with the index. */
struct Sampling {
  int32_t x[kSide];
  int32_t y[kSide];
  int zoom;
};

/** The world pixel (texel) holding a projected coordinate. */
constexpr int32_t texelOf(int32_t fixed) { return fixed >> kFracBits; }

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
  // Project once at native detail. Halving floored fixed-point world pixels
  // gives the same texels as projecting again at the next coarser zoom.
  constexpr int world = kTile << 7;
  constexpr double scale = world * double(kOne);
  int min_y = world, max_y = 0;
  for (int i = 0; i < kSide; ++i) {
    const double screen = i * kStep + kStep / 2 - ui::radar::kCenterX;
    const double lon = view.lon + screen * deg_per_px / cos_lat;
    const double lat = view.lat - screen * deg_per_px;
    sample.x[i] = static_cast<int32_t>(floor((lon + 180) * scale / 360));
    sample.y[i] = -1;
    if (fabs(lat) <= kMercatorLimit) {
      const double merc = asinh(tan(lat * kPi / 180));
      sample.y[i] = static_cast<int32_t>(std::min(scale - 1, std::max(0.0,
          floor((1 - merc / kPi) * scale / 2))));
      min_y = std::min(min_y, texelOf(sample.y[i]));
      max_y = std::max(max_y, texelOf(sample.y[i]));
    }
  }
  if (min_y == world) return false;
  bool reduced = false;
  for (int zoom = 7; zoom >= 0; --zoom) {
    const int first = texelOf(sample.x[0]), last = texelOf(sample.x[kSide - 1]);
    const int span = (kMaxTilesPerAxis - 1) * kTile;
    const bool native = max_y - min_y < span && last - first < span;
    const int columns = int(floor(double(last)/kTile) - floor(double(first)/kTile)) + 1;
    const int rows = max_y/kTile - min_y/kTile + 1;
    if ((!wide && native) || (wide && reduced && columns * rows <= 4)) {
      sample.zoom = zoom;
      return true;
    }
    reduced |= native;
    for (int32_t& x : sample.x) x >>= 1;  // floor, also below zero
    for (int32_t& y : sample.y) if (y >= 0) y >>= 1;
    min_y /= 2;
    max_y /= 2;
  }
  return false;
}

/**
 * Bilinear resampling of RainViewer tiles onto the cell grid. Each cell centre
 * keeps its fractional source position, so it takes its four nearest texels
 * with precomputed 8-bit weights. Texels arrive one tile at a time, in any
 * order; a cell beside a tile seam collects its corners from both tiles.
 * Corners are clamped to the tiles the nearest-texel grid needs, so the tile
 * budget is unchanged.
 *
 * Colour and coverage are interpolated together, premultiplied, so a shower
 * fades out at its edge in its own colour instead of through black.
 */
class Resampler {
 public:
  /** False if no row of the view lies inside the Mercator limit. */
  bool begin(const Sampling& sample) {
    tile_x0 = tileOf(texelOf(sample.x[0]));
    tile_x1 = tileOf(texelOf(sample.x[kSide - 1]));
    int first = 0, last = kSide - 1;
    while (first < kSide && sample.y[first] < 0) ++first;
    while (last >= first && sample.y[last] < 0) --last;
    if (first > last) return false;
    tile_y0 = tileOf(texelOf(sample.y[first]));
    tile_y1 = tileOf(texelOf(sample.y[last]));
    for (int i = 0; i < kSide; ++i) {
      corner(sample.x[i], tile_x0, tile_x1, x_[i], fx_[i]);
      y_[i] = kNone;
      if (i >= first && i <= last) corner(sample.y[i], tile_y0, tile_y1, y_[i], fy_[i]);
    }
    return true;
  }

  /** Tile range, inclusive. Columns are unwrapped: take them modulo 2^zoom. */
  int tile_x0 = 0, tile_x1 = -1, tile_y0 = 0, tile_y1 = -1;

  void clear() { memset(sum_, 0, sizeof(sum_)); }

  /** Routes the next tile's texels (tile_x unwrapped) to their cells. */
  void selectTile(int tile_x, int tile_y) {
    route(x_, fx_, tile_x * kTile, columns_);
    route(y_, fy_, tile_y * kTile, rows_);
  }

  bool rowUsed(int y) const { return y >= 0 && y < kTile && (rows_[y].near.end || rows_[y].far.end); }

  /** One RGBA texel of the selected tile, at tile-local (x, y). */
  void add(int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    // Alpha is binary, as before: faint tile edges stay clear.
    if (a < 32 || x < 0 || x >= kTile || !rowUsed(y)) return;
    const Pair& column = columns_[x];
    if (!column.near.end && !column.far.end) return;
    recolourPrecip(r, g, b);
    each(rows_[y], fy_, [&](int j, uint32_t wy) {
      each(column, fx_, [&](int i, uint32_t wx) {
        const uint32_t w = wy * wx;  // the four corners of a cell sum to 1 << 16
        Sum& sum = sum_[j * kSide + i];
        sum.a += (w * 255) >> 8;
        sum.r += (w * r) >> 8;
        sum.g += (w * g) >> 8;
        sum.b += (w * b) >> 8;
      });
    });
  }

  /** Writes premultiplied RGB565 cells and their coverage (see weather.h). */
  void finish(uint16_t* raster) const {
    uint8_t* alpha = coverage(raster);
    for (size_t n = 0; n < kPixels; ++n) {
      const Sum& sum = sum_[n];
      const auto unit = [](uint32_t v) { return static_cast<uint8_t>((v + 128) >> 8); };
      alpha[n] = unit(sum.a);
      raster[n] = alpha[n] ? ui::radar::rgb565(unit(sum.r), unit(sum.g), unit(sum.b)) : 0;
    }
  }

 private:
  static constexpr int32_t kNone = INT32_MIN;
  struct Span {
    uint8_t first, end;
    void add(int i) {
      if (!end) first = i;
      end = i + 1;
    }
  };
  // Cells taking a texel as their lower corner (weight 1 - fraction) and as
  // their upper corner (weight fraction). Both are runs, as cells are ordered.
  struct Pair {
    Span near, far;
  };
  struct Sum {
    uint16_t a, r, g, b;  // at most 255 << 8: the weights of a cell sum to one
  };

  static int tileOf(int32_t texel) { return texel >> 8; }  // kTile == 256, floor

  static void corner(int32_t fixed, int tile0, int tile1, int32_t& texel, uint8_t& frac) {
    // Texel centres sit half a texel in; clamp to the fetched tiles.
    const int32_t lo = int32_t(tile0) * kTile * kOne, hi = (int32_t(tile1) * kTile + kTile - 1) * kOne;
    const int32_t at = std::min(hi, std::max(lo, fixed - kOne / 2));
    texel = texelOf(at);
    frac = static_cast<uint8_t>(at & (kOne - 1));
  }

  static void route(const int32_t* texel, const uint8_t* frac, int32_t base, Pair* out) {
    memset(out, 0, sizeof(Pair) * kTile);
    for (int i = 0; i < kSide; ++i) {
      if (texel[i] == kNone) continue;
      const int32_t t = texel[i] - base;
      if (t >= 0 && t < kTile) out[t].near.add(i);
      if (frac[i] && t + 1 >= 0 && t + 1 < kTile) out[t + 1].far.add(i);
    }
  }

  template <class F>
  static void each(const Pair& pair, const uint8_t* frac, F f) {
    for (int i = pair.near.first; i < pair.near.end; ++i) f(i, uint32_t(kOne - frac[i]));
    for (int i = pair.far.first; i < pair.far.end; ++i) f(i, uint32_t(frac[i]));
  }

  int32_t x_[kSide], y_[kSide];
  uint8_t fx_[kSide], fy_[kSide];
  Pair columns_[kTile], rows_[kTile];
  Sum sum_[kPixels];
};

}  // namespace services::weather
