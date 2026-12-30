#include <chrono>
// Renders the radar (and status screens) on a PC from a captured adsb.fi
// response, using the same drawing code as the firmware. See build.sh.
#include <Arduino.h>
#include <ArduinoJson.h>

#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "hardware/display.h"
#include "hardware/display_font.h"
#include "services/adsb_store.h"
#include "services/device_settings.h"
#include "services/weather_sampling.h"
#include "ui/map_layer.h"
#include "services/radar_location.h"
#include "ui/radar_display.h"
#include "ui/radar_range.h"
#include "ui/status_screens.h"
#include "ui/theme.h"

HostSerial Serial;
static unsigned long s_now = 1000;
unsigned long millis() { return s_now; }
void hostSetMillis(unsigned long ms) { s_now = ms; }

LGFX tft;

namespace {

std::string slurp(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// --- embedded-font replacement: load the .vlw files from data/ at run time
std::vector<std::string> g_font_blobs;
lgfx::PointerWrapper g_font_data[5];
lgfx::VLWfont g_fonts[5];

void put16(std::ofstream& o, uint16_t v) { o.put(v & 0xFF).put(v >> 8); }
void put32(std::ofstream& o, uint32_t v) { put16(o, v & 0xFFFF); put16(o, v >> 16); }

/** Same RGB565 BI_BITFIELDS BMP the firmware serves at /screen.bmp. */
void writeBmpHeader(std::ofstream& o, int w, int h) {
  const uint32_t image = static_cast<uint32_t>(w) * h * 2;
  o.put('B').put('M');
  put32(o, 66 + image); put32(o, 0); put32(o, 66);
  put32(o, 40); put32(o, w); put32(o, static_cast<uint32_t>(-h));
  put16(o, 1); put16(o, 16); put32(o, 3); put32(o, image);
  put32(o, 2835); put32(o, 2835); put32(o, 0); put32(o, 0);
  put32(o, 0xF800); put32(o, 0x07E0); put32(o, 0x001F);
}

void savePanel(const std::string& path) {
  std::ofstream o(path, std::ios::binary);
  writeBmpHeader(o, tft.width(), tft.height());
  for (int y = 0; y < tft.height(); ++y) {
    for (int x = 0; x < tft.width(); ++x) {
      const uint32_t c = tft.readPixel(x, y);  // RGB565
      put16(o, static_cast<uint16_t>(c));
    }
  }
}

bool streamSink(const uint8_t* rows, size_t bytes, void* ctx) {
  static_cast<std::ofstream*>(ctx)->write(reinterpret_cast<const char*>(rows),
                                          static_cast<std::streamsize>(bytes));
  return true;
}

bool feed(const std::string& json_path, bool military_only) {
  services::adsb::Filter keep = ui::radar::aircraftFilter();
  keep.military_only = military_only;
  const std::string body = slurp(json_path);
  JsonDocument filter;
  services::adsb::buildFilter(filter);
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) {
    std::printf("bad json: %s\n", json_path.c_str());
    return false;
  }
  static services::adsb::Aircraft parsed[services::adsb::kMaxAircraft];
  const size_t n = services::adsb::parseAircraft(
      doc["ac"].as<JsonArray>(), parsed, ui::radar::maxAircraft(), keep,
      services::location::lat(), services::location::lon());
  services::adsb::publish(parsed, n);
  std::printf("%s: %u aircraft%s\n", json_path.c_str(), static_cast<unsigned>(n),
              military_only ? " (military only)" : "");
  return true;
}

}  // namespace

// --- stand-ins for the device identity (normally derived from the chip's MAC)
namespace services::device {
bool showRoleSymbols(bool) { return true; }
const char* aircraftOverrides(bool) { return ""; }
uint8_t brightness() {
  const char* value = std::getenv("C3_BRIGHTNESS");
  return value ? std::atoi(value) : 255;
}
bool showWeather() { return std::getenv("C3_WEATHER") != nullptr; }
bool showSweep() { return std::getenv("C3_SWEEP") != nullptr; }
bool showClock() { return !std::getenv("C3_HIDE_CLOCK"); }
const char* name() { return "plane-radar-a1b2"; }
const char* hostname() { return "plane-radar-a1b2"; }
const char* hostUrl() { return "plane-radar-a1b2.local"; }
const char* setupApName() { return "PlaneRadar-A1B2"; }
}  // namespace services::device

namespace services::weather {
bool available() { return services::device::showWeather(); }

Frame snapshot(View view, Mode mode, uint32_t) {
  if (mode == Mode::Off) return {};
  const char* when = std::getenv("C3_WEATHER_TIME");
  time_t stamp = when ? std::atol(when) : 1784550600;
  // C3_BENCH_REBUILD: a new frame every draw, as during playback.
  static time_t frames = 0;
  if (std::getenv("C3_BENCH_REBUILD")) stamp += ++frames;
  static uint16_t raster[kRasterBytes / sizeof(uint16_t)];
  static View cached{};
  static bool ready = false;
  if (ready && view == cached) return {raster, stamp, State::Ready};
  Sampling sampling;
  static Resampler resampler;
  if (!project(view, sampling) || !resampler.begin(sampling)) return {nullptr, 0, State::Unavailable};
  resampler.clear();
  // C3_WEATHER_TILES=<dir> samples real RainViewer tiles, saved as raw
  // 256x256 RGBA files named <zoom>_<x>_<y>.rgba, like the firmware does.
  const char* dir = std::getenv("C3_WEATHER_TILES");
  // Otherwise a synthetic echo anchored 4 km east and 3 km north of the radar.
  const double world = kTile << sampling.zoom;
  const double lat = (view.lat + 3.0 / 111.0) * kPi / 180;
  const int cx = int(floor((view.lon + 4.0 / (111.0 * cos(view.lat * kPi / 180)) + 180) * world / 360));
  const int cy = int(floor((1 - asinh(tan(lat)) / kPi) * world / 2));
  const int tiles = 1 << sampling.zoom;
  for (int ty = resampler.tile_y0; ty <= resampler.tile_y1; ++ty) {
    for (int column = resampler.tile_x0; column <= resampler.tile_x1; ++column) {
      resampler.selectTile(column, ty);
      const int tx = (column % tiles + tiles) % tiles;
      if (dir) {
        const std::string name = std::string(dir) + "/" + std::to_string(sampling.zoom) + "_" +
                                 std::to_string(tx) + "_" + std::to_string(ty) + ".rgba";
        const std::string tile = slurp(name);
        if (tile.size() != kTile * kTile * 4) {
          std::printf("need tile %d/%d/%d\n", sampling.zoom, tx, ty);
          return {nullptr, 0, State::Unavailable};
        }
        const auto* p = reinterpret_cast<const uint8_t*>(tile.data());
        for (int y = 0; y < kTile; ++y)
          for (int x = 0; x < kTile; ++x, p += 4) resampler.add(x, y, p[0], p[1], p[2], p[3]);
        continue;
      }
      for (int y = 0; y < kTile; ++y) {
        if (!resampler.rowUsed(y)) continue;
        for (int x = 0; x < kTile; ++x) {
          const int dx = column * kTile + x - cx, dy = ty * kTile + y - cy;
          const int d2 = dx * dx + 2 * dy * dy;
          if (d2 < 12) resampler.add(x, y, 45, 117, 249, 255);
          else if (d2 < 36) resampler.add(x, y, 94, 201, 250, 255);
        }
      }
    }
  }
  resampler.finish(raster);
  cached = view;
  ready = true;
  return {raster, stamp, State::Ready};
}
}  // namespace services::weather

bool displayFontInit() { return true; }
const lgfx::IFont* uiFont(UiFont font) { return &g_fonts[static_cast<size_t>(font)]; }

// usage: host_preview <data_dir> <out_dir> <lat> <lon> <range_idx> <mil 0|1> <snapshot.json>...
int main(int argc, char** argv) {
  if (argc < 8) {
    std::printf("usage: %s data_dir out_dir lat lon range_idx mil json...\n", argv[0]);
    return 2;
  }
  const std::string data_dir = argv[1];
  const std::string out_dir = argv[2];
  const bool mil = std::atoi(argv[6]) != 0;

  const int sizes[5] = {14, 16, 20, 22, 26};
  for (int i = 0; i < 5; ++i) {
    g_font_blobs.push_back(slurp(data_dir + "/ui_font_" + std::to_string(sizes[i]) + ".vlw"));
    g_font_data[i].set(reinterpret_cast<const uint8_t*>(g_font_blobs[i].data()),
                       g_font_blobs[i].size());
    if (!g_fonts[i].loadFont(&g_font_data[i])) {
      std::printf("font %d failed\n", sizes[i]);
      return 1;
    }
  }

  // C3_THEME=<preset number> picks a colour theme.
  ui::theme::init();
  if (const char* theme = std::getenv("C3_THEME")) {
    ui::theme::select(static_cast<uint8_t>(std::atoi(theme)));
  }
  tft.init();
  tft.setTextWrap(false);

  if (const char* notes = std::getenv("C3_NOTES")) {
    services::update::Notice notice;
    if (!notice.parse(std::getenv("C3_NEXT_VERSION"), notes)) return 7;
    statusScreenUpdateConfirm(notice, 30);
    savePanel(out_dir + "/confirm.bmp");
    if (std::getenv("C3_TEST_COUNTDOWN")) {
      // A sentinel outside the timer catches accidental full-screen clears.
      tft.drawPixel(180, 180, 0xffff);
      // A full-width sprite must stay clipped to the 96-pixel timer.
      tft.drawPixel(131, 303, 0xffff);
      tft.drawPixel(228, 303, 0xffff);
      statusScreenUpdateCountdown(10);
      statusScreenUpdateCountdown(9);
      if (tft.readPixel(180, 180) != 0xffff ||
          tft.readPixel(131, 303) != 0xffff ||
          tft.readPixel(228, 303) != 0xffff) return 8;
      tft.drawPixel(131, 303, 0);
      tft.drawPixel(228, 303, 0);
      savePanel(out_dir + "/tick.bmp");
      statusScreenUpdateConfirm(notice, 9);
      tft.drawPixel(180, 180, 0xffff);
      savePanel(out_dir + "/fresh.bmp");
    }
  }
  statusScreenPortal(services::device::setupApName());
  savePanel(out_dir + "/status_portal.bmp");
  statusScreenConnectingBegin("MyHomeNetwork");
  savePanel(out_dir + "/status_connecting.bmp");
  statusScreenConnected("192.168.1.57", 8080);
  savePanel(out_dir + "/status_connected.bmp");
  statusScreenConnectFailed();
  savePanel(out_dir + "/status_failed.bmp");
  statusScreenRevertHold(5);
  savePanel(out_dir + "/status_revert_hold.bmp");
  statusScreenStockConfirm("0.4.63", 30);
  savePanel(out_dir + "/status_stock_confirm.bmp");
  statusScreenReturningToStock();
  savePanel(out_dir + "/status_returning.bmp");

  services::location::save(std::atof(argv[3]), std::atof(argv[4]));
  ui::radar::rangeInit();
  ui::radar::rangeSet(static_cast<uint8_t>(std::atoi(argv[5])));
  ui::radar::setMilitaryOnly(mil);
  // Optional map: C3_MAP=<file made by the web page's map builder>,
  // C3_MAP_LAYERS=<toggle bit mask>.
  static std::string map_blob;
  if (const char* map_path = std::getenv("C3_MAP")) {
    map_blob = slurp(map_path);
    const bool ok = ui::map::attach(reinterpret_cast<const uint8_t*>(map_blob.data()),
                                    map_blob.size());
    std::printf("map %s: %s (%u bytes)\n", map_path, ok ? "ok" : "REJECTED",
                static_cast<unsigned>(map_blob.size()));
  }
  if (const char* rw = std::getenv("C3_RUNWAYS")) {
    ui::radar::setShowRunways(std::atoi(rw) != 0);
  }
  if (const char* show = std::getenv("C3_AC_SHOW")) {
    ui::radar::setAircraftShow(static_cast<uint8_t>(std::atoi(show)));
  }
  if (const char* layers = std::getenv("C3_MAP_LAYERS")) {
    ui::radar::setMapLayers(static_cast<uint8_t>(std::atoi(layers)));
  }
  // C3_UNITS=<altitude 0 ft / 1 FL / 2 m>,<speed 0 kt / 1 km/h / 2 mph>
  if (const char* u = std::getenv("C3_UNITS")) {
    int alt = 0, speed = 0;
    std::sscanf(u, "%d,%d", &alt, &speed);
    ui::radar::setAltUnit(alt);
    ui::radar::setSpeedUnit(speed);
  }
  // C3_FILTER=<min ft>,<max ft>,<max aircraft>,<ground 0/1>
  if (const char* f = std::getenv("C3_FILTER")) {
    int lo = 0, hi = 0, count = services::adsb::kMaxAircraft, ground = 0;
    std::sscanf(f, "%d,%d,%d,%d", &lo, &hi, &count, &ground);
    ui::radar::setMinAltFt(lo);
    ui::radar::setMaxAltFt(hi);
    ui::radar::setMaxAircraft(count);
    ui::radar::setShowGround(ground != 0);
  }
  services::adsb::init();
  ui::radarDisplayInit();
  // C3_NOTICE=<text> shows a badge, as the firmware does for a trial ("TRIAL 29m").
  if (const char* notice = std::getenv("C3_NOTICE")) ui::radarDisplaySetNotice(notice);

  // Successive snapshots (5 s apart) so trails build up like on the device.
  const bool replay = std::getenv("C3_REPLAY") != nullptr;
  for (int i = 7; i < argc; ++i) {
    s_now += 5000;
    if (!feed(argv[i], mil)) {
      return 1;
    }
    if (replay) {
      ui::radarDisplayDraw();
      savePanel(out_dir + "/replay-" + std::to_string(i - 7) + ".bmp");
      for (int ms = 250; ms < 5000; ms += 250) {
        s_now += 250;
        ui::radarDisplayRefreshAircraft();
      }
      s_now -= 4750;
    }
  }
  s_now += replay ? 4750 : 1200;
  if (const char* extra = std::getenv("C3_ADD_MS")) {
    s_now += static_cast<unsigned long>(std::atol(extra));  // e.g. to catch a blink phase
  }
  if (const char* presses = std::getenv("C3_CARD")) {
    for (int n = std::atoi(presses); n > 0; --n) ui::radarDisplaySelectNext();
  }
  ui::radarDisplayDraw();
  if (std::getenv("C3_BENCH")) {
    using Clock = std::chrono::steady_clock;
    auto start = Clock::now();
    for (int i = 0; i < 200; ++i) {
      s_now += 5;
      ui::radarDisplayDraw();
    }
    std::printf("draw_us %.2f\n", std::chrono::duration<double, std::micro>(
        Clock::now() - start).count() / 200);
  }
  savePanel(out_dir + "/radar.bmp");
  if (std::getenv("C3_CHECK_STATIC")) {
    ui::radarDisplayDraw();
    if (ui::displayStats().retained && ui::displayStats().pixels != 0) return 3;
    ui::radarDisplayHidden();
    if (ui::radarDisplayStreamFrame(nullptr, nullptr)) return 4;
    ui::radarDisplayDraw();
    if (ui::displayStats().pixels != 360 * 360) return 5;
  }
#ifdef RADAR_RETAINED
  if (ui::displayStats().retained == bool(std::getenv("C3_FAIL_DMA"))) return 6;
#endif

  if (services::weather::available()) {
    ui::radarDisplaySetWeatherPage(true);
    ui::radarDisplayDraw();
    savePanel(out_dir + "/weather.bmp");
    ui::radarDisplaySetWeatherPage(false);
    ui::radarDisplayDraw();
  }

  std::ofstream stream(out_dir + "/radar_stream.bmp", std::ios::binary);
  writeBmpHeader(stream, 360, 360);
  ui::radarDisplayStreamFrame(streamSink, &stream);
  std::printf("in range %u, beyond %u\n",
              static_cast<unsigned>(ui::radarDisplayInRangeCount()),
              static_cast<unsigned>(ui::radarDisplayBeyondCount()));
  return 0;
}
