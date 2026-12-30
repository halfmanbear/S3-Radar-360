// Bilinear weather resampling: solid fills stay exact across tile seams,
// edges fade without darkening, and snow and hail keep their colours.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "services/weather_sampling.h"

using namespace services::weather;
using Texel = std::function<bool(int gx, int gy, uint8_t (&rgba)[4])>;

static Resampler resampler;
static uint16_t raster[kRasterBytes / 2];

// Feeds every tile, last first, to show the order does not matter.
static void run(const Sampling& sample, const Texel& texel) {
  assert(resampler.begin(sample));
  resampler.clear();
  for (int ty = resampler.tile_y1; ty >= resampler.tile_y0; --ty) {
    for (int tx = resampler.tile_x1; tx >= resampler.tile_x0; --tx) {
      resampler.selectTile(tx, ty);
      for (int y = 0; y < kTile; ++y)
        for (int x = 0; x < kTile; ++x) {
          uint8_t rgba[4]{};
          if (texel(tx * kTile + x, ty * kTile + y, rgba))
            resampler.add(x, y, rgba[0], rgba[1], rgba[2], rgba[3]);
        }
    }
  }
  resampler.finish(raster);
}

static Sampling view(float lat, float lon, float km) {
  Sampling sample{};
  assert(project({lat, lon, km * 4 / 3}, sample));
  return sample;
}

// Unpremultiplied 8-bit channel of a partly covered cell.
static int channel(int n, int shift, int bits) {
  const int a = coverage(raster)[n];
  const int v = (raster[n] >> shift) & ((1 << bits) - 1);
  return v * (255 / ((1 << bits) - 1)) * 255 / a;
}

int main() {
  // A view across a 2 x 2 tile corner at every range.
  for (float km : {5.f, 10.f, 15.f, 25.f, 50.f, 100.f, 200.f}) {
    const Sampling sample = view(51.5f, 0.0f, km);
    assert(resampler.begin(sample));
    const bool seams = resampler.tile_x1 > resampler.tile_x0 || resampler.tile_y1 > resampler.tile_y0;
    // Solid rain, snow and hail fill exactly, seams included.
    const uint8_t fills[][3] = {{94, 201, 250}, {40, 160, 255}, {255, 40, 255}};
    for (const auto& fill : fills) {
      run(sample, [&](int, int, uint8_t (&rgba)[4]) {
        rgba[0] = fill[0], rgba[1] = fill[1], rgba[2] = fill[2], rgba[3] = 255;
        return true;
      });
      uint8_t r = fill[0], g = fill[1], b = fill[2];
      recolourPrecip(r, g, b);
      for (size_t n = 0; n < kPixels; ++n)
        assert(coverage(raster)[n] == 255 && raster[n] == ui::radar::rgb565(r, g, b));
    }
    // Clear tiles, and faint alpha, stay clear.
    run(sample, [](int, int, uint8_t (&rgba)[4]) { rgba[3] = 31; return true; });
    for (size_t n = 0; n < kPixels; ++n) assert(coverage(raster)[n] == 0 && raster[n] == 0);
    // A field split at a tile seam: no cell may be skipped or doubled there.
    const int seam_x = (resampler.tile_x0 + 1) * kTile;
    run(sample, [&](int gx, int, uint8_t (&rgba)[4]) {
      rgba[2] = 249, rgba[3] = gx < seam_x ? 255 : 0;
      return true;
    });
    for (int j = 0; j < kSide; ++j) {
      int previous = 256;
      for (int i = 0; i < kSide; ++i) {
        const int a = coverage(raster)[j * kSide + i];
        assert(a <= previous);  // fades monotonically, no seam step
        if (a) assert(std::abs(channel(j * kSide + i, 0, 5) - 249) <= 255 * 9 / a);
        previous = a;
      }
    }
    std::printf("%3.0f km: resampled across %s\n", km, seams ? "tile seams" : "one tile");
  }

  // An isolated texel at 5 km: a smooth hill of coverage in its own colour.
  const Sampling sample = view(51.47f, -0.45f, 5);
  const int cx = texelOf(sample.x[60]), cy = texelOf(sample.y[60]);
  run(sample, [&](int gx, int gy, uint8_t (&rgba)[4]) {
    rgba[0] = 255, rgba[1] = 60, rgba[2] = 0, rgba[3] = 255;
    return gx == cx && gy == cy;
  });
  int peak = 0, partial = 0;
  for (size_t n = 0; n < kPixels; ++n) {
    const int a = coverage(raster)[n];
    peak = std::max(peak, a);
    if (a > 0 && a < 255) ++partial;
    if (a >= 32) assert(channel(n, 11, 5) >= 255 - 255 * 9 / a);
  }
  assert(peak > 200 && partial > 100);
  std::printf("isolated cell: peak %d, %d graded cells\n", peak, partial);
}
