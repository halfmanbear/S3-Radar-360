#pragma once

#include <cstdint>
#include <cstdio>
#include <ctime>

namespace services::extras {

inline constexpr uint32_t kDoubleTapMs = 300;

enum class TapAction { None, Range, Page };

struct Taps {
  bool pending = false;
  uint32_t released = 0;

  TapAction release(uint32_t when, bool weather_capable) {
    if (!weather_capable) return TapAction::Range;
    if (pending && when - released <= kDoubleTapMs) {
      pending = false;
      return TapAction::Page;
    }
    const bool previous = pending;
    pending = true;
    released = when;
    return previous ? TapAction::Range : TapAction::None;
  }

  TapAction tick(uint32_t now, bool button_down) {
    if (!pending || button_down || now - released <= kDoubleTapMs) return TapAction::None;
    pending = false;
    return TapAction::Range;
  }
};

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
