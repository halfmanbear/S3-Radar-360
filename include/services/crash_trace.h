#pragma once

#include <cstdint>

/**
 * Crash breadcrumbs. Each task notes the step it is on in memory that survives
 * a watchdog restart (but not a power cut), along with the last time core 0's
 * idle task ran. After an abnormal restart the web page's health section shows
 * where each task was, which says what froze.
 */
namespace services::trace {

enum Task : uint8_t { kLoop = 0, kAdsb, kWeather, kTaskCount };

/** Steps, per task. */
enum Step : uint8_t {
  kLoopButton = 1, kLoopWifi, kLoopWeather, kLoopFetchSync, kLoopRender, kLoopIdle,
  kAdsbRequest = 1, kAdsbParse, kAdsbPublish, kAdsbWait,
  kWeatherTimeline = 1, kWeatherTile, kWeatherDecode, kWeatherPolls, kWeatherSleep,
};

struct Record {
  bool valid;
  /** Step of each task, and how long before the restart it was noted (ms). */
  uint8_t step[kTaskCount];
  uint32_t age_ms[kTaskCount];
  /** How long before the restart core 0's idle task last ran (ms). */
  uint32_t idle0_age_ms;
  uint32_t uptime_ms;
};

#ifdef ARDUINO
/** Call first in setup(): keeps the previous run's record, then starts afresh. */
void begin();
void mark(Task task, uint8_t step);
/** What the run before this one left behind. */
const Record& previous();
#else
inline void begin() {}
inline void mark(Task, uint8_t) {}
#endif

}  // namespace services::trace
