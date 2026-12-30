#pragma once

#include <cstddef>
#include <cstdint>

#include "services/adsb_client.h"
#include "ui/units.h"

namespace ui::radar {

/**
 * Range presets (label on ring 3 = ¾ of outer radius).
 *
 * Recommended for ADS-B on a small round display:
 *   5 km  — pattern / very local (airfield vicinity)
 *  10 km  — default; neighborhood spotting
 *  15 km  — wider local area
 *  25 km  — metro / regional picture
 *  50 km  — regional; drawn from a wide downloaded map (major
 *           features only) when it reaches, else from the world map
 *  100, 200 km — national; built-in world map (rivers at 100 km only)
 *
 * Outer radius (for aircraft math) is ring-3 distance ÷ 0.75.
 */
struct RangePreset {
  /** Distance shown on ring 3 (¾ of outer radius), always stored in km. */
  float ring3_km;
  float outer_km;
};

constexpr float kRing3ToOuterKm = 4.0f / 3.0f;

constexpr RangePreset kRangePresets[] = {
    {5.0f, 5.0f * kRing3ToOuterKm},
    {10.0f, 10.0f * kRing3ToOuterKm},
    {15.0f, 15.0f * kRing3ToOuterKm},
    {25.0f, 25.0f * kRing3ToOuterKm},
    {50.0f, 50.0f * kRing3ToOuterKm},
    {100.0f, 100.0f * kRing3ToOuterKm},
    {200.0f, 200.0f * kRing3ToOuterKm},
};

/** Up to this outer radius the stored map is drawn with all its detail. */
constexpr float kMapMaxOuterKm = 40.0f;
/**
 * Up to this outer radius a wide stored map (one that reaches past the screen
 * edge) is still drawn, with its minor features left out; beyond it, or for a
 * map that does not reach, the built-in world map is used.
 */
constexpr float kMapWideMaxOuterKm = 70.0f;
/** Up to this outer radius the world map also draws rivers and minor lakes. */
constexpr float kWorldDetailMaxOuterKm = 140.0f;
/** Beyond this outer radius runways are too small to draw. */
constexpr float kRunwaysMaxOuterKm = 70.0f;

constexpr size_t kRangePresetCount =
    sizeof(kRangePresets) / sizeof(kRangePresets[0]);

/** Load saved range and distance units from flash. Call once after boot. */
void rangeInit();
/** Cycle preset and save to flash. */
void rangeNext();
/** Select a preset by index and save to flash; false if out of range. */
bool rangeSet(uint8_t index);
const RangePreset& rangeCurrent();
uint8_t rangeIndex();
/** ADSB fetch radius (km): scaled to screen edge so beyond-ring dots have data. */
float fetchRadiusKm();
/**
 * Time between feed requests. The wide ranges bring replies of up to ~150 KB,
 * so they are fetched less often; aircraft move smoothly in between anyway.
 */
unsigned long fetchIntervalMs();
/** Age after which the aircraft list is too old to draw; longer on the wide
 *  ranges, whose refreshes are further apart. */
unsigned long staleMs();
/** Age after which a refresh is overdue (the badge then says CACHED). */
unsigned long overdueMs();

bool useMiles();
bool showRunways();
/** true = draw (and fetch) only aircraft flagged military by the ADS-B feed. */
bool militaryOnly();
void setUseMiles(bool on);
void setShowRunways(bool on);
void setMilitaryOnly(bool on);
/** Ground aircraft (drawn orange); off by default. */
bool showGround();
void setShowGround(bool on);
/** Altitude limits in feet, 0 = none. Saved clamped to 0..60000. */
int32_t minAltFt();
int32_t maxAltFt();
void setMinAltFt(long ft);
void setMaxAltFt(long ft);
/** Most aircraft drawn (nearest first), 1..kMaxAircraft. */
uint8_t maxAircraft();
void setMaxAircraft(long count);
/** Military-only, ground and altitude settings as one filter. */
services::adsb::Filter aircraftFilter();
units::Alt altUnit();
units::Speed speedUnit();
void setAltUnit(long unit);
void setSpeedUnit(long unit);
/** What is drawn for each aircraft (bit mask, stored in NVS). */
enum AircraftShow : uint8_t {
  kShowCallsign = 1 << 0,
  kShowType = 1 << 1,
  kShowAltitude = 1 << 2,
  kShowSpeedLine = 1 << 3,  // the line ahead of the aircraft
  kShowTrail = 1 << 4,      // the dots behind it
  kAircraftShowAll = 0x1F,
};
bool adaptiveLabels();
void setAdaptiveLabels(bool on);
uint8_t aircraftShow();
void setAircraftShow(uint8_t mask);

/** Map layer switches: bit mask of ui::map::Toggle. */
uint8_t mapLayers();
void setMapLayers(uint8_t mask);
void saveMilitaryFromPortal(const char* checkbox_value);
/** WiFi portal checkbox: "T" = miles, otherwise km. */
void saveMilesFromPortal(const char* checkbox_value);
void saveRunwaysFromPortal(const char* checkbox_value);
void formatRing3Label(char* buf, size_t len, float ring3_km, bool use_miles);
void formatCurrentRing3Label(char* buf, size_t len);
/** Reset distance units to km (e.g. with WiFi credential wipe). */
void unitsReset();

}  // namespace ui::radar
