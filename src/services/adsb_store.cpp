#include "services/adsb_store.h"

#include <Arduino.h>

#ifdef ARDUINO
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "config.h"
#include "data/aircraft_icons.h"
#include "data/aircraft_types.h"

namespace services::adsb {

namespace {

Aircraft s_aircraft[kMaxAircraft];
size_t s_aircraft_count = 0;
unsigned long s_last_update_ms = 0;

#ifdef ARDUINO
SemaphoreHandle_t s_mutex = nullptr;
void lock() {
  if (s_mutex != nullptr) {
    xSemaphoreTake(s_mutex, portMAX_DELAY);
  }
}
void unlock() {
  if (s_mutex != nullptr) {
    xSemaphoreGive(s_mutex);
  }
}
#else
void lock() {}
void unlock() {}
#endif

bool readJsonFloat(const JsonObject& obj, const char* key, float* out) {
  if (obj[key].is<float>() || obj[key].is<double>() || obj[key].is<int>()) {
    *out = obj[key].as<float>();
    return true;
  }
  return false;
}

float pickNoseHeading(const JsonObject& plane) {
  float v = 0.0f;
  if (readJsonFloat(plane, "true_heading", &v)) {
    return v;
  }
  if (readJsonFloat(plane, "mag_heading", &v)) {
    return v;
  }
  if (readJsonFloat(plane, "track", &v)) {
    return v;
  }
  if (readJsonFloat(plane, "dir", &v)) {
    return v;
  }
  return 0.0f;
}

float pickTrackHeading(const JsonObject& plane) {
  float v = 0.0f;
  if (readJsonFloat(plane, "track", &v)) {
    return v;
  }
  if (readJsonFloat(plane, "true_heading", &v)) {
    return v;
  }
  if (readJsonFloat(plane, "mag_heading", &v)) {
    return v;
  }
  if (readJsonFloat(plane, "dir", &v)) {
    return v;
  }
  return 0.0f;
}

float pickGroundSpeed(const JsonObject& plane) {
  float v = 0.0f;
  if (readJsonFloat(plane, "gs", &v)) {
    return v;
  }
  if (readJsonFloat(plane, "tas", &v)) {
    return v;
  }
  if (readJsonFloat(plane, "ias", &v)) {
    return v;
  }
  return 0.0f;
}

bool isOnGround(const JsonObject& plane) {
  if (!plane["alt_baro"].is<const char*>()) {
    return false;
  }
  return strcmp(plane["alt_baro"].as<const char*>(), "ground") == 0;
}

/** Airport service vehicles and fixed obstacles (towers), not aircraft. */
bool isSurfaceObject(const JsonObject& plane) {
  const char* category = plane["category"] | "";
  if (category[0] == 'C') return true;  // C1 emergency vehicle .. C3 obstacle
  const char* type = plane["t"] | "";
  return !strcmp(type, "GND") || !strcmp(type, "SERV") || !strcmp(type, "TWR");
}

void copyJsonStringTrimmed(const JsonObject& obj, const char* key, char* out,
                           size_t out_len) {
  out[0] = '\0';
  if (out_len == 0 || !obj[key].is<const char*>()) {
    return;
  }
  const char* s = obj[key].as<const char*>();
  size_t n = strnlen(s, out_len - 1);
  while (n > 0 && s[n - 1] == ' ') {
    --n;
  }
  memcpy(out, s, n);
  out[n] = '\0';
}

void formatAltitudeTag(const JsonObject& plane, char* out, size_t out_len) {
  out[0] = '\0';
  if (out_len == 0) {
    return;
  }

  if (plane["alt_baro"].is<const char*>()) {
    const char* s = plane["alt_baro"].as<const char*>();
    if (strcmp(s, "ground") == 0) {
      strncpy(out, "GND", out_len - 1);
      out[out_len - 1] = '\0';
      return;
    }
  }

  float alt = 0.0f;
  if (readJsonFloat(plane, "alt_baro", &alt) ||
      readJsonFloat(plane, "alt_geom", &alt)) {
    snprintf(out, out_len, "%d ft", static_cast<int>(lroundf(alt)));
  }
}

uint32_t parseHex(const JsonObject& plane, bool& non_icao) {
  if (!plane["hex"].is<const char*>()) {
    return 0;
  }
  const char* s = plane["hex"].as<const char*>();
  non_icao = *s == '~';
  if (non_icao) {
    ++s;  // non-ICAO (TIS-B / anonymised) address
  }
  if (strlen(s) != 6 || strspn(s, "0123456789abcdefABCDEF") != 6) return 0;
  return static_cast<uint32_t>(strtoul(s, nullptr, 16));
}

/** Shape from the ADS-B emitter category alone. */
uint8_t shapeFromCategory(const JsonObject& plane) {
  namespace icons = data::aircraft_icons;
  if (!plane["category"].is<const char*>()) {
    return icons::kShapeJet;
  }
  const char* c = plane["category"].as<const char*>();
  if (strcmp(c, "A7") == 0) {
    return icons::kShapeHeli;
  }
#if PLANE_RADAR_TYPE_ICONS
  if (strcmp(c, "B1") == 0) return icons::kShapeGlider;
  if (strcmp(c, "A5") == 0) return icons::kShapeWide;  // heavy, > 300000 lb
#endif
  // A1 = light (< 15500 lb), B1 = glider, B4 = ultralight.
  if (strcmp(c, "A1") == 0 || strcmp(c, "B1") == 0 || strcmp(c, "B4") == 0) {
    return icons::kShapeLight;
  }
  return icons::kShapeJet;
}

/** Shape from the ICAO type designator where known, else the emitter category. */
uint8_t pickShape(const JsonObject& plane) {
  const uint8_t fallback = shapeFromCategory(plane);
  const char* type = plane["t"] | "";
  return data::aircraft_types::shapeForType(type, fallback);
}

void fillAltitude(Aircraft* ac, const JsonObject& plane) {
  ac->alt_ft = kAltUnknown;
  if (isOnGround(plane)) {
    ac->alt_ft = kAltGround;
  } else {
    float alt = 0.0f;
    if (readJsonFloat(plane, "alt_baro", &alt) ||
        readJsonFloat(plane, "alt_geom", &alt)) {
      ac->alt_ft = static_cast<int32_t>(lroundf(alt));
    }
  }
  float rate = 0.0f;
  if (!readJsonFloat(plane, "baro_rate", &rate)) {
    readJsonFloat(plane, "geom_rate", &rate);
  }
  if (rate > 30000.0f) rate = 30000.0f;
  if (rate < -30000.0f) rate = -30000.0f;
  ac->vrate_fpm = static_cast<int16_t>(rate);
}

uint8_t pickEmergency(const JsonObject& plane) {
  if (plane["squawk"].is<const char*>()) {
    const char* sq = plane["squawk"].as<const char*>();
    if (strcmp(sq, "7500") == 0) return kSquawkHijack;
    if (strcmp(sq, "7600") == 0) return kSquawkRadio;
    if (strcmp(sq, "7700") == 0) return kSquawkGeneral;
  }
  // ADS-B emergency status, for aircraft whose squawk the feed did not relay.
  if (plane["emergency"].is<const char*>()) {
    const char* e = plane["emergency"].as<const char*>();
    if (strcmp(e, "unlawful") == 0) return kSquawkHijack;
    if (strcmp(e, "nordo") == 0) return kSquawkRadio;
    if (strcmp(e, "general") == 0) return kSquawkGeneral;
  }
  return 0;
}

void fillTagFields(Aircraft* ac, const JsonObject& plane) {
  const char* registration = plane["r"] | "";
  if (strlen(registration) < sizeof(ac->registration)) {
    copyJsonStringTrimmed(plane, "r", ac->registration, sizeof(ac->registration));
  }
  copyJsonStringTrimmed(plane, "flight", ac->callsign, sizeof(ac->callsign));
  if (ac->callsign[0] == '\0') {
    copyJsonStringTrimmed(plane, "hex", ac->callsign, sizeof(ac->callsign));
  }

  copyJsonStringTrimmed(plane, "t", ac->type, sizeof(ac->type));
  copyJsonStringTrimmed(plane, "squawk", ac->squawk, sizeof(ac->squawk));
#if PLANE_RADAR_TYPE_ICONS
  copyJsonStringTrimmed(plane, "desc", ac->desc, sizeof(ac->desc));
#endif
  formatAltitudeTag(plane, ac->alt, sizeof(ac->alt));
}


/**
 * Give `ac` a trail: the previous fix of the same airframe becomes the newest
 * trail point and its own trail shifts back one slot. Offsets are re-based on
 * the new position so the renderer only needs the current lat/lon.
 */
void inheritTrail(Aircraft* ac, const Aircraft* prev_list, size_t prev_count) {
  ac->trail_count = 0;
  if (ac->hex == 0) {
    return;
  }
  const Aircraft* prev = nullptr;
  for (size_t i = 0; i < prev_count; ++i) {
    if (prev_list[i].hex == ac->hex) {
      prev = &prev_list[i];
      break;
    }
  }
  if (prev == nullptr) {
    return;
  }

  const long dlat = lroundf((prev->lat - ac->lat) * kTrailUnitsPerDeg);
  const long dlon = lroundf((prev->lon - ac->lon) * kTrailUnitsPerDeg);
  if (dlat == 0 && dlon == 0) {
    // Same fix as last time (no new position yet): keep the trail as it was.
    ac->trail_count = prev->trail_count;
    memcpy(ac->trail_dlat, prev->trail_dlat, sizeof(ac->trail_dlat));
    memcpy(ac->trail_dlon, prev->trail_dlon, sizeof(ac->trail_dlon));
    return;
  }

  const auto fits = [](long v) { return v >= INT16_MIN && v <= INT16_MAX; };
  if (!fits(dlat) || !fits(dlon)) {
    return;  // jumped too far to be a real track; start over
  }
  ac->trail_dlat[0] = static_cast<int16_t>(dlat);
  ac->trail_dlon[0] = static_cast<int16_t>(dlon);
  size_t n = 1;
  for (size_t i = 0; i < prev->trail_count && n < kTrailPoints; ++i) {
    const long la = dlat + prev->trail_dlat[i];
    const long lo = dlon + prev->trail_dlon[i];
    if (!fits(la) || !fits(lo)) {
      break;
    }
    ac->trail_dlat[n] = static_cast<int16_t>(la);
    ac->trail_dlon[n] = static_cast<int16_t>(lo);
    ++n;
  }
  ac->trail_count = static_cast<uint8_t>(n);
}

}  // namespace

void init() {
#ifdef ARDUINO
  if (s_mutex == nullptr) {
    s_mutex = xSemaphoreCreateMutex();
  }
#endif
}

size_t aircraftCount() { return s_aircraft_count; }

unsigned long lastUpdateMs() {
  lock();
  const auto updated = s_last_update_ms;
  unlock();
  return updated;
}

void invalidateSnapshot() {
  lock();
  s_last_update_ms = 0;
  s_aircraft_count = 0;
  unlock();
}

void buildFilter(JsonDocument& filter) {
  JsonObject f = filter["ac"].add<JsonObject>();
  for (const char* key :
       {"lat", "lon", "true_heading", "mag_heading", "track", "dir", "gs",
        "tas", "ias", "alt_baro", "alt_geom", "baro_rate", "geom_rate",
        "seen_pos", "r", "flight", "hex", "t", "category", "dbFlags", "squawk",
        "emergency"}) {
    f[key] = true;
  }
#if PLANE_RADAR_TYPE_ICONS
  f["desc"] = true;
#endif
}

size_t parseAircraft(JsonArray ac, Aircraft* out, size_t max_out,
                     const Filter& filter, double center_lat, double center_lon) {
  if (max_out == 0) return 0;
  const double lon_scale = std::cos(center_lat * 0.0174532925199433);
  const auto distance = [=](float lat, float lon) {
    const double dx = std::remainder(lon - center_lon, 360.0) * lon_scale;
    const double dy = lat - center_lat;
    return dx * dx + dy * dy;
  };
  const auto better = [&](const Aircraft& a, const Aircraft& b) {
    if ((a.emergency != 0) != (b.emergency != 0)) return a.emergency != 0;
    return distance(a.lat, a.lon) < distance(b.lat, b.lon);
  };
  size_t n = 0;
  if (ac.isNull()) {
    return 0;
  }
  for (JsonObject plane : ac) {
    if (!plane["lat"].is<float>() || !plane["lon"].is<float>()) {
      continue;
    }
    if (isSurfaceObject(plane)) continue;
    // dbFlags bit 0 = military (readsb / tar1090 aircraft database).
    const bool military = (plane["dbFlags"].as<unsigned>() & 1u) != 0;
    // Emergencies are always shown, whatever the filter.
    const uint8_t emergency = pickEmergency(plane);
    Aircraft candidate{};
    fillAltitude(&candidate, plane);
    if (!filter.passes(military, emergency, candidate.alt_ft)) {
      continue;
    }
    candidate.military = military;
    candidate.emergency = emergency;
    candidate.hex = parseHex(plane, candidate.non_icao);
    candidate.shape = pickShape(plane);
    candidate.trail_count = 0;

    candidate.lat = plane["lat"].as<float>();
    candidate.lon = plane["lon"].as<float>();
    if (!std::isfinite(candidate.lat) || !std::isfinite(candidate.lon) ||
        std::fabs(candidate.lat) > 90.0f || std::fabs(candidate.lon) > 180.0f) {
      continue;
    }
    candidate.nose_deg = pickNoseHeading(plane);
    candidate.track_deg = pickTrackHeading(plane);
    candidate.gs_knots = pickGroundSpeed(plane);

    // seen_pos: seconds since this position was measured. Use it as the
    // dead-reckoning age offset and drop fixes past the freshness limit.
    float seen_pos = 0.0f;
    readJsonFloat(plane, "seen_pos", &seen_pos);
    if (seen_pos < 0.0f) seen_pos = 0.0f;
    if (!std::isfinite(seen_pos) || seen_pos * 1000.0f > config::kAdsbStaleMs) continue;
    candidate.pos_age_ms = static_cast<uint32_t>(seen_pos * 1000.0f);

    fillTagFields(&candidate, plane);
    if (n < max_out) {
      out[n++] = candidate;
    } else {
      size_t worst = 0;
      for (size_t i = 1; i < n; ++i) {
        if (better(out[worst], out[i])) worst = i;
      }
      if (better(candidate, out[worst])) out[worst] = candidate;
    }
  }
  return n;
}

void publish(Aircraft* list, size_t count) {
  if (count > kMaxAircraft) {
    count = kMaxAircraft;
  }
  lock();
  for (size_t i = 0; i < count; ++i) {
    inheritTrail(&list[i], s_aircraft, s_aircraft_count);
  }
  for (size_t i = 0; i < count; ++i) {
    s_aircraft[i] = list[i];
  }
  s_aircraft_count = count;
  s_last_update_ms = millis();  // base time for dead-reckoning
  unlock();
}

const char* squawkText(uint8_t emergency) {
  switch (emergency) {
    case kSquawkHijack:
      return "7500";
    case kSquawkRadio:
      return "7600";
    case kSquawkGeneral:
      return "7700";
    default:
      return "";
  }
}

size_t alerts(Alert* out, size_t max_out) {
  size_t n = 0;
  lock();
  const unsigned long age = millis() - s_last_update_ms;
  for (size_t i = 0; i < s_aircraft_count && n < max_out &&
                     age <= config::kAdsbStaleMs; ++i) {
    if (s_aircraft[i].emergency != 0 &&
        s_aircraft[i].pos_age_ms <= config::kAdsbStaleMs - age) {
      memcpy(out[n].callsign, s_aircraft[i].callsign, sizeof(out[n].callsign));
      out[n].emergency = s_aircraft[i].emergency;
      ++n;
    }
  }
  unlock();
  return n;
}

size_t snapshotAircraft(Aircraft* out, size_t max_out,
                        unsigned long* out_last_update_ms) {
  lock();
  const size_t count =
      s_aircraft_count < max_out ? s_aircraft_count : max_out;
  for (size_t i = 0; i < count; ++i) {
    out[i] = s_aircraft[i];
  }
  if (out_last_update_ms != nullptr) {
    *out_last_update_ms = s_last_update_ms;
  }
  unlock();
  return count;
}

}  // namespace services::adsb
