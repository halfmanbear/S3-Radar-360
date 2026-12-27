#pragma once

#include <cstddef>

/**
 * Flight routes for the aircraft card, looked up by callsign at adsbdb.com.
 * Only on boards with PSRAM; elsewhere every lookup reports "unknown".
 */
namespace services::route {

struct Route {
  char from[4];        // IATA code, such as "LHR"
  char to[4];
  char from_city[24];  // such as "London"
  char to_city[24];
  char from_country[3];  // ISO 3166 alpha-2, such as "GB"; may be empty
  char to_country[3];
};

/** Create the cache lock. Call once at boot. */
void init();

/** Ask for a route (cheap; repeated calls for the same callsign are folded). */
void request(const char* callsign);

/** The cached route for `callsign`, if one is known. */
bool lookup(const char* callsign, Route* out);

/** Run one pending lookup. Called from the network worker. */
void poll();

}  // namespace services::route
