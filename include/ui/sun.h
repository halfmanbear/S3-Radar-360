#pragma once

#include <cmath>
#include <ctime>

namespace ui::sun {

/**
 * Height of the sun above the horizon in degrees, for a UTC time and a place
 * (low-precision almanac formula, good to about half a degree).
 */
inline double elevationDeg(time_t utc, double lat_deg, double lon_deg) {
  constexpr double kRad = 3.14159265358979323846 / 180.0;
  const double d = static_cast<double>(utc) / 86400.0 - 10957.5;  // days from J2000.0
  const double g = std::fmod(357.529 + 0.98560028 * d, 360.0) * kRad;
  const double q = std::fmod(280.459 + 0.98564736 * d, 360.0);
  const double ecl_lon = (q + 1.915 * std::sin(g) + 0.020 * std::sin(2 * g)) * kRad;
  const double obliquity = (23.439 - 0.00000036 * d) * kRad;
  const double ra = std::atan2(std::cos(obliquity) * std::sin(ecl_lon), std::cos(ecl_lon));
  const double dec = std::asin(std::sin(obliquity) * std::sin(ecl_lon));
  const double gmst_h = std::fmod(18.697374558 + 24.06570982441908 * d, 24.0);
  const double hour_angle = (gmst_h * 15.0 + lon_deg) * kRad - ra;
  const double lat = lat_deg * kRad;
  return std::asin(std::sin(lat) * std::sin(dec) +
                   std::cos(lat) * std::cos(dec) * std::cos(hour_angle)) / kRad;
}

/** Between sunrise and sunset (upper limb on the horizon, with refraction). */
inline bool isDay(time_t utc, double lat_deg, double lon_deg) {
  return elevationDeg(utc, lat_deg, lon_deg) > -0.833;
}

}  // namespace ui::sun
