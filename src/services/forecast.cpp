#include "services/performance.h"
#include "services/forecast.h"

#include <ArduinoJson.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace services::forecast {

Sky skyFor(int code) {
  if (code <= 1) return Sky::Clear;
  if (code == 2) return Sky::PartCloud;
  if (code == 3) return Sky::Cloud;
  if (code == 45 || code == 48) return Sky::Fog;
  if (code >= 51 && code <= 57) return Sky::Drizzle;
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return Sky::Snow;
  if (code >= 95) return Sky::Storm;
  return Sky::Rain;  // 61-67, 80-82
}

namespace {

int8_t percent(JsonVariantConst v) {
  return v.is<float>() ? static_cast<int8_t>(lroundf(fminf(100.0f, fmaxf(0.0f, v.as<float>())))) : -1;
}

int8_t wholeCelsius(JsonVariantConst v) {
  return static_cast<int8_t>(lroundf(fminf(60.0f, fmaxf(-60.0f, v | 0.0f))));
}

/** Day of the week (0 = Sunday) of "YYYY-MM-DD"; Sakamoto's method. */
int weekday(const char* date) {
  int y = 0, m = 0, d = 0;
  if (!date || sscanf(date, "%d-%d-%d", &y, &m, &d) != 3 || m < 1 || m > 12) return 0;
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) --y;
  return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

}  // namespace

bool parse(const char* body, size_t len, Data* out) {
  JsonDocument doc;
  if (deserializeJson(doc, body, len)) return false;
  JsonObjectConst now = doc["current"];
  JsonObjectConst daily = doc["daily"];
  if (now.isNull() || !now["temperature_2m"].is<float>()) return false;
  Data d{};
  d.is_day = (now["is_day"] | 1) != 0;
  d.sky = skyFor(now["weather_code"] | 0);
  d.temp_c = now["temperature_2m"] | 0.0f;
  d.feels_c = now["apparent_temperature"] | d.temp_c;
  d.precip_mm = now["precipitation"] | 0.0f;
  d.humidity_pct = percent(now["relative_humidity_2m"]);
  d.cloud_pct = percent(now["cloud_cover"]);
  d.wind_kmh = now["wind_speed_10m"] | 0.0f;
  d.gust_kmh = now["wind_gusts_10m"] | 0.0f;
  d.wind_from_deg = now["wind_direction_10m"].is<float>()
      ? static_cast<int16_t>(lroundf(now["wind_direction_10m"].as<float>())) % 360 : -1;
  d.pressure_hpa = now["pressure_msl"] | 0.0f;
  d.visibility_m = now["visibility"].is<float>() ? now["visibility"].as<float>() : -1.0f;
  for (int i = 0; i < kDays; ++i) {
    if (!daily["temperature_2m_max"][i].is<float>()) return false;
    Day& day = d.days[i];
    day.sky = skyFor(daily["weather_code"][i] | 0);
    day.weekday = static_cast<uint8_t>(weekday(daily["time"][i] | ""));
    day.hi_c = wholeCelsius(daily["temperature_2m_max"][i]);
    day.lo_c = wholeCelsius(daily["temperature_2m_min"][i]);
    day.rain_pct = percent(daily["precipitation_probability_max"][i]);
  }
  d.valid = true;
  *out = d;
  return true;
}

}  // namespace services::forecast

#if !defined(PLANE_RADAR_HOST)

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// The Arduino WiFiClientSecure library has a different header of the same name.
extern "C" esp_err_t esp_crt_bundle_attach(void* config);

namespace services::forecast {
namespace {

constexpr size_t kBodyLimit = 4096;
constexpr uint32_t kFreshMs = 15 * 60 * 1000;   // refetch after this
constexpr uint32_t kRetryMs = 2 * 60 * 1000;    // after a failure
constexpr uint32_t kWantedMs = 20 * 60 * 1000;  // stop when unused this long

SemaphoreHandle_t s_lock;
Data s_data;
float s_lat, s_lon;          // wanted place
float s_have_lat, s_have_lon;  // place of s_data
uint32_t s_wanted_ms;
uint32_t s_fetched_ms;
uint32_t s_tried_ms;
bool s_requested;
char* s_body;
size_t s_body_size;

esp_err_t onData(esp_http_client_event_t* event) {
  if (event->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
  if (s_body_size + event->data_len >= kBodyLimit) return ESP_FAIL;
  memcpy(s_body + s_body_size, event->data, event->data_len);
  s_body_size += event->data_len;
  return ESP_OK;
}

bool fetch(float lat, float lon, Data* out) {
  perf::Timer timer(perf::Forecast);
  if (!s_body) s_body = static_cast<char*>(heap_caps_malloc(kBodyLimit, MALLOC_CAP_SPIRAM));
  if (!s_body) return false;
  char url[420];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f"
           "&current=temperature_2m,apparent_temperature,precipitation,relative_humidity_2m,"
           "cloud_cover,wind_speed_10m,wind_direction_10m,wind_gusts_10m,pressure_msl,"
           "visibility,weather_code,is_day"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,"
           "precipitation_probability_max&forecast_days=3&timezone=auto",
           lat, lon);
  s_body_size = 0;
  esp_http_client_config_t config{};
  config.url = url;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.timeout_ms = 6000;
  config.event_handler = onData;
  config.user_agent = "PlaneRadar";
  auto client = esp_http_client_init(&config);
  if (!client) return false;
  const esp_err_t result = esp_http_client_perform(client);
  const int status = esp_http_client_get_status_code(client);
  esp_http_client_cleanup(client);
  return result == ESP_OK && status == 200 && parse(s_body, s_body_size, out);
}

}  // namespace

void init() {
  if (!s_lock) s_lock = xSemaphoreCreateMutex();
}

void request(float lat, float lon) {
  if (!s_lock) return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_lat = lat;
  s_lon = lon;
  s_wanted_ms = millis();
  s_requested = true;
  xSemaphoreGive(s_lock);
}

bool snapshot(Data* out) {
  if (!s_lock) return false;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  // Drop a forecast for another place (the location was changed).
  const bool here = s_data.valid && fabsf(s_have_lat - s_lat) < 0.05f &&
                    fabsf(s_have_lon - s_lon) < 0.05f;
  if (here) *out = s_data;
  xSemaphoreGive(s_lock);
  return here;
}

void poll() {
  if (!s_lock) return;
  const uint32_t now = millis();
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const float lat = s_lat, lon = s_lon;
  const bool wanted = s_requested && now - s_wanted_ms < kWantedMs;
  const bool moved = !s_data.valid || fabsf(s_have_lat - lat) >= 0.05f ||
                     fabsf(s_have_lon - lon) >= 0.05f;
  const bool due = wanted && (!s_tried_ms || now - s_tried_ms >= kRetryMs) &&
                   (moved || now - s_fetched_ms >= kFreshMs);
  xSemaphoreGive(s_lock);
  if (!due) return;
  s_tried_ms = now ? now : 1;
  Data fresh{};
  if (!fetch(lat, lon, &fresh)) return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_data = fresh;
  s_have_lat = lat;
  s_have_lon = lon;
  s_fetched_ms = millis();
  xSemaphoreGive(s_lock);
}

}  // namespace services::forecast

#else

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace services::forecast {

void init() {}
void request(float, float) {}

bool snapshot(Data* out) {
#ifdef PLANE_RADAR_HOST
  // Preview: C3_FORECAST=<file> holds a saved Open-Meteo answer.
  const char* path = std::getenv("C3_FORECAST");
  if (!path) return false;
  std::ifstream in(path);
  std::stringstream text;
  text << in.rdbuf();
  const std::string body = text.str();
  return parse(body.data(), body.size(), out);
#else
  (void)out;
  return false;
#endif
}

void poll() {}

}  // namespace services::forecast

#endif
