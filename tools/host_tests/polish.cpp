#include <cassert>
#include <cmath>
#include <cstdint>

#include "services/weather_sampling.h"
#include "ui/radar_status.h"
#include "ui/sun.h"

using namespace ui::status;
using services::adsb::kAltGround;
using services::adsb::kAltUnknown;

int main() {
  // Feed badge.
  assert(feedState(false, 0, 15000, 30000) == Feed::kOffline);
  assert(feedState(true, 5000, 15000, 30000) == Feed::kLive);
  assert(feedState(true, 16000, 15000, 30000) == Feed::kCached);
  assert(feedState(true, 31000, 15000, 30000) == Feed::kNoData);
  assert(feedBadge(Feed::kLive) == nullptr);

  // Steady altitude colours.
  AltitudeMemory mem;
  const auto frame = [&](uint32_t hex, int32_t alt) {
    mem.beginFrame();
    const int32_t shown = mem.steady(hex, alt);
    mem.endFrame();
    return shown;
  };
  assert(frame(1, 10000) == 10000);
  assert(frame(1, 10100) == 10000);   // under 150 ft: same colour
  assert(frame(1, 10149) == 10000);
  assert(frame(1, 10150) == 10150);   // moved enough
  assert(frame(1, kAltUnknown) == 10150);  // gap in the altitude: keep it
  assert(frame(1, kAltGround) == kAltGround);
  assert(frame(1, 75) == kAltGround);  // a few feet over the runway
  assert(frame(1, 400) == 400);
  assert(frame(0, 500) == 500);        // no address: nothing remembered
  assert(frame(2, kAltUnknown) == kAltUnknown);
  assert(frame(1, 5000) == 5000);      // aircraft 1 was dropped last frame

  // Sun: Heathrow, 21 June 2024 (sunrise about 03:43 UTC) and 21 December 2024.
  const double lat = 51.47, lon = -0.45;
  const time_t june = 1718928000;  // 2024-06-21 00:00 UTC
  assert(!ui::sun::isDay(june + 3 * 3600 + 30 * 60, lat, lon));
  assert(ui::sun::isDay(june + 4 * 3600, lat, lon));
  assert(std::fabs(ui::sun::elevationDeg(june + 12 * 3600 + 4 * 60, lat, lon) - 62.0) < 1.0);
  const time_t december = 1734739200;  // 2024-12-21 00:00 UTC
  assert(std::fabs(ui::sun::elevationDeg(december + 12 * 3600 + 4 * 60, lat, lon) - 15.1) < 1.0);
  assert(!ui::sun::isDay(december + 16 * 3600 + 15 * 60, lat, lon));  // sunset ~15:54

  // Snow and hail colours (RainViewer Universal Blue values).
  uint8_t r = 0x00, g = 0xa3, b = 0xe0;  // rain: unchanged
  services::weather::recolourPrecip(r, g, b);
  assert(r == 0x00 && g == 0xa3 && b == 0xe0);
  r = 0xc0; g = 0xff; b = 0xff;  // light snow: lavender
  services::weather::recolourPrecip(r, g, b);
  assert(r == 235 && g == 220 && b == 255);
  r = 0x00; g = 0x3b; b = 0xff;  // heavy snow: violet
  services::weather::recolourPrecip(r, g, b);
  assert(r == 235 - 98 && g == 220 - 98 - 49 && b == 255 - 49);  // t = 196
  r = 0xff; g = 0xff; b = 0xff;  // > 65 dBZ white: magenta
  services::weather::recolourPrecip(r, g, b);
  assert(r == 255 && g == 63 && b == 255);
  return 0;
}
