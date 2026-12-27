#pragma once

#include <cstddef>
#include <cstdint>

/** Pre-rotated aircraft silhouettes (see scripts/build_aircraft_icons.py). */
namespace data::aircraft_icons {

constexpr int kIconSize = 25;
constexpr int kHeadingCount = 72;  // 5 degree steps
constexpr int kShapeCount = 10;

enum Shape : uint8_t {
  kShapeJet = 0,  // airliner
  kShapeLight = 1,
  kShapeHeli = 2,
  kShapeWide = 3,
  kShapeFour = 4,
  kShapeBizjet = 5,
  kShapeTurboprop = 6,
  kShapeFighter = 7,
  kShapeTransport = 8,
  kShapeGlider = 9,
};

/** One byte per pixel: high nibble = outline coverage, low nibble = fill (0..15). */
extern const uint8_t kIcons[kShapeCount][kHeadingCount][kIconSize * kIconSize];

}  // namespace data::aircraft_icons
