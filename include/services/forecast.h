#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>

/**
 * Current conditions and a 3-day forecast for the weather page, from
 * Open-Meteo (no key). Only on boards with PSRAM; elsewhere nothing is known.
 * Values are metric, as Open-Meteo sends them; the display converts.
 */
namespace services::forecast {

constexpr int kDays = 3;

/** A weather icon, from the WMO weather code. */
enum class Sky : uint8_t { Clear, PartCloud, Cloud, Fog, Drizzle, Rain, Snow, Storm };

Sky skyFor(int wmo_code);

struct Day {
  Sky sky;
  uint8_t weekday;   // 0 = Sunday
  int8_t hi_c, lo_c;
  int8_t rain_pct;   // -1 when not given
};

struct Data {
  bool valid;
  bool is_day;
  Sky sky;
  float temp_c, feels_c, precip_mm;
  int8_t humidity_pct, cloud_pct;  // -1 when not given
  float wind_kmh, gust_kmh;
  int16_t wind_from_deg;           // -1 when not given
  float pressure_hpa;              // 0 when not given
  float visibility_m;              // < 0 when not given
  Day days[kDays];
};

/** Parse an Open-Meteo /v1/forecast answer. */
bool parse(const char* body, size_t len, Data* out);

/** Create the lock. Call once at boot. */
void init();

/** Keep the forecast fresh for this place while the weather is in use. */
void request(float lat, float lon);

/** The newest forecast, if one has arrived. */
bool snapshot(Data* out);

/** Run one due fetch. Called from the network worker. */
void poll();

}  // namespace services::forecast
