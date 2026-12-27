#pragma once

#include <ArduinoJson.h>
#include <cmath>
#include <cstdio>

namespace services::adsb {

inline void formatFeedUrl(char* out, size_t size, const char* prefix,
                          const char* lon_sep, const char* dist_sep,
                          double lat, double lon, float radius_km) {
  int nm = static_cast<int>(std::ceil(radius_km / 1.852f));
  if (nm < 1) nm = 1;
  if (nm > 250) nm = 250;
  std::snprintf(out, size, "%s%.6f%s%.6f%s%d", prefix, lat, lon_sep, lon,
                dist_sep, nm);
}

inline bool validFeedResponse(const JsonDocument& doc) {
  return doc["ac"].is<JsonArrayConst>();
}

}  // namespace services::adsb
