#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "services/adsb_client.h"

/** Altitude and speed units for aircraft tags, the card and the weather wind. */
namespace ui::units {

enum class Alt : uint8_t { Feet, FlightLevel, Metres };
enum class Speed : uint8_t { Knots, Kmh, Mph };
constexpr uint8_t kAltCount = 3;
constexpr uint8_t kSpeedCount = 3;

inline int altitudeValue(int32_t alt_ft, Alt unit) {
  switch (unit) {
    case Alt::FlightLevel: return static_cast<int>(lroundf(alt_ft / 100.0f));
    case Alt::Metres: return static_cast<int>(lroundf(alt_ft * 0.3048f));
    default: return static_cast<int>(alt_ft);
  }
}

/** Short tag text: "3500 ft", "FL035", "1067 m", "GND", or "" if unknown. */
inline void altitudeTag(int32_t alt_ft, Alt unit, char* out, size_t len) {
  if (len == 0) return;
  out[0] = '\0';
  if (alt_ft == services::adsb::kAltUnknown) return;
  if (alt_ft == services::adsb::kAltGround) {
    snprintf(out, len, "GND");
    return;
  }
  const int v = altitudeValue(alt_ft, unit);
  if (unit == Alt::FlightLevel) {
    snprintf(out, len, "FL%03d", v < 0 ? 0 : v);
  } else {
    snprintf(out, len, "%d %s", v, unit == Alt::Metres ? "m" : "ft");
  }
}

/** Card text: "3,500 ft", "FL035", "1,067 m", "Ground", or "" if unknown. */
inline void altitudeCard(int32_t alt_ft, Alt unit, char* out, size_t len) {
  if (len == 0) return;
  out[0] = '\0';
  if (alt_ft == services::adsb::kAltUnknown) return;
  if (alt_ft == services::adsb::kAltGround) {
    snprintf(out, len, "Ground");
    return;
  }
  if (unit == Alt::FlightLevel) {
    altitudeTag(alt_ft, unit, out, len);
    return;
  }
  const int v = altitudeValue(alt_ft, unit);
  const char* name = unit == Alt::Metres ? "m" : "ft";
  if (v >= 1000) snprintf(out, len, "%d,%03d %s", v / 1000, v % 1000, name);
  else snprintf(out, len, "%d %s", v, name);
}

inline int speedFromKnots(float knots, Speed unit) {
  switch (unit) {
    case Speed::Kmh: return static_cast<int>(lroundf(knots * 1.852f));
    case Speed::Mph: return static_cast<int>(lroundf(knots * 1.150779f));
    default: return static_cast<int>(lroundf(knots));
  }
}

inline int speedFromKmh(float kmh, Speed unit) {
  return speedFromKnots(kmh / 1.852f, unit);
}

inline const char* speedName(Speed unit) {
  switch (unit) {
    case Speed::Kmh: return "km/h";
    case Speed::Mph: return "mph";
    default: return "kt";
  }
}

}  // namespace ui::units
