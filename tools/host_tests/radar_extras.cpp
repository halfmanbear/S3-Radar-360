#include <cassert>
#include <cstdlib>
#include <cstring>

#include "services/radar_extras.h"
#include "services/weather_sampling.h"

using services::extras::TapAction;
using services::extras::Taps;
using namespace services::weather;

int main() {
  Taps taps;
  assert(taps.release(100, false) == TapAction::Select);
  assert(taps.release(200, true) == TapAction::None);
  assert(taps.tick(500, false) == TapAction::None);
  assert(taps.tick(501, false) == TapAction::Select);
  assert(taps.release(800, true) == TapAction::None);
  assert(taps.release(1100, true) == TapAction::Page);
  assert(taps.tick(1401, false) == TapAction::None);
  assert(taps.release(1500, true) == TapAction::None);
  assert(taps.release(1801, true) == TapAction::Select);
  assert(taps.tick(2500, true) == TapAction::None);
  assert(taps.tick(2500, false) == TapAction::Select);
  assert(taps.release(UINT32_MAX - 10, true) == TapAction::None);
  assert(taps.release(80, true) == TapAction::Page);
  assert(!services::extras::shortPress(39, 40, 6000));
  assert(services::extras::shortPress(40, 40, 6000));
  assert(services::extras::shortPress(1500, 40, 6000));
  assert(!services::extras::shortPress(6000, 40, 6000));
  using services::extras::autoSwitchDue;
  assert(!autoSwitchDue(100000, 0, 0, 0, 120000));        // 0 = stay
  assert(!autoSwitchDue(29999, 0, 30, 0, 120000));
  assert(autoSwitchDue(30000, 0, 30, 0, 120000));
  assert(!autoSwitchDue(200000, 0, 30, 100000, 120000));  // paused by the button
  assert(autoSwitchDue(220000, 0, 30, 100000, 120000));
  assert(autoSwitchDue(5000, 4294960000u, 10, 0, 120000));  // millis() wrap
  assert(services::extras::holdSteps(1499, 1500, 1000) == 0);
  assert(services::extras::holdSteps(1500, 1500, 1000) == 1);
  assert(services::extras::holdSteps(2499, 1500, 1000) == 1);
  assert(services::extras::holdSteps(2500, 1500, 1000) == 2);
  assert(services::extras::holdSteps(19999, 1500, 1000) == 19);

  constexpr time_t newest = 1798384800;
  constexpr char path[] = "/v2/radar/96efa604e2a6";
  assert(validFramePath(path));
  assert(validFramePath("/v2/radar/1798384800"));
  assert(!validFramePath("/v2/radar/"));
  assert(!validFramePath("/v2/radar/../elsewhere"));
  Entry entries[kHistory]{};
  size_t count = 0;
  for (int minutes : {60, 10, 30, 0, 10, 90, 50, 20, 40}) {
    insertObserved(entries, count, newest - minutes * 60, path);
  }
  assert(count == kHistory);
  for (size_t i = 0; i < count; ++i) {
    assert(entries[i].time == newest - static_cast<time_t>(i) * 600);
  }
  assert(inHistory(entries[6].time, newest));
  assert(!inHistory(newest - 3601, newest));
  assert(!inHistory(0, newest));
  assert(playbackIndex(0, 500) == 0);
  assert(playbackIndex(3, 0) == 0);
  assert(playbackIndex(3, 750) == 1);
  assert(playbackIndex(3, 2999) == 2);
  assert(playbackIndex(3, 3000) == 0);
  assert(!stale(newest, newest + 1199, false, true));
  assert(stale(newest, newest + 1200, false, true));
  assert(stale(newest, newest + 100, true, true));
  assert(stale(newest, newest + 100, false, false));

  Sampling tight, wide;
  assert(project({51.5f, -0.12f, 6.667f}, tight));
  assert(project({51.5f, -0.12f, 33.333f}, wide));
  assert(tight.zoom == 7 && wide.zoom == 7);
  assert(tight.x[0] > wide.x[0] && tight.y[0] > wide.y[0]);
  assert(tight.x[59] <= wide.x[60] && tight.x[60] >= wide.x[59]);
  assert(tight.y[59] <= wide.y[60] && tight.y[60] >= wide.y[59]);
  assert(project({84.99f, 179.99f, 33.333f}, wide));
  assert(texelOf(wide.x[0]) < (256 << wide.zoom) && texelOf(wide.x[kSide - 1]) >= (256 << wide.zoom));
  assert(!project({89.0f, 0.0f, 33.333f}, wide));

  char label[6];
  const auto check = [&](time_t stamp, const char* expected) {
    services::extras::formatTime(stamp, label);
    assert(strcmp(label, expected) == 0);
  };
  setenv("TZ", services::extras::timezoneRule(false), 1);
  tzset();
  check(0, "--:--");
  check(1784550600, "12:30");
  setenv("TZ", services::extras::timezoneRule(true), 1);
  tzset();
  check(1784550600, "13:30");
  check(1798384800, "15:20");
  // 2026-03-29 00:59 and 01:00 UTC.
  check(1774745940, "00:59");
  check(1774746000, "02:00");
}
