#include "services/performance.h"
namespace services::perf { Sample samples[Count]; }
#include "services/web_ui.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_system.h>
#include <esp_freertos_hooks.h>
#include <esp_heap_caps.h>
#include <atomic>
#include <WiFi.h>

#include <cmath>
#include <cstdlib>

#include "config.h"
#include "hardware/display.h"
#include "services/adsb_client.h"
#include "services/boot_guard.h"
#include "services/crash_trace.h"
#include "services/device_settings.h"
#include "services/weather.h"
#include "services/map_store.h"
#include "services/firmware_update.h"
#include "services/install.h"
#include "services/wifi_setup.h"
#include "services/radar_location.h"
#include "services/web_page.h"
#include "ui/map_layer.h"
#include "ui/radar_display.h"
#include "ui/radar_range.h"
#include "ui/radar_theme.h"
#include "ui/theme.h"

namespace services::web {

namespace {

// Sample the interrupted task once per scheduler tick on each core.
struct IdleSamples {
  TaskHandle_t idle = nullptr;
  std::atomic<uint32_t> ticks{0}, idle_ticks{0};
  float percent = -1;
};
IdleSamples samples[portNUM_PROCESSORS];

void IRAM_ATTR sampleIdle() {
  auto& core = samples[xPortGetCoreID()];
  if (xTaskGetCurrentTaskHandle() == core.idle)
    core.idle_ticks.fetch_add(1, std::memory_order_relaxed);
  core.ticks.fetch_add(1, std::memory_order_relaxed);
}

void reportIdle(JsonObject h) {
  JsonArray idle = h["idle_pct"].to<JsonArray>();
  for (auto& core : samples) {
    if (core.ticks.load() >= configTICK_RATE_HZ) {
      const auto ticks = core.ticks.exchange(0);
      core.percent = std::min(100.0f, core.idle_ticks.exchange(0) * 100.0f / ticks);
    }
    if (core.percent < 0) idle.add(nullptr);
    else idle.add(core.percent);
  }
}

WebServer* s_server = nullptr;
bool s_restart_needed = false;
bool s_map_upload_ok = false;
/** What a button tap confirms: a file upload, an online update, or a return to GeekMagic. */
enum class UpdateMethod { None, File, Online, Stock };
UpdateMethod s_method = UpdateMethod::None;
uint32_t s_token = 0;
uint32_t s_armed_at = 0;
update::Notice selected;
bool s_confirmed = false;
bool s_upload_active = false;
bool s_upload_complete = false;
bool s_upload_ok = false;
unsigned long s_update_last_ms = 0;
bool s_reboot_pending = false;
/** Replace the original GeekMagic firmware: the user confirmed it when arming the update. */
bool s_replace_stock = false;
bool s_stock_requested = false;

constexpr uint32_t kBmpHeaderSize = 14 + 40 + 12;
constexpr uint32_t kBmpImageSize =
    static_cast<uint32_t>(ui::radar::kSize) * ui::radar::kSize * 2;

void noCache() {
  s_server->sendHeader("Cache-Control", "no-store");
}

void handlePage() {
  s_server->send_P(200, "text/html", kWebPage);
}

void handleState() {
  perf::Timer timer(perf::State);
  JsonDocument doc;
  doc["version"] = config::kFirmwareVersion;
  doc["update_version"] = update::downloadAvailable() ? update::latest() : "";
  doc["web_update"] = update::available();
  JsonObject inst = doc["install"].to<JsonObject>();
  inst["layout_ok"] = install::layoutSupported();
  if (!install::layoutSupported()) inst["problem"] = install::layoutProblem();
  inst["trial"] = install::trial();
  inst["trial_left_s"] = install::trialSecondsLeft();
  inst["stock"] = install::stockAvailable();
  inst["stock_version"] = install::stockVersion();
  doc["ip"] = WiFi.localIP().toString();
  doc["name"] = device::name();
  doc["backup_ssid"] = wifiBackupSsid();
  doc["host"] = device::hostUrl();
  doc["port"] = device::httpPort();
  doc["lat"] = serialized(String(location::lat(), 6));
  doc["lon"] = serialized(String(location::lon(), 6));
  doc["range"] = ui::radar::rangeIndex();
  JsonArray ranges = doc["ranges"].to<JsonArray>();
  for (size_t i = 0; i < ui::radar::kRangePresetCount; ++i) {
    char label[12];
    ui::radar::formatRing3Label(label, sizeof(label),
                                ui::radar::kRangePresets[i].ring3_km,
                                ui::radar::useMiles());
    ranges.add(label);
  }
  doc["miles"] = ui::radar::useMiles();
  doc["runways"] = ui::radar::showRunways();
  doc["mil"] = ui::radar::militaryOnly();
  doc["ground"] = ui::radar::showGround();
  doc["min_alt"] = ui::radar::minAltFt();
  doc["max_alt"] = ui::radar::maxAltFt();
  doc["max_ac"] = ui::radar::maxAircraft();
  doc["alt_unit"] = static_cast<uint8_t>(ui::radar::altUnit());
  doc["speed_unit"] = static_cast<uint8_t>(ui::radar::speedUnit());
  doc["police_symbols"] = device::showRoleSymbols(true);
  doc["medical_symbols"] = device::showRoleSymbols(false);
  doc["adaptive"] = ui::radar::adaptiveLabels();
  doc["police_ids"] = device::aircraftOverrides(true);
  doc["medical_ids"] = device::aircraftOverrides(false);
  doc["ac_show"] = ui::radar::aircraftShow();
  JsonArray key = doc["alt_key"].to<JsonArray>();
  for (size_t i = 0; i < ui::theme::kAltitudeStopCount; ++i) {
    const ui::theme::AltitudeStop& stop = ui::theme::kAltitudeStops[i];
    char hex[8];
    snprintf(hex, sizeof(hex), "#%02x%02x%02x", stop.r, stop.g, stop.b);
    JsonArray entry = key.add<JsonArray>();
    entry.add(stop.alt_ft);
    entry.add(hex);
  }
  doc["map_layers"] = ui::radar::mapLayers();
  JsonObject map = doc["map"].to<JsonObject>();
  const ui::map::Info& info = ui::map::info();
  map["present"] = info.valid;
  map["ready"] = mapstore::ready();
  map["capacity"] = mapstore::capacity();
  map["used"] = mapstore::usedBytes();
  map["maps"] = mapstore::mapBytes();
  map["free"] = mapstore::freeBytes();
  map["room"] = mapstore::roomForCurrentLocation();
  map["raw_limit"] = mapstore::rawLimit();
  map["count"] = mapstore::count();
  if (info.valid) {
    map["lat"] = serialized(String(info.lat, 4));
    map["lon"] = serialized(String(info.lon, 4));
    map["bytes"] = info.bytes;
    map["offset_km"] = serialized(String(ui::map::centerOffsetKm(), 1));
    map["reach_km"] = static_cast<int>(lroundf(info.reach_km));
  }
  doc["outer_km"] = serialized(String(ui::radar::rangeCurrent().outer_km, 3));
  doc["ring_px"] = ui::radar::kGridOuterRadius;
  JsonArray places = doc["places"].to<JsonArray>();
  const int active_place = location::activePlace();
  for (size_t i = 0; i < location::placeCount(); ++i) {
    const location::Place& pl = location::place(i);
    JsonObject o = places.add<JsonObject>();
    o["name"] = pl.name;
    o["lat"] = serialized(String(pl.lat, 5));
    o["lon"] = serialized(String(pl.lon, 5));
    o["active"] = static_cast<int>(i) == active_place;
    o["map"] = mapstore::hasMapNear(pl.lat, pl.lon);
  }
  doc["theme"] = ui::theme::current();
  doc["auto_day"] = ui::theme::autoDaylight();
  doc["day_active"] = ui::theme::daylightActive();
  JsonArray themes = doc["themes"].to<JsonArray>();
  const auto addTheme = [&themes](const ui::theme::ThemeSpec& spec, uint8_t id) {
    JsonObject t = themes.add<JsonObject>();
    t["id"] = id;
    t["name"] = spec.name;
    t["alt"] = spec.altitude_colors;
    JsonArray c = t["colors"].to<JsonArray>();
    for (size_t i = 0; i < ui::theme::kSlotCount; ++i) {
      char hex[8];
      snprintf(hex, sizeof(hex), "#%06x", static_cast<unsigned>(spec.rgb[i]));
      c.add(hex);
    }
  };
  for (size_t i = 0; i < ui::theme::kPresetCount; ++i) {
    addTheme(ui::theme::kPresets[i], static_cast<uint8_t>(i));
  }
  addTheme(ui::theme::custom(), ui::theme::kCustomId);
  doc["weatherCapable"] = weather::available();
  doc["weather"] = device::showWeather();
  doc["sweep"] = device::showSweep();
  doc["clock"] = device::showClock();
  doc["auto_flight_s"] = device::autoFlightSeconds();
  doc["auto_weather_s"] = device::autoWeatherSeconds();
  doc["timezone"] = device::ukTimezone() ? "uk" : "utc";
  doc["brightness"] = device::brightness();
  doc["rotation"] = device::rotation();
  doc["invert"] = device::invertColors();
  doc["aircraft"] = ui::radarDisplayInRangeCount();
  doc["beyond"] = ui::radarDisplayBeyondCount();
  const unsigned long last = adsb::lastUpdateMs();
  doc["data_age_s"] = last == 0 ? -1 : static_cast<long>((millis() - last) / 1000UL);
  JsonArray alerts = doc["alerts"].to<JsonArray>();
  adsb::Alert alert_list[4];
  const size_t alert_count = adsb::alerts(alert_list, 4);
  for (size_t i = 0; i < alert_count; ++i) {
    JsonObject a = alerts.add<JsonObject>();
    a["callsign"] = alert_list[i].callsign;
    a["squawk"] = adsb::squawkText(alert_list[i].emergency);
  }

  // Device health.
  static const uint32_t fw_used = ESP.getSketchSize();
  static const uint32_t fw_slot = ESP.getFreeSketchSpace();
  const adsb::FetchStats feed = adsb::stats();
  JsonObject h = doc["health"].to<JsonObject>();
  if (s_server->hasArg("profile")) {
    static const char* const names[] = {"feed_parse", "selection", "tile", "decode", "frame",
                                        "forecast", "route", "release", "state", "settings"};
    static_assert(sizeof(names)/sizeof(*names) == perf::Count, "Missing metric name");
    auto profile = h["profile"].to<JsonObject>();
    for (int i = 0; i < perf::Count; ++i) {
      auto values = profile[names[i]].to<JsonArray>();
      const auto& sample = perf::samples[i];
      values.add(sample.calls.load());
      values.add(sample.last_us.load());
      values.add(sample.peak_us.load());
      values.add(sample.stack_free.load());
    }
  }
  h["reset"] = boot::resetReason();
  h["reset_code"] = static_cast<int>(esp_reset_reason());
  const trace::Record& prev_run = trace::previous();
  if (prev_run.valid) {
    // Where each task was when the previous run ended (see crash_trace.h).
    JsonObject t = h["last_run"].to<JsonObject>();
    t["uptime_ms"] = prev_run.uptime_ms;
    t["idle0_age_ms"] = prev_run.idle0_age_ms;
    static const char* const kNames[] = {"loop", "adsb", "weather"};
    for (int i = 0; i < trace::kTaskCount; ++i) {
      JsonArray a = t[kNames[i]].to<JsonArray>();
      a.add(prev_run.step[i]);
      a.add(prev_run.age_ms[i]);
    }
  }
  h["streak"] = boot::crashStreak();
  h["safe"] = boot::safeMode();
  h["no_fetch"] = boot::skipFetch();
  h["chip"] = ESP.getChipModel();
  h["cores"] = ESP.getChipCores();
  h["uptime_s"] = millis() / 1000UL;
  h["heap"] = ESP.getFreeHeap();
  h["heap_min"] = ESP.getMinFreeHeap();
  h["heap_block"] = ESP.getMaxAllocHeap();
  h["psram"] = ESP.getPsramSize();
  h["psram_free"] = ESP.getFreePsram();
  h["frame_ms"] = ui::radarDisplayFrameMs();
  const auto& perf = ui::displayStats();
  h["render_mode"] = perf.retained ? "retained DMA" : "full strips";
#ifdef RADAR_RETAINED
  h["fallback"] = !perf.retained;
#else
  h["fallback"] = false;
#endif
  h["actions"] = perf.actions;
  h["action_us"] = perf.action_us;
  h["fps"] = perf.fps;
  h["refresh_hz"] = perf.refresh_hz;
  h["prepare_us"] = perf.prepare_us;
  h["render_us"] = perf.render_us;
  h["transfer_us"] = perf.transfer_us;
  h["updated_pct"] = perf.pixels * 100.0f / (config::kDisplayWidth * config::kDisplayHeight);
  h["internal_free"] = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  reportIdle(h);
  h["rssi"] = WiFi.RSSI();
  h["source"] = feed.source;
  h["fetch_ms"] = feed.last_fetch_ms;
  h["fetch_ok"] = feed.ok_count;
  h["fetch_fail"] = feed.fail_count;
  h["fetch_status"] = feed.last_status;
  h["fw_used"] = fw_used;
  h["fw_slot"] = fw_slot;

  String out;
  out.reserve(measureJson(doc));
  serializeJson(doc, out);
  noCache();
  s_server->send(200, "application/json", out);
}

bool argBool(const char* name) {
  const String v = s_server->arg(name);
  return v == "1" || v == "true" || v == "on";
}

void sendResult(bool ok, const char* error) {
  JsonDocument doc;
  doc["ok"] = ok;
  if (!ok) {
    doc["error"] = error;
  }
  String out;
  out.reserve(measureJson(doc));
  serializeJson(doc, out);
  noCache();
  s_server->send(ok ? 200 : 400, "application/json", out);
}

/** Accepts any subset of the settings as form fields; applies them at once. */
void handleSettings() {
  perf::Timer timer(perf::Settings);
  WebServer& srv = *s_server;
  bool refetch = false;
  bool display_changed = false;

  if (srv.hasArg("pos") || srv.hasArg("lat") || srv.hasArg("lon")) {
    // "pos" carries both numbers in one field ("44.33,-121.49"); separate
    // lat / lon fields are still accepted.
    String lat_text = srv.arg("lat");
    String lon_text = srv.arg("lon");
    if (srv.hasArg("pos")) {
      const String pos = srv.arg("pos");
      const int comma = pos.indexOf(',');
      lat_text = comma < 0 ? pos : pos.substring(0, comma);
      lon_text = comma < 0 ? String() : pos.substring(comma + 1);
    }
    double lat = 0.0;
    double lon = 0.0;
    if (!location::parseNumber(lat_text.c_str(), &lat) ||
        !location::parseNumber(lon_text.c_str(), &lon) || !location::save(lat, lon)) {
      // Echo what arrived, so a bad value can be told from a bad request.
      const String message = "Latitude must be -90..90 and longitude -180..180 (the radar received \"" +
                             lat_text + "\" and \"" + lon_text + "\")";
      sendResult(false, message.c_str());
      return;
    }
    refetch = true;
  }
  if (srv.hasArg("place_go")) {
    if (!location::selectPlace(static_cast<size_t>(srv.arg("place_go").toInt()))) {
      sendResult(false, "Unknown location");
      return;
    }
    refetch = true;
  }
  if (srv.hasArg("place_add")) {
    // Saves the radar's current centre (after any lat/lon in this request).
    if (!location::addPlace(srv.arg("place_add").c_str(), location::lat(), location::lon())) {
      sendResult(false, location::placeCount() >= location::kMaxPlaces
                            ? "The list is full (8 locations). Remove one first"
                            : "Give the location a name");
      return;
    }
  }
  if (srv.hasArg("place_del")) {
    location::removePlace(static_cast<size_t>(srv.arg("place_del").toInt()));
  }
  if (refetch) {
    mapstore::selectForLocation();
  }
  if (srv.hasArg("range")) {
    const long idx = srv.arg("range").toInt();
    if (idx < 0 || !ui::radar::rangeSet(static_cast<uint8_t>(idx))) {
      sendResult(false, "Unknown range");
      return;
    }
    refetch = true;
  }
  long new_port = 0;
  if (srv.hasArg("port")) {
    new_port = srv.arg("port").toInt();
    if (new_port < 1 || new_port > 65535) {
      sendResult(false, "Port must be between 1 and 65535");
      return;
    }
  }
  if (srv.hasArg("mil")) {
    ui::radar::setMilitaryOnly(argBool("mil"));
    refetch = true;
  }
  if (srv.hasArg("ground") || srv.hasArg("min_alt") || srv.hasArg("max_alt") ||
      srv.hasArg("max_ac")) {
    if (srv.hasArg("ground")) ui::radar::setShowGround(argBool("ground"));
    if (srv.hasArg("min_alt")) ui::radar::setMinAltFt(srv.arg("min_alt").toInt());
    if (srv.hasArg("max_alt")) ui::radar::setMaxAltFt(srv.arg("max_alt").toInt());
    if (srv.hasArg("max_ac")) ui::radar::setMaxAircraft(srv.arg("max_ac").toInt());
    refetch = true;
  }
  if (srv.hasArg("alt_unit")) ui::radar::setAltUnit(srv.arg("alt_unit").toInt());
  if (srv.hasArg("speed_unit")) ui::radar::setSpeedUnit(srv.arg("speed_unit").toInt());
  if (srv.hasArg("custom")) {
    // Comma-separated RRGGBB list, one per theme slot.
    uint32_t rgb[ui::theme::kSlotCount];
    const String list = srv.arg("custom");
    size_t count = 0;
    int start = 0;
    while (count < ui::theme::kSlotCount && start <= static_cast<int>(list.length())) {
      int comma = list.indexOf(',', start);
      if (comma < 0) {
        comma = list.length();
      }
      const String item = list.substring(start, comma);
      char* end = nullptr;
      const unsigned long v = strtoul(item.c_str(), &end, 16);
      if (item.length() != 6 || end == nullptr || *end != '\0') {
        break;
      }
      rgb[count++] = static_cast<uint32_t>(v);
      start = comma + 1;
    }
    if (count != ui::theme::kSlotCount) {
      sendResult(false, "Colours must be 6-digit hex values");
      return;
    }
    ui::theme::setCustom(rgb, argBool("custom_alt"));
  }
  if (srv.hasArg("theme")) {
    if (!ui::theme::select(static_cast<uint8_t>(srv.arg("theme").toInt()))) {
      sendResult(false, "Unknown theme");
      return;
    }
  }
  if (srv.hasArg("auto_day")) ui::theme::setAutoDaylight(argBool("auto_day"));
  if (srv.hasArg("police_symbols")) device::setRoleSymbols(true, argBool("police_symbols"));
  if (srv.hasArg("medical_symbols")) device::setRoleSymbols(false, argBool("medical_symbols"));
  if (srv.hasArg("adaptive")) ui::radar::setAdaptiveLabels(argBool("adaptive"));
  for (bool police : {true, false}) {
    const char* key = police ? "police_ids" : "medical_ids";
    if (srv.hasArg(key) && !device::setAircraftOverrides(police, srv.arg(key).c_str())) {
      sendResult(false, "Enter up to 192 characters of ICAO addresses or registrations, separated by commas or spaces");
      return;
    }
  }
  if (srv.hasArg("ac_show")) {
    ui::radar::setAircraftShow(static_cast<uint8_t>(srv.arg("ac_show").toInt()));
  }
  if (srv.hasArg("map_layers")) {
    ui::radar::setMapLayers(static_cast<uint8_t>(srv.arg("map_layers").toInt()));
  }
  if (srv.hasArg("backup_ssid")) {
    if (!wifiSetBackup(srv.arg("backup_ssid").c_str(), srv.arg("backup_pass").c_str())) {
      sendResult(false, "Network names are up to 32 characters and passwords up to 64");
      return;
    }
  }
  if (srv.hasArg("name")) {
    const String before = device::hostname();
    device::setName(srv.arg("name").c_str());
    if (before != device::hostname()) {
      s_restart_needed = true;  // re-announce under the new network name
    }
  }
  if (srv.hasArg("miles")) {
    ui::radar::setUseMiles(argBool("miles"));
  }
  if (srv.hasArg("runways")) {
    ui::radar::setShowRunways(argBool("runways"));
  }
  if (srv.hasArg("weather") && weather::available()) device::setShowWeather(srv.arg("weather") == "1");
  if (srv.hasArg("sweep")) device::setShowSweep(srv.arg("sweep") == "1");
  if (srv.hasArg("clock")) device::setShowClock(srv.arg("clock") == "1");
  if (srv.hasArg("auto_flight_s")) device::setAutoSeconds(false, srv.arg("auto_flight_s").toInt());
  if (srv.hasArg("auto_weather_s")) device::setAutoSeconds(true, srv.arg("auto_weather_s").toInt());
  if (srv.hasArg("timezone")) device::setUkTimezone(srv.arg("timezone") == "uk");
  if (srv.hasArg("brightness")) {
    device::setBrightness(srv.arg("brightness").toInt());
    display_changed = true;
  }
  if (srv.hasArg("rotation")) {
    device::setRotation(srv.arg("rotation").toInt());
    display_changed = true;
  }
  if (srv.hasArg("invert")) {
    device::setInvertColors(argBool("invert"));
    display_changed = true;
  }

  if (display_changed) {
    displayApplySettings();
  }
  if (refetch) {
    adsb::syncFetchSettings();
  }
  // Redraw right away so the next screen copy already shows the change.
  if (ui::radarDisplayStreamFrame(nullptr, nullptr)) {
    ui::radarDisplayRefreshAircraft();
  }

  if (new_port != 0 && new_port != device::httpPort()) {
    device::setHttpPort(new_port);
    s_restart_needed = true;  // the server restarts after this reply is sent
  }
  sendResult(true, nullptr);
}

void put16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}

void put32(uint8_t* p, uint32_t v) {
  put16(p, static_cast<uint16_t>(v));
  put16(p + 2, static_cast<uint16_t>(v >> 16));
}

bool sendRows(const uint8_t* rows, size_t bytes, void* ctx) {
  WebServer* srv = static_cast<WebServer*>(ctx);
  if (!srv->client().connected()) {
    return false;
  }
  srv->sendContent(reinterpret_cast<const char*>(rows), bytes);
  return true;
}

/**
 * The frame on the panel as a 16-bit (RGB565, top-down) BMP. The retained path
 * reads undimmed pixels directly. Full strips are re-rendered otherwise.
 */
void handleScreen() {
  if (!ui::radarDisplayStreamFrame(nullptr, nullptr)) {
    noCache();
    s_server->send(503, "text/plain", "radar not on screen");
    return;
  }

  uint8_t h[kBmpHeaderSize] = {};
  h[0] = 'B';
  h[1] = 'M';
  put32(h + 2, kBmpHeaderSize + kBmpImageSize);
  put32(h + 10, kBmpHeaderSize);
  put32(h + 14, 40);                                             // BITMAPINFOHEADER
  put32(h + 18, static_cast<uint32_t>(ui::radar::kSize));        // width
  put32(h + 22, static_cast<uint32_t>(-ui::radar::kSize));       // top-down
  put16(h + 26, 1);                                              // planes
  put16(h + 28, 16);                                             // bits per pixel
  put32(h + 30, 3);                                              // BI_BITFIELDS
  put32(h + 34, kBmpImageSize);
  put32(h + 38, 2835);
  put32(h + 42, 2835);
  put32(h + 54, 0xF800);                                         // red mask
  put32(h + 58, 0x07E0);                                         // green mask
  put32(h + 62, 0x001F);                                         // blue mask

  noCache();
  s_server->setContentLength(kBmpHeaderSize + kBmpImageSize);
  s_server->send(200, "image/bmp", "");
  s_server->sendContent(reinterpret_cast<const char*>(h), sizeof(h));
  ui::radarDisplayStreamFrame(sendRows, s_server);
}

/** Multipart upload of a map blob: streamed straight into flash. */
void handleMapUploadChunk() {
  HTTPUpload& up = s_server->upload();
  switch (up.status) {
    case UPLOAD_FILE_START:
      // The page sends the map's size so the old map can be kept until the
      // new one has arrived safely.
      s_map_upload_ok = mapstore::uploadBegin(
          static_cast<size_t>(strtoul(s_server->arg("size").c_str(), nullptr, 10)));
      break;
    case UPLOAD_FILE_WRITE:
      if (s_map_upload_ok) {
        s_map_upload_ok = mapstore::uploadWrite(up.buf, up.currentSize);
      }
      break;
    case UPLOAD_FILE_END:
      break;  // Commit only after the multipart request finishes.
    default:  // aborted
      s_map_upload_ok = false;
      mapstore::uploadAbort();
      break;
  }
}

void handleMapUploadDone() {
  const bool ok = s_map_upload_ok && mapstore::uploadEnd();
  if (!ok) mapstore::uploadAbort();
  s_map_upload_ok = false;
  sendResult(ok, "The radar could not save the map. Check free space and retry the download.");
}

bool authorizationCurrent() {
  return s_method != UpdateMethod::None && update::withinWindow(millis(), s_armed_at);
}

bool validToken() {
  char token[9];
  snprintf(token, sizeof(token), "%08lx", static_cast<unsigned long>(s_token));
  return authorizationCurrent() && s_server->arg("token") == token;
}

bool takeAuthorization(UpdateMethod method) {
  if (!validToken() || !s_confirmed || s_method != method) return false;
  s_method = UpdateMethod::None;
  s_confirmed = false;
  return true;
}

void handleUpdateStatus() {
  JsonDocument doc;
  doc["busy"] = update::busy();
  doc["latest"] = update::latest();
  doc["available"] = update::downloadAvailable();
  doc["progress"] = update::progress();
  doc["status"] = update::status();
  doc["restart"] = update::restartReady();
  doc["confirmed"] = validToken() && s_confirmed;
  doc["waiting"] = validToken() && !s_confirmed;
  String out;
  out.reserve(measureJson(doc));
  serializeJson(doc, out);
  noCache();
  s_server->send(200, "application/json", out);
}

void handleUpdateArm() {
  const String method = s_server->arg("method");
  if (method == "stock") {
    if (!install::stockAvailable() || install::trial() || update::busy() ||
        update::restartReady() || authorizationCurrent()) {
      sendResult(false, "The original firmware is not available, or another request is pending");
      return;
    }
  } else if ((method != "file" && method != "online") || !update::available() ||
             update::busy() || update::restartReady() || authorizationCurrent() ||
             (method == "online" && !update::downloadAvailable())) {
    sendResult(false, install::trial()
        ? "Keep this firmware before installing updates"
        : "Update unavailable or another request is pending");
    return;
  }
  s_replace_stock = argBool("replace_original");
  if (method != "stock" && install::stockAvailable() && !s_replace_stock) {
    sendResult(false, "This update replaces the original GeekMagic firmware. Confirm to continue.");
    return;
  }
  if (method == "file") {
    const String hex = s_server->arg("digest");
    if (hex.length() != 64 || strspn(hex.c_str(), "0123456789abcdef") != 64 ||
        !selected.parse(s_server->arg("version").c_str(), s_server->arg("notes").c_str())) {
      sendResult(false, "Invalid package metadata");
      return;
    }
    const auto nibble = [](char c) { return c <= '9' ? c-'0' : c-'a'+10; };
    for (int i = 0; i < 32; ++i)
      selected.digest[i] = (nibble(hex[i*2]) << 4) | nibble(hex[i*2+1]);
  } else if (method == "online") {
    selected = update::onlineNotice();
  } else {
    selected = {};
  }
  bootButtonClearTaps();
  s_armed_at = millis();
  s_token = esp_random();
  s_confirmed = false;
  s_method = method == "file" ? UpdateMethod::File
             : method == "online" ? UpdateMethod::Online : UpdateMethod::Stock;
  char response[32];
  snprintf(response, sizeof(response), "{\"token\":\"%08lx\"}", static_cast<unsigned long>(s_token));
  noCache();
  s_server->send(200, "application/json", response);
}

void handleUpdateChunk() {
  HTTPUpload& up = s_server->upload();
  switch (up.status) {
    case UPLOAD_FILE_START:
      if (s_upload_active) {
        // Reject requests with more than one file and leave the boot slot alone.
        s_upload_ok = false;
        break;
      }
      s_upload_active = takeAuthorization(UpdateMethod::File) &&
                        update::beginUpload(selected, s_replace_stock);
      s_upload_complete = false;
      s_upload_ok = s_upload_active;
      s_update_last_ms = millis();
      break;
    case UPLOAD_FILE_WRITE:
      s_update_last_ms = millis();
      if (s_upload_ok) s_upload_ok = update::writeUpload(up.buf, up.currentSize);
      break;
    case UPLOAD_FILE_END:
      s_upload_complete = true;
      break;
    default:
      if (s_upload_active) update::abortUpload();
      s_upload_active = s_upload_ok = s_upload_complete = false;
      break;
  }
}

void handleUpdateDone() {
  if (!s_upload_active) {
    sendResult(false, "Tap the radar button to confirm the upload");
    return;
  }
  const char* error = update::status();
  const bool ok = s_upload_ok && s_upload_complete && update::finishUpload();
  if (!s_upload_ok || !s_upload_complete) update::abortUpload();
  if (s_upload_ok && s_upload_complete) error = update::status();
  s_upload_active = s_upload_ok = s_upload_complete = false;
  sendResult(ok, error);
}

/** Restart on request; leaves safe mode so the next start is a normal one. */
void handleRestart() {
  if (install::trial()) {
    sendResult(false, "Keep this firmware first: restarting during the trial returns to the "
                      "original GeekMagic firmware");
    return;
  }
  boot::clear();
  sendResult(true, nullptr);
  s_reboot_pending = true;
}

/** Removes the map in use (or map number `i` if given). */
void handleMapDelete() {
  if (s_server->hasArg("all")) {
    sendResult(mapstore::removeAll(), "Could not clear map storage");
    return;
  }
  const int index =
      s_server->hasArg("i") ? static_cast<int>(s_server->arg("i").toInt()) : mapstore::activeIndex();
  const bool ok = index >= 0 && mapstore::remove(static_cast<size_t>(index));
  sendResult(ok, "No map to remove");
}

}  // namespace

void registerRoutes(WebServer& server) {
  static bool registered = false;
  if (!registered) {
    for (int i = 0; i < portNUM_PROCESSORS; ++i) {
      samples[i].idle = xTaskGetIdleTaskHandleForCPU(i);
      esp_register_freertos_tick_hook_for_cpu(sampleIdle, i);
    }
    registered = true;
  }
  s_server = &server;
  server.on("/", HTTP_GET, handlePage);
  server.on("/radar", HTTP_GET, handlePage);
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/settings", HTTP_POST, handleSettings);
  server.on("/screen.bmp", HTTP_GET, handleScreen);
  server.on("/api/map", HTTP_POST, handleMapUploadDone, handleMapUploadChunk);
  server.on("/api/map/delete", HTTP_POST, handleMapDelete);
  server.on("/api/restart", HTTP_POST, handleRestart);
  server.on("/api/install/keep", HTTP_POST, [] {
    sendResult(install::trial() && install::keep(), "This firmware is not on trial");
  });
  // During the trial a restart would do the same, so no button tap is needed.
  server.on("/api/install/revert", HTTP_POST, [] {
    if (!install::trial()) {
      sendResult(false, "This firmware is not on trial");
      return;
    }
    sendResult(true, nullptr);
    s_stock_requested = true;
  });
  // Once kept, returning to GeekMagic needs a tap on the radar, like an update.
  server.on("/api/install/stock", HTTP_POST, [] {
    const bool ok = install::stockAvailable() && takeAuthorization(UpdateMethod::Stock);
    sendResult(ok, "Tap the radar button to confirm the return to the original firmware");
    if (ok) s_stock_requested = true;
  });
  if (install::layoutSupported()) {
    server.on("/api/update/status", HTTP_GET, handleUpdateStatus);
    server.on("/api/update/check", HTTP_POST, [] {
      sendResult(!authorizationCurrent() && update::check(), "An update request is already active");
    });
    server.on("/api/update/arm", HTTP_POST, handleUpdateArm);
    server.on("/api/update/install", HTTP_POST, [] {
      sendResult(takeAuthorization(UpdateMethod::Online) && update::download(s_replace_stock),
                 "Tap the radar button to confirm an available update");
    });
    server.on("/api/update", HTTP_POST, handleUpdateDone, handleUpdateChunk);
  }
}

void pollUpdateTimeout() {
  if (s_upload_active && millis() - s_update_last_ms > 60000UL) {
    update::abortUpload();
    s_upload_active = s_upload_ok = s_upload_complete = false;
  }
  if (!authorizationCurrent()) {
    s_method = UpdateMethod::None;
    update::poll(WiFi.status() == WL_CONNECTED && !s_upload_active && !s_reboot_pending);
  }
}

const update::Notice& selection() { return selected; }
uint32_t updateArmedAt() { return s_armed_at; }
unsigned secondsLeft() { return (30000 - std::min<uint32_t>(30000, millis() - s_armed_at) + 999) / 1000; }

bool updateAwaitingTap() { return authorizationCurrent() && !s_confirmed; }

bool consumeUpdateTap(uint32_t pressed, uint32_t held) {
  if (!updateAwaitingTap() || held >= 700 || static_cast<int32_t>(pressed - s_armed_at) < 0) return false;
  s_confirmed = true;
  return true;
}

bool updateInProgress() { return update::transferring() || s_upload_active; }

bool rebootPending() { return s_reboot_pending || update::restartReady(); }

bool consumeStockReturnRequest() {
  const bool requested = s_stock_requested;
  s_stock_requested = false;
  return requested;
}

bool awaitingStockTap() { return updateAwaitingTap() && s_method == UpdateMethod::Stock; }

bool consumeRestartRequest() {
  const bool needed = s_restart_needed;
  s_restart_needed = false;
  return needed;
}

}  // namespace services::web
