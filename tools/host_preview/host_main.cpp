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
  Sampling sampling;
  if (!project(view, sampling)) return {nullptr, 0, State::Unavailable};
  static uint16_t pixels[kPixels];
  // C3_WEATHER_TILES=<dir> samples real RainViewer tiles, saved as raw
  // 256x256 RGBA files named <zoom>_<x>_<y>.rgba, like the firmware does.
  if (const char* dir = std::getenv("C3_WEATHER_TILES")) {
    const int world = kTile << sampling.zoom;
    for (int y = 0; y < kSide; ++y) {
      for (int x = 0; x < kSide; ++x) {
        uint16_t v = 0;
        const int sx = (sampling.x[x] % world + world) % world, sy = sampling.y[y];
        if (sy >= 0) {
          static std::map<std::string, std::string> tiles;
          const std::string name = std::string(dir) + "/" + std::to_string(sampling.zoom) + "_" +
                                   std::to_string(sx / kTile) + "_" + std::to_string(sy / kTile) + ".rgba";
          auto found = tiles.find(name);
          if (found == tiles.end()) found = tiles.emplace(name, slurp(name)).first;
          const std::string& tile = found->second;
          if (tile.size() != kTile * kTile * 4) {
            std::printf("need tile %d/%d/%d\n", sampling.zoom, sx / kTile, sy / kTile);
            return {nullptr, 0, State::Unavailable};
          }
          const auto* p = reinterpret_cast<const uint8_t*>(tile.data()) + ((sy % kTile) * kTile + sx % kTile) * 4;
          uint8_t r = p[0], g = p[1], b = p[2];
          recolourPrecip(r, g, b);  // as the firmware's tile decoder does
          if (p[3] >= 32) v = std::max<uint16_t>(1, ui::radar::rgb565(r, g, b));
        }
        pixels[y * kSide + x] = v;
      }
    }
    const char* when = std::getenv("C3_WEATHER_TIME");
    return {pixels, when ? static_cast<uint32_t>(std::atol(when)) : 1784550600u, State::Ready};
  }
  // A synthetic echo anchored 4 km east and 3 km north of the radar.
  Sampling echo;
  const float lat = view.lat + 3.0f / 111.0f;
  const float lon = view.lon + 4.0f / (111.0f * cos(view.lat * kPi / 180));
  if (!project({lat, lon, view.outer_km}, echo)) return {nullptr, 0, State::Unavailable};
  const int scale = 1 << (sampling.zoom - std::min(sampling.zoom, echo.zoom));
  const int echo_scale = 1 << (echo.zoom - std::min(sampling.zoom, echo.zoom));
  const int cx = echo.x[kSide / 2] * scale / echo_scale;
  const int cy = echo.y[kSide / 2] * scale / echo_scale;
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      const int dx = sampling.x[x] - cx;
      const int dy = sampling.y[y] - cy;
      const int d2 = dx * dx + 2 * dy * dy;
      pixels[y * kSide + x] = d2 < 12 ? ui::radar::rgb565(45, 117, 249)
          : d2 < 36 ? ui::radar::rgb565(94, 201, 250) : 0;
    }
  }
  return {pixels, 1784550600, State::Ready};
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
