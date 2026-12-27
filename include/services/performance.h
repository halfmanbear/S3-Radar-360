#pragma once

#ifndef PLANE_RADAR_HOST
#include <Arduino.h>
#include <atomic>

namespace services::perf {
// One writer per measurement. Readers in the web task only need a snapshot.
enum Metric { FeedParse, Selection, Tile, Decode, Frame, Forecast, Route, Release,
              State, Settings, Count };
struct Sample {
  std::atomic<uint32_t> last_us{0}, peak_us{0}, calls{0}, stack_free{0};
};
extern Sample samples[Count];
class Timer {
  Sample& sample;
  uint32_t start = micros();
 public:
  explicit Timer(Metric id) : sample(samples[id]) {}
  ~Timer() {
    const uint32_t elapsed = micros() - start;
    sample.last_us = elapsed;
    if (elapsed > sample.peak_us) sample.peak_us = elapsed;
    if ((sample.calls++ & 31) == 0) sample.stack_free = uxTaskGetStackHighWaterMark(nullptr);
  }
};
}
#endif
