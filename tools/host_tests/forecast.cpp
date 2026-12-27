#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "services/forecast.h"

using namespace services::forecast;

int main() {
  const char body[] = R"({"current":{"temperature_2m":10.8,"apparent_temperature":7.8,
    "precipitation":0.03,"relative_humidity_2m":90,"cloud_cover":100,"wind_speed_10m":19.1,
    "wind_direction_10m":239,"wind_gusts_10m":34.6,"pressure_msl":1017.6,"visibility":14580.0,
    "weather_code":51,"is_day":0},
    "daily":{"time":["2026-12-27","2026-12-28","2026-12-29"],"weather_code":[0,95,73],
    "temperature_2m_max":[11.4,-0.6,11.3],"temperature_2m_min":[5.1,-5.4,5.3],
    "precipitation_probability_max":[0,null,75]}})";
  Data d{};
  assert(parse(body, strlen(body), &d));
  assert(d.valid && !d.is_day && d.sky == Sky::Drizzle);
  assert(std::fabs(d.temp_c - 10.8f) < 0.01f && d.humidity_pct == 90 && d.cloud_pct == 100);
  assert(d.wind_from_deg == 239 && d.visibility_m > 14000);
  assert(d.days[0].weekday == 0 && d.days[1].weekday == 1 && d.days[2].weekday == 2);
  assert(d.days[0].sky == Sky::Clear && d.days[1].sky == Sky::Storm && d.days[2].sky == Sky::Snow);
  assert(d.days[0].hi_c == 11 && d.days[1].hi_c == -1 && d.days[1].lo_c == -5);
  assert(d.days[0].rain_pct == 0 && d.days[1].rain_pct == -1 && d.days[2].rain_pct == 75);
  assert(skyFor(2) == Sky::PartCloud && skyFor(3) == Sky::Cloud && skyFor(45) == Sky::Fog);
  assert(skyFor(63) == Sky::Rain && skyFor(81) == Sky::Rain && skyFor(86) == Sky::Snow);
  assert(!parse("{}", 2, &d));
  assert(!parse("not json", 8, &d));
  std::puts("forecast ok");
  return 0;
}
