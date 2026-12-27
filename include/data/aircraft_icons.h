#pragma once

#include <cstddef>
#include <cstdint>

/** Boards with room for the type-specific icons (about 300 KB of flash). */
#if defined(BOARD_GEEKMAGIC_RD03) || defined(PLANE_RADAR_HOST)
#define PLANE_RADAR_TYPE_ICONS 1
#else
#define PLANE_RADAR_TYPE_ICONS 0
#endif

/** Pre-rotated aircraft silhouettes (see scripts/build_aircraft_icons.py). */
namespace data::aircraft_icons {

constexpr int kIconSize = 25;
constexpr int kHeadingCount = 72;  // 5 degree steps
constexpr int kShapeCount = PLANE_RADAR_TYPE_ICONS ? 10 : 3;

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
