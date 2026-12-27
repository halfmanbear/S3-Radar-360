#include "services/crash_trace.h"

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_freertos_hooks.h>

namespace services::trace {

namespace {

constexpr uint32_t kMagic = 0x7ace0b1d;

struct Rtc {
  uint32_t magic;
  uint32_t step[kTaskCount];
  uint32_t at_ms[kTaskCount];
  uint32_t idle0_ms;
  uint32_t last_ms;  // newest mark from any task
};

RTC_NOINIT_ATTR Rtc s_rtc;
Record s_previous{};

bool idleHook() {
  s_rtc.idle0_ms = millis();
  return true;  // once per tick is plenty
}

}  // namespace

void begin() {
  if (s_rtc.magic == kMagic) {
    // The run ended at the newest thing anyone noted, idle task included.
    const uint32_t end = int32_t(s_rtc.idle0_ms - s_rtc.last_ms) > 0 ? s_rtc.idle0_ms
                                                                      : s_rtc.last_ms;
    s_previous.valid = true;
    s_previous.uptime_ms = end;
    for (int i = 0; i < kTaskCount; ++i) {
      s_previous.step[i] = static_cast<uint8_t>(s_rtc.step[i]);
      s_previous.age_ms[i] = end - s_rtc.at_ms[i];
    }
    s_previous.idle0_age_ms = end - s_rtc.idle0_ms;
  }
  s_rtc = Rtc{};
  s_rtc.magic = kMagic;
  esp_register_freertos_idle_hook_for_cpu(idleHook, 0);
}

void mark(Task task, uint8_t step) {
  const uint32_t now = millis();
  s_rtc.step[task] = step;
  s_rtc.at_ms[task] = now;
  s_rtc.last_ms = now;
}

const Record& previous() { return s_previous; }

}  // namespace services::trace
