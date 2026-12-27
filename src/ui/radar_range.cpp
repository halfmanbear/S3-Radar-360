#include "ui/radar_range.h"

#include "config.h"
#include "ui/map_layer.h"
#include "ui/radar_theme.h"

#include <Arduino.h>
#include <Preferences.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ui::radar {

namespace {

constexpr char kPrefsNamespace[] = "planeradar";
constexpr char kPrefsRangeKey[] = "rangeIdx";
constexpr char kPrefsMilesKey[] = "useMiles";
constexpr char kPrefsRunwaysKey[] = "showRwys";
constexpr char kPrefsMilitaryKey[] = "milOnly";
constexpr char kPrefsMapLayersKey[] = "mapLayers";
constexpr char kPrefsAircraftShowKey[] = "acShow";
constexpr uint8_t kDefaultRangeIndex = 1;  // 10 km ring
constexpr float kKmPerMile = 1.609344f;

Preferences s_prefs;
uint8_t s_range_index = kDefaultRangeIndex;
bool s_use_miles = false;
bool s_show_runways = true;
bool s_military_only = false;
uint8_t s_map_layers = ui::map::kToggleDefault;
bool s_adaptive = true;
uint8_t s_aircraft_show = kAircraftShowAll;
bool s_show_ground = false;
int32_t s_min_alt_ft = 0;
int32_t s_max_alt_ft = 0;
uint8_t s_max_aircraft = services::adsb::kMaxAircraft;
uint8_t s_alt_unit = 0;
uint8_t s_speed_unit = 0;
constexpr long kAltLimitMaxFt = 60000;

const char* const kFilterKeys[] = {"showGnd", "minAlt", "maxAlt", "maxAc", "altUnit", "spdUnit"};

void storeByte(const char* key, uint8_t value) {
  if (!s_prefs.begin(kPrefsNamespace, false)) return;
  s_prefs.putUChar(key, value);
  s_prefs.end();
}

void storeInt(const char* key, int32_t value) {
  if (!s_prefs.begin(kPrefsNamespace, false)) return;
  s_prefs.putInt(key, value);
  s_prefs.end();
}

int32_t clampAlt(long ft) {
  return static_cast<int32_t>(ft < 0 ? 0 : ft > kAltLimitMaxFt ? kAltLimitMaxFt : ft);
}

uint8_t clampCount(long n) {
  const long hi = static_cast<long>(services::adsb::kMaxAircraft);
  return static_cast<uint8_t>(n < 1 ? 1 : n > hi ? hi : n);
}

void saveMilitaryOnly() {
  if (!s_prefs.begin(kPrefsNamespace, false)) {
    return;
  }
  s_prefs.putBool(kPrefsMilitaryKey, s_military_only);
  s_prefs.end();
}

void saveRangeIndex() {
  if (!s_prefs.begin(kPrefsNamespace, false)) {
    return;
  }
  s_prefs.putUChar(kPrefsRangeKey, s_range_index);
  s_prefs.end();
}

void saveUseMiles() {
  if (!s_prefs.begin(kPrefsNamespace, false)) {
    return;
  }
  s_prefs.putBool(kPrefsMilesKey, s_use_miles);
  s_prefs.end();
}

void saveShowRunways() {
  if (!s_prefs.begin(kPrefsNamespace, false)) {
    return;
  }
  s_prefs.putBool(kPrefsRunwaysKey, s_show_runways);
  s_prefs.end();
}

bool portalCheckboxChecked(const char* value) {
  if (value == nullptr || value[0] == '\0') {
    return false;
  }
  // WiFiManager checkbox submits its value= attribute ("T", or "F" if we prefilled F).
  if ((value[0] == 'T' || value[0] == 't' || value[0] == 'F' || value[0] == 'f') &&
      value[1] == '\0') {
    return true;
  }
  return strcmp(value, "on") == 0;
}

}  // namespace

void rangeInit() {
  if (!s_prefs.begin(kPrefsNamespace, false)) {
    return;
  }
  const uint8_t saved = s_prefs.getUChar(kPrefsRangeKey, kDefaultRangeIndex);
  s_range_index =
      (saved < kRangePresetCount) ? saved : kDefaultRangeIndex;
  s_use_miles = s_prefs.getBool(kPrefsMilesKey, false);
  s_show_runways = s_prefs.getBool(kPrefsRunwaysKey, true);
  s_military_only = s_prefs.getBool(kPrefsMilitaryKey, false);
  s_map_layers = s_prefs.getUChar(kPrefsMapLayersKey, ui::map::kToggleDefault) &
                 ui::map::kToggleAll;
  s_adaptive = s_prefs.getBool("adaptive", true);
  s_aircraft_show =
      s_prefs.getUChar(kPrefsAircraftShowKey, kAircraftShowAll) & kAircraftShowAll;
  s_show_ground = s_prefs.getUChar("showGnd", 0) != 0;
  s_min_alt_ft = clampAlt(s_prefs.getInt("minAlt", 0));
  s_max_alt_ft = clampAlt(s_prefs.getInt("maxAlt", 0));
  s_max_aircraft = clampCount(s_prefs.getUChar("maxAc", services::adsb::kMaxAircraft));
  s_alt_unit = s_prefs.getUChar("altUnit", 0) % units::kAltCount;
  s_speed_unit = s_prefs.getUChar("spdUnit", 0) % units::kSpeedCount;
  s_prefs.end();
}

void rangeNext() {
  s_range_index = static_cast<uint8_t>((s_range_index + 1) % kRangePresetCount);
  saveRangeIndex();
}

bool rangeSet(uint8_t index) {
  if (index >= kRangePresetCount) {
    return false;
  }
  if (index != s_range_index) {
    s_range_index = index;
    saveRangeIndex();
  }
  return true;
}

const RangePreset& rangeCurrent() { return kRangePresets[s_range_index]; }

uint8_t rangeIndex() { return s_range_index; }

float fetchRadiusKm() {
  const float outer_km = rangeCurrent().outer_km;
  const float screen_r_px =
      static_cast<float>(kCenterX - kBeyondRingScreenMarginPx);
  return outer_km * (screen_r_px / static_cast<float>(kGridOuterRadius));
}

unsigned long fetchIntervalMs() {
  const float outer_km = rangeCurrent().outer_km;
  if (outer_km > 100.0f) return 15000;  // 200 km
  if (outer_km > 40.0f) return 10000;   // 50 and 100 km
  return config::kAdsbFetchIntervalMs;
}

unsigned long staleMs() {
  return config::kAdsbStaleMs + 2 * (fetchIntervalMs() - config::kAdsbFetchIntervalMs);
}

unsigned long overdueMs() {
  // Interval, plus the request timeout (20 s from 50 km, else 6 s), plus slack.
  const bool wide = rangeCurrent().outer_km > 40.0f;
  return fetchIntervalMs() + (wide ? 24000UL : 10000UL);
}

bool useMiles() { return s_use_miles; }

bool showRunways() { return s_show_runways; }

bool militaryOnly() { return s_military_only; }

bool adaptiveLabels() { return s_adaptive; }

bool showGround() { return s_show_ground; }

void setShowGround(bool on) {
  if (on == s_show_ground) return;
  s_show_ground = on;
  storeByte("showGnd", on);
}

int32_t minAltFt() { return s_min_alt_ft; }
int32_t maxAltFt() { return s_max_alt_ft; }

void setMinAltFt(long ft) {
  if (clampAlt(ft) == s_min_alt_ft) return;
  s_min_alt_ft = clampAlt(ft);
  storeInt("minAlt", s_min_alt_ft);
}

void setMaxAltFt(long ft) {
  if (clampAlt(ft) == s_max_alt_ft) return;
  s_max_alt_ft = clampAlt(ft);
  storeInt("maxAlt", s_max_alt_ft);
}

uint8_t maxAircraft() { return s_max_aircraft; }

void setMaxAircraft(long count) {
  if (clampCount(count) == s_max_aircraft) return;
  s_max_aircraft = clampCount(count);
  storeByte("maxAc", s_max_aircraft);
}

services::adsb::Filter aircraftFilter() {
  services::adsb::Filter f;
  f.military_only = s_military_only;
  f.show_ground = s_show_ground;
  f.min_alt_ft = s_min_alt_ft;
  f.max_alt_ft = s_max_alt_ft;
  return f;
}

units::Alt altUnit() { return static_cast<units::Alt>(s_alt_unit); }
units::Speed speedUnit() { return static_cast<units::Speed>(s_speed_unit); }

void setAltUnit(long unit) {
  if (unit < 0 || unit >= units::kAltCount || unit == s_alt_unit) return;
  s_alt_unit = static_cast<uint8_t>(unit);
  storeByte("altUnit", s_alt_unit);
}

void setSpeedUnit(long unit) {
  if (unit < 0 || unit >= units::kSpeedCount || unit == s_speed_unit) return;
  s_speed_unit = static_cast<uint8_t>(unit);
  storeByte("spdUnit", s_speed_unit);
}

void setAdaptiveLabels(bool on) {
  if (on == s_adaptive) return;
  s_adaptive = on;
  if (s_prefs.begin(kPrefsNamespace, false)) {
    s_prefs.putBool("adaptive", on);
    s_prefs.end();
  }
}

uint8_t aircraftShow() { return s_aircraft_show; }

void setAircraftShow(uint8_t mask) {
  mask &= kAircraftShowAll;
  if (mask == s_aircraft_show) {
    return;
  }
  s_aircraft_show = mask;
  if (s_prefs.begin(kPrefsNamespace, false)) {
    s_prefs.putUChar(kPrefsAircraftShowKey, s_aircraft_show);
    s_prefs.end();
  }
}

uint8_t mapLayers() { return s_map_layers; }

void setMapLayers(uint8_t mask) {
  mask &= ui::map::kToggleAll;
  if (mask == s_map_layers) {
    return;
  }
  s_map_layers = mask;
  if (s_prefs.begin(kPrefsNamespace, false)) {
    s_prefs.putUChar(kPrefsMapLayersKey, s_map_layers);
    s_prefs.end();
  }
}

void setUseMiles(bool on) {
  if (on == s_use_miles) {
    return;
  }
  s_use_miles = on;
  saveUseMiles();
  Serial.printf("Distance units: %s\n", s_use_miles ? "miles" : "km");
}

void setShowRunways(bool on) {
  if (on == s_show_runways) {
    return;
  }
  s_show_runways = on;
  saveShowRunways();
  Serial.printf("Runway overlay: %s\n", s_show_runways ? "on" : "off");
}

void setMilitaryOnly(bool on) {
  if (on == s_military_only) {
    return;
  }
  s_military_only = on;
  saveMilitaryOnly();
  Serial.printf("Aircraft filter: %s\n", s_military_only ? "military only" : "all");
}

void saveMilesFromPortal(const char* checkbox_value) {
  setUseMiles(portalCheckboxChecked(checkbox_value));
}

void saveRunwaysFromPortal(const char* checkbox_value) {
  setShowRunways(portalCheckboxChecked(checkbox_value));
}

void saveMilitaryFromPortal(const char* checkbox_value) {
  setMilitaryOnly(portalCheckboxChecked(checkbox_value));
}

void formatRing3Label(char* buf, size_t len, float ring3_km, bool use_miles) {
  if (use_miles) {
    const int mi = static_cast<int>(lroundf(ring3_km / kKmPerMile));
    snprintf(buf, len, "%dmi", mi);
  } else {
    const int km = static_cast<int>(lroundf(ring3_km));
    snprintf(buf, len, "%dkm", km);
  }
}

void formatCurrentRing3Label(char* buf, size_t len) {
  formatRing3Label(buf, len, rangeCurrent().ring3_km, s_use_miles);
}

void unitsReset() {
  s_use_miles = false;
  s_show_runways = true;
  s_military_only = false;
  s_map_layers = ui::map::kToggleDefault;
  s_aircraft_show = kAircraftShowAll;
  s_adaptive = true;
  s_show_ground = false;
  s_min_alt_ft = 0;
  s_max_alt_ft = 0;
  s_max_aircraft = services::adsb::kMaxAircraft;
  s_alt_unit = 0;
  s_speed_unit = 0;
  if (s_prefs.begin(kPrefsNamespace, false)) {
    for (const char* key : kFilterKeys) s_prefs.remove(key);
    s_prefs.remove(kPrefsAircraftShowKey);
    s_prefs.remove("adaptive");
    s_prefs.remove(kPrefsMapLayersKey);
    s_prefs.remove(kPrefsMilesKey);
    s_prefs.remove(kPrefsRunwaysKey);
    s_prefs.remove(kPrefsMilitaryKey);
    s_prefs.end();
  }
}

}  // namespace ui::radar
