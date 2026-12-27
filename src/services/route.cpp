#include "services/performance.h"
#include "services/route.h"

#include <cstring>

#if !defined(PLANE_RADAR_HOST)

#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <algorithm>
#include <cstdio>

// The Arduino WiFiClientSecure library has a different header of the same name.
extern "C" esp_err_t esp_crt_bundle_attach(void* config);

namespace services::route {
namespace {

constexpr size_t kCacheSize = 16;
constexpr size_t kBodyLimit = 4096;
constexpr uint32_t kKnownMs = 30 * 60 * 1000;    // keep a found or unknown route
constexpr uint32_t kRetryMs = 2 * 60 * 1000;     // after a network failure
constexpr uint32_t kSpacingMs = 2000;            // between lookups

enum class State : uint8_t { Empty, Pending, Found, Unknown, Failed };

struct Entry {
  char callsign[9];
  State state;
  uint32_t stamp;
  Route route;
};

SemaphoreHandle_t s_lock;
Entry s_cache[kCacheSize];
char* s_body;
size_t s_body_size;

bool validCallsign(const char* s) {
  const size_t n = strlen(s);
  if (n == 0 || n >= sizeof(Entry::callsign)) return false;
  for (size_t i = 0; i < n; ++i) {
    const char c = s[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
  }
  return true;
}

Entry* findLocked(const char* callsign) {
  for (auto& e : s_cache) {
    if (e.state != State::Empty && strcmp(e.callsign, callsign) == 0) return &e;
  }
  return nullptr;
}

bool expired(const Entry& e, uint32_t now) {
  const uint32_t keep = e.state == State::Failed ? kRetryMs : kKnownMs;
  return e.state != State::Pending && now - e.stamp >= keep;
}

esp_err_t onData(esp_http_client_event_t* event) {
  if (event->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
  if (s_body_size + event->data_len >= kBodyLimit) return ESP_FAIL;
  memcpy(s_body + s_body_size, event->data, event->data_len);
  s_body_size += event->data_len;
  return ESP_OK;
}

/** 1 found, 0 no route known, -1 network or server failure. */
int fetch(const char* callsign, Route* out) {
  perf::Timer timer(perf::Route);
  if (!s_body) s_body = static_cast<char*>(heap_caps_malloc(kBodyLimit, MALLOC_CAP_SPIRAM));
  if (!s_body) return -1;
  char url[64];
  snprintf(url, sizeof(url), "https://api.adsbdb.com/v0/callsign/%s", callsign);
  s_body_size = 0;
  esp_http_client_config_t config{};
  config.url = url;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.timeout_ms = 6000;
  config.event_handler = onData;
  config.user_agent = "PlaneRadar";
  auto client = esp_http_client_init(&config);
  if (!client) return -1;
  const esp_err_t result = esp_http_client_perform(client);
  const int status = esp_http_client_get_status_code(client);
  esp_http_client_cleanup(client);
  if (result != ESP_OK) return -1;
  if (status == 404) return 0;  // adsbdb answers "unknown callsign" with 404
  if (status != 200) return -1;

  JsonDocument filter;
  for (const char* end : {"origin", "destination"}) {
    filter["response"]["flightroute"][end]["iata_code"] = true;
    filter["response"]["flightroute"][end]["municipality"] = true;
    filter["response"]["flightroute"][end]["country_iso_name"] = true;
  }
  JsonDocument doc;
  if (deserializeJson(doc, s_body, s_body_size, DeserializationOption::Filter(filter))) return -1;
  JsonObjectConst route = doc["response"]["flightroute"];
  if (route.isNull()) return 0;
  *out = Route{};
  snprintf(out->from, sizeof(out->from), "%s", route["origin"]["iata_code"] | "");
  snprintf(out->to, sizeof(out->to), "%s", route["destination"]["iata_code"] | "");
  snprintf(out->from_city, sizeof(out->from_city), "%s", route["origin"]["municipality"] | "");
  snprintf(out->to_city, sizeof(out->to_city), "%s", route["destination"]["municipality"] | "");
  snprintf(out->from_country, sizeof(out->from_country), "%s",
           route["origin"]["country_iso_name"] | "");
  snprintf(out->to_country, sizeof(out->to_country), "%s",
           route["destination"]["country_iso_name"] | "");
  return out->from[0] && out->to[0] ? 1 : 0;
}

}  // namespace

void init() {
  if (!s_lock) s_lock = xSemaphoreCreateMutex();
}

void request(const char* callsign) {
  if (!s_lock || !validCallsign(callsign)) return;
  const uint32_t now = millis();
  xSemaphoreTake(s_lock, portMAX_DELAY);
  Entry* e = findLocked(callsign);
  if (!e || expired(*e, now)) {
    if (!e) {
      // Reuse the oldest entry.
      e = std::min_element(std::begin(s_cache), std::end(s_cache), [now](const Entry& a, const Entry& b) {
        return (a.state == State::Empty ? UINT32_MAX : now - a.stamp) >
               (b.state == State::Empty ? UINT32_MAX : now - b.stamp);
      });
      snprintf(e->callsign, sizeof(e->callsign), "%s", callsign);
    }
    e->state = State::Pending;
    e->stamp = now;
  }
  xSemaphoreGive(s_lock);
}

bool lookup(const char* callsign, Route* out) {
  if (!s_lock) return false;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const Entry* e = findLocked(callsign);
  const bool found = e && e->state == State::Found;
  if (found) *out = e->route;
  xSemaphoreGive(s_lock);
  return found;
}

void poll() {
  static uint32_t last = 0;
  if (!s_lock || (last && millis() - last < kSpacingMs)) return;
  char callsign[sizeof(Entry::callsign)] = "";
  xSemaphoreTake(s_lock, portMAX_DELAY);
  for (const auto& e : s_cache) {
    if (e.state == State::Pending) {
      memcpy(callsign, e.callsign, sizeof(callsign));
      break;
    }
  }
  xSemaphoreGive(s_lock);
  if (!callsign[0]) return;
  last = millis();
  Route route{};
  const int result = fetch(callsign, &route);
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (Entry* e = findLocked(callsign)) {
    e->state = result > 0 ? State::Found : result == 0 ? State::Unknown : State::Failed;
    e->stamp = millis();
    e->route = route;
  }
  xSemaphoreGive(s_lock);
}

}  // namespace services::route

#else

#include <cstdio>
#include <cstdlib>

namespace services::route {

void init() {}

void request(const char*) {}

bool lookup(const char* callsign, Route* out) {
#ifdef PLANE_RADAR_HOST
  // Preview: C3_ROUTE="GB LHR London|US JFK New York" applies to every aircraft.
  const char* fake = std::getenv("C3_ROUTE");
  if (!fake || !callsign[0]) return false;
  *out = Route{};
  return sscanf(fake, "%2s %3s %23[^|]|%2s %3s %23[^\n]", out->from_country, out->from,
                out->from_city, out->to_country, out->to, out->to_city) == 6;
#else
  (void)callsign;
  (void)out;
  return false;
#endif
}

void poll() {}

}  // namespace services::route

#endif
