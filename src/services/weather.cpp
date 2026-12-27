#include "services/performance.h"
#include "services/weather.h"

#if !defined(PLANE_RADAR_HOST)

#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <lgfx/utility/lgfx_pngle.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "services/crash_trace.h"
#include "services/forecast.h"
#include "services/route.h"
#include "services/weather_sampling.h"
#include "weather_roots.h"

namespace services::weather {
namespace {

constexpr size_t kBodyCapacity = 128 * 1024;
constexpr uint32_t kRetryMs = 60000;
constexpr uint32_t kRequestSpacingMs = 650;

struct Request {
  View view{};
  Mode mode = Mode::Off;
  bool online = false;
  uint32_t generation = 0;
};

struct Slot {
  time_t time = 0;
  uint16_t* pixels = nullptr;
};

SemaphoreHandle_t s_lock;
TaskHandle_t s_task;
Request s_request;
Slot s_slots[kHistory];
uint16_t* s_scratch;
uint16_t* s_display;
// Inverse projection for one tile. Several screen cells can share a texel.
struct Span {
  uint8_t first, end;
  void add(int i) {
    if (!end) first = i;
    end = i + 1;
  }
};
Span columns[kTile], rows[kTile];
time_t displayed;
esp_http_client_handle_t client;
void disconnect() {
  if (client) esp_http_client_cleanup(client);
  client = nullptr;
}
uint8_t* s_body;
size_t s_body_size;
time_t s_latest;
bool s_failed;
uint32_t s_history_started;
// True while a pass is downloading new frames. Frames arrive newest first, so
// playback holds the newest one until the pass ends, then loops in order.
bool s_loading;

Request currentRequest() {
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const Request current = s_request;
  xSemaphoreGive(s_lock);
  return current;
}

bool wanted(const Request& request, time_t frame, time_t latest) {
  const Request current = currentRequest();
  return current.generation == request.generation && current.online &&
      (current.mode == Mode::History || (current.mode == Mode::Latest && frame == latest));
}

bool get(const char* url, size_t limit, const Request& request,
         time_t frame = 0, time_t latest = 0) {
  static uint32_t last_start = 0;
  const uint32_t elapsed = millis() - last_start;
  if (last_start && elapsed < kRequestSpacingMs) {
    while (millis() - last_start < kRequestSpacingMs) {
      if (!wanted(request, frame, latest)) return false;
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
    }
  }
  if (!wanted(request, frame, latest)) return false;
  last_start = millis();
  s_body_size = 0;
  perf::Timer timer(perf::Tile);
  // perform() resets the response parser between keep-alive requests.
  struct Transfer {
    Request request;
    time_t frame, latest;
    size_t limit;
    bool rejected;
  };
  static Transfer transfer;
  transfer = {request, frame, latest, limit, false};
  if (client && esp_http_client_set_url(client, url) != ESP_OK) disconnect();
  if (!client) {
    esp_http_client_config_t config{};
    config.url = url;
    config.cert_pem = kWeatherRoots;
    config.timeout_ms = 4500;
    config.is_async = true;
    config.disable_auto_redirect = true;
    config.event_handler = [](esp_http_client_event_t* e) -> esp_err_t {
      if (e->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
      if (transfer.rejected || s_body_size + e->data_len > transfer.limit ||
          !wanted(transfer.request, transfer.frame, transfer.latest) ||
          millis() - last_start > 12000) {
        transfer.rejected = true;
        return ESP_FAIL;
      }
      memcpy(s_body + s_body_size, e->data, e->data_len);
      s_body_size += e->data_len;
      return ESP_OK;
    };
    client = esp_http_client_init(&config);
  }
  if (!client) return false;
  esp_err_t result;
  do {
    result = esp_http_client_perform(client);
    if (result != ESP_ERR_HTTP_EAGAIN && result != ESP_ERR_HTTP_CONNECTING) break;
    ulTaskNotifyTake(pdTRUE, 1);
  } while (!transfer.rejected && millis() - last_start < 12000 && wanted(request, frame, latest));
  const bool ok = result == ESP_OK && !transfer.rejected &&
      s_body_size && esp_http_client_get_status_code(client) == 200 &&
      esp_http_client_is_complete_data_received(client) && wanted(request, frame, latest);
  if (!ok || !frame) disconnect();
  return ok;
}

size_t fetchTimeline(const Request& request, Entry (&entries)[kHistory], char (&host)[80]) {
  if (!get("https://api.rainviewer.com/public/weather-maps.json", 16384, request)) return 0;
  JsonDocument doc;
  if (deserializeJson(doc, s_body, s_body_size)) return 0;
  const char* origin = doc["host"] | "";
  if (strcmp(origin, "https://tilecache.rainviewer.com") != 0) return 0;
  snprintf(host, sizeof(host), "%s", origin);
  size_t count = 0;
  for (JsonObjectConst frame : doc["radar"]["past"].as<JsonArrayConst>()) {
    const time_t stamp = frame["time"] | 0L;
    const char* path = frame["path"] | "";
    if (validFramePath(path)) insertObserved(entries, count, stamp, path);
  }
  while (count && !inHistory(entries[count - 1].time, entries[0].time)) --count;
  return count;
}

struct Decode {
  size_t offset = 0;
  size_t pixels = 0;
};

uint32_t readPng(void* user, uint8_t* out, uint32_t len) {
  auto& decode = *static_cast<Decode*>(user);
  const size_t n = std::min<size_t>(len, s_body_size - decode.offset);
  if (out) memcpy(out, s_body + decode.offset, n);
  decode.offset += n;
  return n;
}

void drawPng(void* user, uint32_t x, uint32_t y, uint_fast8_t stride, size_t len,
             const uint8_t* argb) {
  if (y >= kTile || x >= kTile || !len || x + (len - 1) * stride >= kTile) return;
  static_cast<Decode*>(user)->pixels += len;
  const Span row = rows[y];
  if (!row.end) return;
  for (size_t i = 0; i < len; ++i, argb += 4, x += stride) {
    const Span col = columns[x];
    if (!col.end || argb[0] < 32) continue;
    uint8_t r = argb[1], g = argb[2], b = argb[3];
    recolourPrecip(r, g, b);
    const auto color = std::max<uint16_t>(1, ui::radar::rgb565(r, g, b));
    for (int j = row.first; j < row.end; ++j)
      std::fill(s_scratch + j*kSide + col.first, s_scratch + j*kSide + col.end, color);
  }
}

bool decodeTile() {
  perf::Timer timer(perf::Decode);
  // Gate dimensions before the decoder allocates its scanline.
  const uint8_t ihdr[] = {0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 1, 0, 0, 0, 1, 0};
  if (s_body_size < 33 || memcmp(s_body + 8, ihdr, sizeof(ihdr)) != 0) return false;
  auto* png = lgfx_pngle_new();
  if (!png) return false;
  Decode decode;
  const bool ok = lgfx_pngle_prepare(png, readPng, &decode) == 0 &&
      lgfx_pngle_decomp(png, drawPng) == 0 && decode.pixels == kTile * kTile;
  lgfx_pngle_destroy(png);
  return ok;
}

bool fetchFrame(const Request& request, const Sampling& sample, const char* host,
                const Entry& frame, time_t latest) {
  perf::Timer timer(perf::Frame);
  memset(s_scratch, 0, kPixels * sizeof(*s_scratch));
  const int tiles = 1 << sample.zoom;
  int previous_y = -1;
  for (int row = 0; row < kSide; ++row) {
    if (sample.y[row] < 0) continue;
    const int ty = sample.y[row] / kTile;
    if (ty == previous_y) continue;
    previous_y = ty;
    for (int col = 0; col < kSide;) {
      if (!wanted(request, frame.time, latest)) return false;
      const int world = tiles * kTile;
      const int source_x = (sample.x[col] % world + world) % world;
      const int tx = source_x / kTile;
      int end = col + 1;
      while (end < kSide && sample.x[end] - sample.x[col] < kTile - source_x % kTile) ++end;
      char url[210];
      snprintf(url, sizeof(url), "%s%s/256/%d/%d/%d/2/1_1.png", host,
               frame.path, sample.zoom, tx, ty);
      trace::mark(trace::kWeather, trace::kWeatherTile);
      if (!get(url, kBodyCapacity - 1, request, frame.time, latest)) return false;
      trace::mark(trace::kWeather, trace::kWeatherDecode);
      memset(rows, 0, sizeof(rows));
      memset(columns, 0, sizeof(columns));
      for (int y = row; y < kSide && sample.y[y] >= 0 && sample.y[y] / kTile == ty; ++y)
        rows[sample.y[y] % kTile].add(y);
      for (int x = col; x < end; ++x)
        columns[source_x % kTile + sample.x[x] - sample.x[col]].add(x);
      if (!decodeTile()) return false;
      vTaskDelay(1);
      col = end;
    }
  }
  return true;
}

void worker(void*) {
  Entry timeline[kHistory]{};
  char host[80]{};
  size_t count = 0;
  uint32_t next_timeline = 0;
  uint32_t next_frames = 0;
  uint32_t generation = 0;
  Mode last_mode = Mode::Off;
  bool was_online = false;
  bool timeline_failed = false;
  Sampling sample{};
  bool projected = false;
  for (;;) {
    const Request request = currentRequest();
    const uint32_t now = millis();
    const bool active = request.online && request.mode != Mode::Off;
    if (active && time(nullptr) >= 1577836800) {
      if (!was_online || request.mode != last_mode || generation != request.generation) {
        next_frames = now;
      }
      if (!next_timeline || int32_t(now - next_timeline) >= 0) {
        Entry fresh[kHistory]{};
        trace::mark(trace::kWeather, trace::kWeatherTimeline);
        const size_t n = fetchTimeline(request, fresh, host);
        if (!n && !wanted(request, 0, 0)) continue;
        if (n) {
          std::copy_n(fresh, n, timeline);
          count = n;
        }
        timeline_failed = !n;
        next_timeline = millis() + (n ? kRefreshMs : kRetryMs);
        next_frames = millis();
      }
      if (generation != request.generation) {
        projected = project(request.view, sample);
        generation = request.generation;
      }
      if (int32_t(millis() - next_frames) >= 0) {
        bool failed = timeline_failed || !count || !projected;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_request.generation == generation) {
          s_latest = count ? timeline[0].time : 0;
          s_failed |= failed;
        }
        xSemaphoreGive(s_lock);
        if (projected) {
          for (size_t i = 0; i < count; ++i) {
            const auto& entry = timeline[i];
            if (!wanted(request, entry.time, timeline[0].time)) break;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            bool cached = false;
            for (const auto& slot : s_slots) cached |= slot.time == entry.time;
            if (!cached) s_loading = true;
            xSemaphoreGive(s_lock);
            if (cached) continue;
            if (!fetchFrame(request, sample, host, entry, timeline[0].time)) {
              failed |= i == 0;
              continue;
            }
            xSemaphoreTake(s_lock, portMAX_DELAY);
            if (s_request.generation == generation && s_request.online &&
                (s_request.mode == Mode::History ||
                 (s_request.mode == Mode::Latest && i == 0))) {
              auto* slot = std::min_element(std::begin(s_slots), std::end(s_slots),
                  [](const Slot& a, const Slot& b) { return a.time < b.time; });
              std::swap(slot->pixels, s_scratch);
              slot->time = entry.time;
              if (s_request.mode == Mode::History) s_history_started = millis();
              if (i == 0 && !timeline_failed) s_failed = false;
            }
            xSemaphoreGive(s_lock);
          }
        }
        disconnect();
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_request.generation == generation && s_request.mode == request.mode &&
            s_request.online) s_failed = failed;
        if (s_loading && s_request.mode == Mode::History) s_history_started = millis();
        s_loading = false;
        xSemaphoreGive(s_lock);
        next_frames = millis() + kRetryMs;
      }
    }
    last_mode = request.mode;
    was_online = active;
    if (request.generation != currentRequest().generation) continue;
    if (request.online) {
      trace::mark(trace::kWeather, trace::kWeatherPolls);
      route::poll();
      forecast::poll();
    }
    trace::mark(trace::kWeather, trace::kWeatherSleep);
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
  }
}

}  // namespace

void init() {
  const size_t raster_size = kPixels * sizeof(uint16_t);
  auto* memory = static_cast<uint8_t*>(heap_caps_malloc(
      (kHistory + 2) * raster_size + kBodyCapacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!memory) return;
  s_lock = xSemaphoreCreateMutex();
  if (!s_lock) {
    free(memory);
    return;
  }
  auto* at = reinterpret_cast<uint16_t*>(memory);
  for (auto& slot : s_slots) {
    slot.pixels = at;
    at += kPixels;
  }
  s_scratch = at;
  s_display = at + kPixels;
  s_body = reinterpret_cast<uint8_t*>(at + 2 * kPixels);
  // Idle priority, like the ADS-B task: together their TLS handshakes and
  // decoding could otherwise keep core 0's idle task (and its watchdog) out.
  if (xTaskCreatePinnedToCore(worker, "weather", 12288, nullptr, tskIDLE_PRIORITY, &s_task,
                              0) != pdPASS) {
    vSemaphoreDelete(s_lock);
    s_lock = nullptr;
    free(memory);
  }
}

bool available() { return s_task != nullptr; }

void request(View view, Mode mode, bool online) {
  if (!available()) return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const bool moved = !(view == s_request.view) || s_request.generation == 0;
  const bool changed = moved || mode != s_request.mode || online != s_request.online;
  if (moved) {
    ++s_request.generation;
    for (auto& slot : s_slots) slot.time = 0;
    displayed = s_latest = 0;
    s_failed = false;
  }
  if (mode == Mode::History && (moved || mode != s_request.mode)) s_history_started = millis();
  s_request.view = view;
  s_request.mode = mode;
  s_request.online = online;
  xSemaphoreGive(s_lock);
  if (changed) xTaskNotifyGive(s_task);
}

Frame snapshot(View view, Mode mode, uint32_t now) {
  if (mode == Mode::Off) return {};
  if (!available()) return {nullptr, 0, State::Unavailable};
  xSemaphoreTake(s_lock, portMAX_DELAY);
  Frame result{nullptr, 0, State::Loading};
  if (s_request.view == view) {
    const Slot* ordered[kHistory];
    size_t count = 0;
    const Slot* newest = nullptr;
    for (const auto& slot : s_slots) {
      if (slot.time && (!newest || slot.time > newest->time)) newest = &slot;
      if (inHistory(slot.time, s_latest)) ordered[count++] = &slot;
    }
    const Slot* selected = newest;
    if (mode == Mode::History && count && !s_loading) {
      std::sort(ordered, ordered + count, [](const Slot* a, const Slot* b) { return a->time < b->time; });
      const int32_t elapsed = now - s_history_started;
      selected = ordered[playbackIndex(count, elapsed > 0 ? elapsed : 0)];
    }
    if (selected) {
      if (displayed != selected->time) {
        memcpy(s_display, selected->pixels, kPixels * sizeof(*s_display));
        displayed = selected->time;
      }
      result = {s_display, selected->time,
                stale(newest->time, time(nullptr), s_failed || newest->time < s_latest,
                      s_request.online) ? State::Stale : State::Ready,
                newest->time};
    } else if (s_failed || !s_request.online || time(nullptr) < 1577836800) {
      result.state = State::Unavailable;
    }
  }
  xSemaphoreGive(s_lock);
  return result;
}

}  // namespace services::weather

#endif
