#include "services/adsb_store.h"

#include <Arduino.h>

#ifdef ARDUINO
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

#include <algorithm>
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
  if (strcmp(c, "B1") == 0) return icons::kShapeGlider;
  if (strcmp(c, "A5") == 0) return icons::kShapeWide;  // heavy, > 300000 lb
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
  copyJsonStringTrimmed(plane, "desc", ac->desc, sizeof(ac->desc));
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
  f["desc"] = true;
}

namespace {

/**
 * Checks that drop a plane outright, and the fields the choice needs.
 * Returns false for planes that are never shown.
 */
bool admit(const JsonObject& plane, const Filter& filter, Aircraft* c) {
  if (!plane["lat"].is<float>() || !plane["lon"].is<float>()) return false;
  if (isSurfaceObject(plane)) return false;
  // dbFlags bit 0 = military (readsb / tar1090 aircraft database).
  c->military = (plane["dbFlags"].as<unsigned>() & 1u) != 0;
  // Emergencies are always shown, whatever the filter.
  c->emergency = pickEmergency(plane);
  fillAltitude(c, plane);
  if (!filter.passes(c->military, c->emergency, c->alt_ft)) return false;
  c->lat = plane["lat"].as<float>();
  c->lon = plane["lon"].as<float>();
  if (!std::isfinite(c->lat) || !std::isfinite(c->lon) || std::fabs(c->lat) > 90.0f ||
      std::fabs(c->lon) > 180.0f) {
    return false;
  }
  // seen_pos: seconds since this position was measured. Use it as the
  // dead-reckoning age offset and drop fixes past the freshness limit.
  float seen_pos = 0.0f;
  readJsonFloat(plane, "seen_pos", &seen_pos);
  if (seen_pos < 0.0f) seen_pos = 0.0f;
  if (!std::isfinite(seen_pos) || seen_pos * 1000.0f > config::kAdsbStaleMs) return false;
  c->pos_age_ms = static_cast<uint32_t>(seen_pos * 1000.0f);
  return true;
}

/** A plane that passed admit(), waiting for the choice of which to keep. */
struct Pick {
  uint16_t index;  // position in the feed's array
  uint8_t rank;    // 0 emergency, 1 military, 2 the rest
  uint8_t cell;    // bearing sector * kBands + distance band
  float d2;        // squared distance (degrees, longitude scaled)
};
constexpr size_t kMaxPicks = 512;
constexpr int kSectors = 8;
/** Distance bands of equal area, so every cell covers the same ground. */
constexpr int kBands = 4;
constexpr int kCells = kSectors * kBands;
// Only the fetch task parses; static keeps ~6 KB off its stack.
Pick s_picks[kMaxPicks];
uint16_t s_chosen[kMaxAircraft];

}  // namespace

size_t parseAircraft(JsonArray ac, Aircraft* out, size_t max_out,
                     const Filter& filter, double center_lat, double center_lon) {
  if (max_out > kMaxAircraft) max_out = kMaxAircraft;
  if (max_out == 0 || ac.isNull()) return 0;
  const double lon_scale = std::cos(center_lat * 0.0174532925199433);

  const bool fits = ac.size() <= max_out;
  // Pass 1: every plane that may be shown, with its rank and place.
  size_t picks = 0;
  float max_d2 = 0.0f;
  uint16_t index = 0;
  for (JsonObject plane : ac) {
    const uint16_t at = index++;
    Aircraft c{};
    if (!admit(plane, filter, &c)) continue;
    if (fits) {
      s_picks[picks++] = {at, 0, 0, 0};
      continue;
    }
    const double dx = std::remainder(c.lon - center_lon, 360.0) * lon_scale;
    const double dy = c.lat - center_lat;
    Pick pick{at, static_cast<uint8_t>(c.emergency ? 0 : c.military ? 1 : 2), 0,
              static_cast<float>(dx * dx + dy * dy)};
    double bearing = std::atan2(dx, dy);  // 0 = north, clockwise
    if (bearing < 0) bearing += 2 * 3.14159265358979;
    const int sector = std::min(kSectors - 1, static_cast<int>(bearing * kSectors /
                                                                (2 * 3.14159265358979)));
    pick.cell = static_cast<uint8_t>(sector * kBands);  // band added once max_d2 is known
    if (pick.rank == 2) max_d2 = std::max(max_d2, pick.d2);
    if (picks < kMaxPicks) {
      s_picks[picks++] = pick;
    } else if (pick.rank < 2) {
      // Full: an emergency or military plane displaces an ordinary one.
      for (size_t i = picks; i-- > 0;) {
        if (s_picks[i].rank == 2) {
          s_picks[i] = pick;
          break;
        }
      }
    }
  }
  size_t n = 0;
  if (picks <= max_out) {
    // Already in feed order. No ranking, cell queues or second sort needed.
    for (; n < picks; ++n) s_chosen[n] = s_picks[n].index;
  } else {
    for (size_t i = 0; i < picks; ++i) {
      Pick& p = s_picks[i];
      if (p.rank != 2 || max_d2 <= 0.0f) continue;
      p.cell += static_cast<uint8_t>(std::min(kBands - 1, static_cast<int>(kBands * p.d2 / max_d2)));
    }

    // Choose: emergencies, then military, nearest first; then the rest spread
    // evenly, one from each cell in turn, nearest first within a cell.
    std::sort(s_picks, s_picks + picks, [](const Pick& a, const Pick& b) {
      if (a.rank != b.rank) return a.rank < b.rank;
      if (a.rank == 2 && a.cell != b.cell) return a.cell < b.cell;
      return a.d2 < b.d2;
    });
    size_t i = 0;
    for (; i < picks && s_picks[i].rank < 2 && n < max_out; ++i) s_chosen[n++] = s_picks[i].index;
    while (i < picks && s_picks[i].rank < 2) ++i;
    size_t next[kCells];
    size_t stop[kCells];
    for (int c = 0; c < kCells; ++c) next[c] = stop[c] = 0;
    for (size_t k = picks; k-- > i;) {
      next[s_picks[k].cell] = k;
      if (stop[s_picks[k].cell] == 0) stop[s_picks[k].cell] = k + 1;  // k + 1 >= 1
    }
    for (bool progress = true; progress && n < max_out;) {
      progress = false;
      for (int band = 0; band < kBands && n < max_out; ++band) {
        for (int sector = 0; sector < kSectors && n < max_out; ++sector) {
          const int c = sector * kBands + band;
          if (next[c] < stop[c]) {
            s_chosen[n++] = s_picks[next[c]++].index;
            progress = true;
          }
        }
      }
    }
    std::sort(s_chosen, s_chosen + n);
  }

  // Pass 2: full records for the chosen planes, in feed order.
  size_t filled = 0;
  index = 0;
  for (JsonObject plane : ac) {
    if (filled >= n) break;
    if (index++ != s_chosen[filled]) continue;
    Aircraft& c = out[filled++];
    c = Aircraft{};
    admit(plane, filter, &c);
    c.hex = parseHex(plane, c.non_icao);
    c.shape = pickShape(plane);
    c.trail_count = 0;
    c.nose_deg = pickNoseHeading(plane);
    c.track_deg = pickTrackHeading(plane);
    c.gs_knots = pickGroundSpeed(plane);
    fillTagFields(&c, plane);
  }
  return filled;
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
