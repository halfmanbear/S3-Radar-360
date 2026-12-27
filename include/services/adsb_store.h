#pragma once

#include <ArduinoJson.h>

#include "services/adsb_client.h"

/** Feed parsing + shared aircraft buffer (no network code; also built on a PC). */
namespace services::adsb {

/** Fill `filter` so deserializeJson keeps only the fields the radar uses. */
void buildFilter(JsonDocument& filter);

/**
 * Convert the feed's "ac" array into Aircraft records, keeping up to `max_out`
 * of those that pass `filter`: emergencies first, then military aircraft
 * (nearest first), then the rest spread evenly over the area: one from each of
 * 32 equal-area cells (8 bearings x 4 distance bands) in turn, nearest first
 * within a cell. Returns the count.
 */
size_t parseAircraft(JsonArray ac, Aircraft* out, size_t max_out,
                     const Filter& filter, double center_lat, double center_lon);

/** Publish a parsed list atomically, carrying trails over from the last one. */
void publish(Aircraft* list, size_t count);

}  // namespace services::adsb
