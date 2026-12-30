/**
 * Plane Radar — WiFi setup, then radar UI on the round 360x360 GC9B72 display.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <atomic>

#include "config.h"
#include "services/crash_trace.h"
#include "hardware/display.h"
#include "services/adsb_client.h"
#include "services/boot_guard.h"
#include "services/device_settings.h"
#include "services/firmware_update.h"
#include "services/install.h"
#include "services/map_store.h"
#include "services/radar_location.h"
#include "services/radar_extras.h"
#include "services/forecast.h"
#include "services/route.h"
#include "services/weather.h"
#include "services/web_ui.h"
#include "services/wifi_setup.h"
#include "ui/radar_display.h"
#include "ui/radar_range.h"
#include "ui/status_screens.h"
#include "ui/sun.h"
#include "ui/theme.h"

#include <esp_heap_caps.h>
#include <mbedtls/platform.h>

namespace {

// The framework puts every TLS allocation (about 40 KB per connection) in
// internal RAM, which the display's DMA buffers also need: with the weather
// and aircraft feeds both connecting, internal RAM ran out and the weather
// fetch failed. Prefer PSRAM, and fall back to internal RAM.
void* tlsCalloc(size_t count, size_t size) {
  void* p = heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : heap_caps_calloc(count, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

bool g_radar_visible = false;
bool g_weather_page = false;
/** When the current page was shown, and when the button was last used. */
uint32_t g_page_since_ms = 0;
uint32_t g_button_ms = 0;
services::extras::Taps g_taps;

void updateWeatherRequest() {
  const bool online = WiFi.status() == WL_CONNECTED && !services::web::updateInProgress();
  using services::weather::Mode;
  const Mode mode = !g_radar_visible ? Mode::Off
      : g_weather_page ? Mode::History
      : services::device::showWeather() ? Mode::Latest : Mode::Off;
  services::weather::request({static_cast<float>(services::location::lat()),
                              static_cast<float>(services::location::lon()),
                              ui::radar::rangeCurrent().outer_km}, mode, online);
}
std::atomic<bool> g_fetch_paused{false};
unsigned long g_wifi_down_since = 0;
unsigned long g_last_reconnect_ms = 0;
unsigned long g_last_redraw_ms = 0;

unsigned long redrawInterval() {
  constexpr unsigned long kSweepFrameIntervalMs = 50;
  const bool animate = !g_weather_page && services::device::showSweep();
#ifdef RADAR_RETAINED
  if (ui::displayStats().retained && !animate) return 100;
#endif
  return animate ? kSweepFrameIntervalMs : config::kRadarRedrawIntervalMs;
}

bool radarRedrawDue() {
  const unsigned long interval = redrawInterval();
  const unsigned long now = millis();
  if (now - g_last_redraw_ms < interval) return false;
  g_last_redraw_ms = now;
  return true;
}
/** While non-zero, the "Connected / web address" screen stays up until this time. */
unsigned long g_info_screen_until_ms = 0;

/** After joining Wi-Fi at boot: show where the web page lives for a moment. */
void showConnectedInfo() {
  bootButtonClearTaps();
  g_taps.pending = false;
  ui::radarDisplayHidden();
  statusScreenConnected(WiFi.localIP().toString().c_str(),
                        services::device::httpPort());
  g_radar_visible = false;
  g_info_screen_until_ms = millis() + config::kConnectedScreenMs;
  if (g_info_screen_until_ms == 0) {
    g_info_screen_until_ms = 1;
  }
}

void showRadarIfConnected() {
  if (WiFi.status() != WL_CONNECTED) {
    g_radar_visible = false;
    return;
  }
  g_radar_visible = true;
  updateWeatherRequest();
  ui::radarDisplayDraw();
  g_last_redraw_ms = millis();
}

void onRangeTap() {
  ui::radar::rangeNext();
  char range_label[12];
  ui::radar::formatCurrentRing3Label(range_label, sizeof(range_label));
  Serial.printf("Range: %s (outer ~%.0f km)\n", range_label,
                ui::radar::rangeCurrent().outer_km);

  services::adsb::syncFetchSettings();
  updateWeatherRequest();
  if (!ui::displayStats().retained && !services::weather::available() &&
      g_radar_visible && WiFi.status() == WL_CONNECTED) {
    ui::radarDisplayDraw();
    g_last_redraw_ms = millis();
  }
}

void redrawAfterAction(uint32_t recognized) {
  if (ui::displayStats().retained && g_radar_visible && !services::web::updateAwaitingTap()) {
    g_last_redraw_ms = millis();
    ui::radarDisplayAction(recognized);
  }
}

void showWeatherPage(bool on) {
  g_weather_page = on;
  g_page_since_ms = millis();
  ui::radarDisplaySetWeatherPage(on);
  updateWeatherRequest();
}

void applyTap(services::extras::TapAction action) {
  using services::extras::TapAction;
  if (action != TapAction::Select && action != TapAction::Page) return;
  if (!g_radar_visible) return;
  const uint32_t recognized = micros();
  if (action == TapAction::Select) ui::radarDisplaySelectNext();
  if (action == TapAction::Page) showWeatherPage(!g_weather_page);
  redrawAfterAction(recognized);
}

/** Switch pages by themselves, as set on the web page. */
void autoSwitchPages() {
  if (!g_radar_visible || g_info_screen_until_ms || !services::weather::available() ||
      WiFi.status() != WL_CONNECTED || ui::radarDisplayCardOpen()) {
    g_page_since_ms = millis();  // count from when the page can switch
    return;
  }
  const uint32_t dwell = g_weather_page ? services::device::autoWeatherSeconds()
                                        : services::device::autoFlightSeconds();
  if (!services::extras::autoSwitchDue(millis(), g_page_since_ms, dwell, g_button_ms,
                                       config::kAutoSwitchPauseMs)) return;
  const uint32_t recognized = micros();
  showWeatherPage(!g_weather_page);
  redrawAfterAction(recognized);
}

/** Range steps already taken during the current hold. */
uint32_t g_hold_steps = 0;

/** Step the range to match how long the button has been held. */
void stepRangeForHold(uint32_t held) {
  const uint32_t steps = services::extras::holdSteps(held, config::kBootRangeHoldMs,
                                                     config::kBootRangeRepeatMs);
  if (steps <= g_hold_steps) return;
  const uint32_t recognized = micros();
  if (g_hold_steps == 0) {
    applyTap(g_taps.tick(millis(), false));  // a tap just before the hold
    ui::radarDisplayCloseCard();
  }
  for (; g_hold_steps < steps; ++g_hold_steps) onRangeTap();
  redrawAfterAction(recognized);
}

/** Hold past this during a trial and the screen counts down to the return to GeekMagic. */
constexpr uint32_t kTrialHoldScreenMs = 3000;

/**
 * Trial installation: show how long the button must still be held. True
 * while that screen is up. bootButtonPollLongPress() does the return itself.
 */
bool g_trial_hold_shown = false;

/**
 * While the location is still the built-in placeholder, start at the one the
 * original GeekMagic firmware was set to.
 */
void importStockLocation() {
  // The setup portal saves the placeholder from its text form, so compare
  // to within about 10 m rather than exactly.
  if (fabs(services::location::lat() - config::kDefaultRadarLat) > 1e-4 ||
      fabs(services::location::lon() - config::kDefaultRadarLon) > 1e-4) {
    return;
  }
  services::install::StockSettings stock;
  if (!services::install::stockAvailable()) return;
  if (services::install::stockSettings(stock) && stock.has_location) {
    Serial.println("Using the location saved by the original firmware");
    services::location::save(stock.lat, stock.lon);
    // Also as a preset, so it can be picked again after trying other places.
    services::location::addPlace("GeekMagic", stock.lat, stock.lon);
  } else {
    Serial.println("Location: the original firmware's settings could not be read");
  }
  memset(&stock, 0, sizeof(stock));
}

bool showTrialHold(uint32_t held) {
  static unsigned shown = 0;
  g_trial_hold_shown = held >= kTrialHoldScreenMs;
  if (held < kTrialHoldScreenMs) {
    if (shown) {
      shown = 0;
      g_hold_steps = 0;
      bootButtonClearTaps();  // the release of this hold is not a tap
      g_radar_visible = false;  // redraw the radar
    }
    return false;
  }
  const unsigned left =
      (services::install::kRevertHoldMs - std::min(held, services::install::kRevertHoldMs) + 999) /
      1000;
  if (left != shown) {
    ui::radarDisplayHidden();
    statusScreenRevertHold(left);
    shown = left;
  }
  return true;
}

/** Badge on the radar while the installation is on trial. */
void updateTrialNotice() {
  static char notice[16];
  static uint32_t shown = UINT32_MAX;
  if (!services::install::trial()) {
    if (shown != UINT32_MAX) {
      shown = UINT32_MAX;
      ui::radarDisplaySetNotice(services::boot::safeMode() ? "SAFE MODE" : nullptr);
    }
    return;
  }
  const uint32_t left = services::install::trialSecondsLeft();
  const uint32_t step = left >= 60 ? (left + 59) / 60 * 60 : left;
  if (step == shown) return;
  shown = step;
  if (left >= 60) snprintf(notice, sizeof(notice), "TRIAL %um", unsigned((left + 59) / 60));
  else snprintf(notice, sizeof(notice), "TRIAL %us", unsigned(left));
  ui::radarDisplaySetNotice(notice);
}

void handleBootButton() {
  bootButtonPollLongPress();
  uint32_t released = 0;
  uint32_t held = 0;
  // While held, the range steps on its own: first after 1.5 s, then each second.
  if (bootButtonHeld(held)) g_button_ms = millis() ? millis() : 1;
  // No range steps while an update waits for its tap or is being installed.
  const bool updating =
      services::web::updateAwaitingTap() || services::web::updateInProgress();
  if (services::install::trial() && showTrialHold(bootButtonHeld(held) ? held : 0)) return;
  if (bootButtonHeld(held) && !g_info_screen_until_ms && !updating &&
      held < config::kBootResetHoldMs) {
    stepRangeForHold(held);
  }
  while (bootButtonConsumeTap(released, held)) {
    g_button_ms = millis() ? millis() : 1;
    if (services::web::consumeUpdateTap(released - held, held)) {
      g_taps.pending = false;
      continue;
    }
    if (g_info_screen_until_ms) {
      g_info_screen_until_ms = 0;
      g_taps.pending = false;
      bootButtonClearTaps();
      return;
    }
    if (held >= config::kBootRangeHoldMs) {
      if (!updating) stepRangeForHold(held);  // any step the loop missed before release
      g_hold_steps = 0;
      continue;
    }
    g_hold_steps = 0;
    if (held >= config::kBootTapMaxMs) continue;
    applyTap(g_taps.release(released, services::weather::available()));
  }
  applyTap(g_taps.tick(millis(), wifiBootButtonPressed()));
}

// ADS-B fetch runs on its own task: the HTTPS request blocks for ~1-2 s, and
// keeping it off the main loop lets the radar keep redrawing (dead-reckoned) at
// 4 Hz throughout. The task publishes into the shared aircraft buffer under a
// lock; the render loop reads a snapshot.
void adsbFetchTask(void*) {
  for (;;) {
    if (WiFi.status() == WL_CONNECTED && !g_fetch_paused.load() && !services::web::updateInProgress()) {
      services::adsb::fetchUpdate();
    }
    // Sleeps the poll interval, or wakes early when a setting changed.
    services::trace::mark(services::trace::kAdsb, services::trace::kAdsbWait);
    services::adsb::waitForNextFetch(ui::radar::fetchIntervalMs());
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("S3-Radar-360");
  // First: may return to the original firmware after an unconfirmed trial restart.
  services::install::begin();
  if (psramFound()) mbedtls_platform_set_calloc_free(tlsCalloc, free);

  services::trace::begin();
  services::boot::begin();
  bootButtonInit();
  services::device::init();
  ui::theme::init();
  displayInit();
  // Something on screen straight away, so a black screen always means the
  // display itself (wiring / power) and not a later start-up step.
  statusScreenBoot(config::kFirmwareVersion,
                   services::boot::safeMode() ? "Safe mode" : nullptr);
  // Grab the strip buffer while the heap is still unfragmented.
  services::update::setDisplayReady(ui::radarDisplayInit());
  // The saved location first: the map store picks the map nearest to it.
  services::location::init();
  importStockLocation();
  services::mapstore::init();
  if (services::boot::safeMode()) {
    ui::radarDisplaySetNotice("SAFE MODE");
  }
  if (wifiShowsSetupScreenOnBoot()) {
    statusScreenPortal();
  }
  ui::radar::rangeInit();
  services::route::init();
  services::forecast::init();
  services::weather::init();
  // SNTP tracks UTC. The saved POSIX rule controls local formatting.
  configTzTime(services::extras::timezoneRule(services::device::ukTimezone()),
               "pool.ntp.org", "time.nist.gov");
  services::adsb::init();

  if (wifiSetupConnect()) showConnectedInfo();
  bootButtonClearTaps();

  // Start the background ADS-B fetch on core 0, away from the render loop on core 1.
  g_fetch_paused.store(services::boot::skipFetch());
  if (!services::adsb::initFetchSettings() ||
      // Idle priority: a long parse then shares core 0 with the idle task
      // instead of starving it, which the watchdog would take for a freeze.
      xTaskCreatePinnedToCore(adsbFetchTask, "adsb", 16384, nullptr, tskIDLE_PRIORITY,
                              nullptr, 0) != pdPASS) {
    Serial.println("Unable to start ADS-B task");
  }
}

void loop() {
  using namespace services::trace;
  services::boot::loop();
  updateTrialNotice();
  if (services::web::consumeStockReturnRequest()) {
    delay(400);  // let the browser receive the reply
    ui::radarDisplayHidden();
    statusScreenReturningToStock();
    services::install::returnToStock("requested on the web page");
    g_radar_visible = false;  // still here: the original firmware was not intact
  }
  mark(kLoop, kLoopButton);
  handleBootButton();
  if (g_trial_hold_shown) {  // keep the countdown on screen until the button is let go
    delay(10);
    return;
  }
  autoSwitchPages();
  mark(kLoop, kLoopWifi);
  wifiLoop();
  mark(kLoop, kLoopWeather);
  updateWeatherRequest();
  mark(kLoop, kLoopFetchSync);
  services::adsb::syncFetchSettings();
  mark(kLoop, kLoopRender);
  services::web::pollUpdateTimeout();
  g_fetch_paused.store(services::boot::skipFetch());
  static unsigned showing_update_prompt = 0;
  static uint32_t prompt_started = 0;
  if (services::web::updateAwaitingTap()) {
    const unsigned seconds = services::web::secondsLeft();
    const uint32_t armed = services::web::updateArmedAt();
    if (!showing_update_prompt || prompt_started != armed) {
      prompt_started = armed;
      ui::radarDisplayHidden();
      if (services::web::awaitingStockTap()) {
        statusScreenStockConfirm(services::install::stockVersion(), seconds);
      } else {
        statusScreenUpdateConfirm(services::web::selection(), seconds);
      }
      showing_update_prompt = seconds;
      g_radar_visible = false;
      g_info_screen_until_ms = 0;
    } else if (seconds != showing_update_prompt) {
      statusScreenUpdateCountdown(seconds);
      showing_update_prompt = seconds;
    }
    delay(10);
    return;
  }
  showing_update_prompt = 0;

  // Wherever the location was changed from (web page, setup form, reset),
  // switch to the stored map for the new spot.
  static double map_lat = 1000.0;
  static double map_lon = 1000.0;
  if (map_lat != services::location::lat() || map_lon != services::location::lon()) {
    map_lat = services::location::lat();
    map_lon = services::location::lon();
    services::mapstore::selectForLocation();
  }

  // Automatic day theme: look at the sun once a minute, once the clock is set.
  static uint32_t sun_checked_ms = 0;
  static bool sun_auto = false;
  const bool auto_day = ui::theme::autoDaylight();
  if (auto_day && (!sun_auto || millis() - sun_checked_ms >= 60000)) {
    const time_t now = time(nullptr);
    if (now >= 1577836800) {
      sun_checked_ms = millis();
      sun_auto = true;
      ui::theme::setDaytime(ui::sun::isDay(now, services::location::lat(),
                                           services::location::lon()));
    }
  } else if (!auto_day) {
    sun_auto = false;  // check straight away when it is switched on again
  }

  if (services::web::rebootPending()) {
    Serial.println("Restarting on request");
    delay(400);  // let the browser receive the reply
    ESP.restart();
  }

  const bool wifi_up = WiFi.status() == WL_CONNECTED;
  ui::radarDisplaySetOnline(wifi_up);
  if (!wifi_up) {
    g_info_screen_until_ms = 0;
    if (g_wifi_down_since == 0) {
      g_wifi_down_since = millis();
      if (g_radar_visible) Serial.println("WiFi lost — will reconnect");
    }
    if (g_radar_visible && radarRedrawDue()) {
      ui::radarDisplayRefreshAircraft();
    }

    const unsigned long down_ms = millis() - g_wifi_down_since;
    if (down_ms >= config::kWifiDownGraceMs &&
        millis() - g_last_reconnect_ms >= config::kWifiReconnectIntervalMs) {
      g_last_reconnect_ms = millis();
      if (wifiReconnect()) {
        g_wifi_down_since = 0;
        showRadarIfConnected();
      } else {
        g_radar_visible = false;
        statusScreenConnectFailed();
        updateWeatherRequest();
      }
    }
  } else {
    g_wifi_down_since = 0;
    if (g_info_screen_until_ms != 0) {
      if (static_cast<long>(millis() - g_info_screen_until_ms) >= 0) {
        g_info_screen_until_ms = 0;
      }
    } else if (!g_radar_visible) {
      showRadarIfConnected();
    } else if (radarRedrawDue()) {
      ui::radarDisplayRefreshAircraft();
    }
  }

  mark(kLoop, kLoopIdle);
#ifdef RADAR_RETAINED
  if (ui::displayStats().retained && g_radar_visible) {
    const auto elapsed = millis() - g_last_redraw_ms;
    const auto interval = redrawInterval();
    delay(elapsed >= interval ? 1 : std::min(5UL, interval - elapsed));
    return;
  }
#endif
  delay(10);
}
