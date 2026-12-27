#pragma once

#include "data/aircraft_icons.h"
#include <cstddef>
#include <cstdint>

namespace services::adsb {

/** Previous position fixes kept per aircraft (one per fetch) for the trail. */
constexpr size_t kTrailPoints = 8;
/** Trail offsets are stored in units of 1/kTrailUnitsPerDeg degrees (~5.5 m). */
constexpr float kTrailUnitsPerDeg = 20000.0f;

constexpr int32_t kAltUnknown = INT32_MIN;
constexpr int32_t kAltGround = INT32_MIN + 1;

struct Aircraft {
  float lat;
  float lon;
  float nose_deg;
  float track_deg;
  float gs_knots;
  /** Age of the position fix at fetch time (ms), from the feed's seen_pos.
   *  Added to the elapsed time when dead-reckoning so the drawn position
   *  reflects the estimated current location, not the already-stale fix. */
  uint32_t pos_age_ms;
  /** ICAO 24-bit address (0 if the feed gave none); matches aircraft across fetches. */
  uint32_t hex;
  /** Barometric (or geometric) altitude in feet, kAltGround or kAltUnknown. */
  int32_t alt_ft;
  /** Climb / descent rate in ft/min (0 if unknown). */
  int16_t vrate_fpm;
  /** Older fixes relative to lat/lon, newest first. */
  int16_t trail_dlat[kTrailPoints];
  int16_t trail_dlon[kTrailPoints];
  uint8_t trail_count;
  /** data::aircraft_icons::Shape, picked from the ADS-B emitter category. */
  uint8_t shape;
  /** Feed database flag (dbFlags bit 0): operated by a military. */
  bool military;
  bool non_icao;
  /** Emergency squawk: 0 none, else kSquawkHijack / kSquawkRadio / kSquawkGeneral. */
  uint8_t emergency;
  char callsign[9];
  char registration[17];
  char type[5];
  char alt[12];
  /** Transponder code, such as "7000" ("" if the feed gave none). */
  char squawk[5];
#if PLANE_RADAR_TYPE_ICONS
  /** Full type name from the feed's database, such as "AIRBUS A-320neo". */
  char desc[28];
#endif
};

constexpr uint8_t kSquawkHijack = 1;   // 7500
constexpr uint8_t kSquawkRadio = 2;    // 7600
constexpr uint8_t kSquawkGeneral = 3;  // 7700
/** "7500" / "7600" / "7700" for a non-zero Aircraft::emergency. */
const char* squawkText(uint8_t emergency);

constexpr size_t kMaxAircraft = 64;

/** Which aircraft are kept. Emergencies always pass. */
struct Filter {
  bool military_only = false;
  bool show_ground = false;
  /** Feet; 0 = no limit. Aircraft of unknown altitude always pass. */
  int32_t min_alt_ft = 0;
  int32_t max_alt_ft = 0;

  bool operator==(const Filter& o) const {
    return military_only == o.military_only && show_ground == o.show_ground &&
           min_alt_ft == o.min_alt_ft && max_alt_ft == o.max_alt_ft;
  }
  bool operator!=(const Filter& o) const { return !(*this == o); }

  bool passes(bool military, uint8_t emergency, int32_t alt_ft) const {
    if (emergency != 0) return true;
    if (military_only && !military) return false;
    if (alt_ft == kAltGround) return show_ground;
    if (alt_ft == kAltUnknown) return true;
    if (min_alt_ft > 0 && alt_ft < min_alt_ft) return false;
    if (max_alt_ft > 0 && alt_ft > max_alt_ft) return false;
    return true;
  }
};

/** An aircraft currently declaring an emergency. */
struct Alert {
  char callsign[9];
  uint8_t emergency;
};
/** Copy the current emergencies (thread safe). Returns how many. */
size_t alerts(Alert* out, size_t max_out);

/** Health of the data feed, for the web page. */
struct FetchStats {
  const char* source;       // name of the feed in use
  uint32_t last_fetch_ms;   // duration of the last request
  uint32_t ok_count;
  uint32_t fail_count;
  int last_status;          // HTTP status (or negative client error) of the last request
};
FetchStats stats();

/** Create the internal lock. Call once before any fetch/snapshot. */
void init();

/**
 * Copy the current aircraft into `out` (up to `max_out`) and report the fetch
 * timestamp, all under a lock — safe to call from a different thread than the
 * one running fetchUpdate(). Returns the number copied.
 */
size_t snapshotAircraft(Aircraft* out, size_t max_out,
                        unsigned long* out_last_update_ms);

size_t aircraftCount();

/**
 * millis() timestamp of the last successful fetch (0 before the first). The
 * stored lat/lon are the values as of this time; callers can dead-reckon
 * newer positions from track_deg/gs_knots and the elapsed time.
 */
unsigned long lastUpdateMs();

/** Hook invoked during long HTTP I/O (e.g. wifiLoop). Optional. */
using PollFn = void (*)();
void setPollFn(PollFn fn);

/** Main-loop side: publish changed query settings and wake the fetch task. */
void syncFetchSettings();
/** Fetch-task side: sleep up to interval_ms, or less if a refresh was requested. */
void waitForNextFetch(unsigned long interval_ms);

/** Prepare the query handoff before starting the fetch task. */
bool initFetchSettings();
/** Fetch using the latest query snapshot. */
bool fetchUpdate();
void invalidateSnapshot();

}  // namespace services::adsb
