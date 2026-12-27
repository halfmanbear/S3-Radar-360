#pragma once

#include <cstdint>
#include <cstdio>
#include <ctime>

namespace services::extras {

inline constexpr uint32_t kDoubleTapMs = 300;

/** Select: open or advance the aircraft card (or toggle the weather cards). */
enum class TapAction { None, Select, Page };

struct Taps {
  bool pending = false;
  uint32_t released = 0;

  TapAction release(uint32_t when, bool weather_capable) {
    if (!weather_capable) return TapAction::Select;
    if (pending && when - released <= kDoubleTapMs) {
      pending = false;
      return TapAction::Page;
    }
    const bool previous = pending;
    pending = true;
    released = when;
    return previous ? TapAction::Select : TapAction::None;
  }

  TapAction tick(uint32_t now, bool button_down) {
    if (!pending || button_down || now - released <= kDoubleTapMs) return TapAction::None;
    pending = false;
    return TapAction::Select;
  }
};

/**
 * Automatic page switching is due: the page has been shown for `dwell_s`
 * (0 = stay) and the button has not been used for `pause_ms`.
 */
inline bool autoSwitchDue(uint32_t now, uint32_t page_since, uint32_t dwell_s,
                          uint32_t button_ms, uint32_t pause_ms) {
  if (!dwell_s || now - page_since < dwell_s * 1000u) return false;
  return !button_ms || now - button_ms >= pause_ms;
}

/** Range steps a hold has earned: one at `first`, then one every `repeat`. */
inline uint32_t holdSteps(uint32_t held, uint32_t first, uint32_t repeat) {
  return held < first ? 0 : 1 + (held - first) / repeat;
}

inline bool shortPress(uint32_t held, uint32_t minimum, uint32_t reset_hold) {
  return held >= minimum && held < reset_hold;
}

inline const char* timezoneRule(bool uk) {
  return uk ? "GMT0BST,M3.5.0/1,M10.5.0/2" : "UTC0";
}

inline void formatTime(time_t now, char (&label)[6]) {
  if (now < 1577836800) {
    snprintf(label, sizeof(label), "--:--");
    return;
  }
  tm local{};
  if (!localtime_r(&now, &local) || !strftime(label, sizeof(label), "%H:%M", &local)) {
    snprintf(label, sizeof(label), "--:--");
  }
}

}  // namespace services::extras
