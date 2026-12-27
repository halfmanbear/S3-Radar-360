#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "services/adsb_client.h"

/** Small display-side state: feed badge and steady altitude colours. */
namespace ui::status {

enum class Feed : uint8_t { kLive, kCached, kNoData, kOffline };

/**
 * kOffline while Wi-Fi is down; kNoData once the newest aircraft list is older
 * than stale_ms (aircraft are hidden then); kCached when a refresh is overdue
 * (the last one failed) and the aircraft on screen are dead-reckoned.
 */
inline Feed feedState(bool wifi_up, unsigned long since_data_ms, unsigned long overdue_ms,
                      unsigned long stale_ms) {
  if (!wifi_up) return Feed::kOffline;
  if (since_data_ms > stale_ms) return Feed::kNoData;
  if (since_data_ms > overdue_ms) return Feed::kCached;
  return Feed::kLive;
}

/** Badge text, or nullptr while live (nothing is shown then). */
inline const char* feedBadge(Feed feed) {
  switch (feed) {
    case Feed::kCached: return "CACHED";
    case Feed::kNoData: return "NO DATA";
    case Feed::kOffline: return "OFFLINE";
    default: return nullptr;
  }
}

/**
 * Per-aircraft altitude used for the colour. Small changes (under
 * kHysteresisFt) keep the previous colour, a missing altitude keeps the last
 * known one, and a few feet above "ground" stays ground. Call steady() once
 * per aircraft per frame, between beginFrame() and endFrame().
 */
class AltitudeMemory {
 public:
  static constexpr int32_t kHysteresisFt = 150;

  void beginFrame() { next_count_ = 0; }

  int32_t steady(uint32_t hex, int32_t alt_ft) {
    using services::adsb::kAltGround;
    using services::adsb::kAltUnknown;
    int32_t shown = alt_ft;
    if (hex != 0) {
      for (size_t i = 0; i < count_; ++i) {
        if (hex_[i] != hex) continue;
        const int32_t prev = alt_[i];
        if (alt_ft == kAltUnknown) {
          shown = prev;
        } else if (prev == kAltGround) {
          if (alt_ft != kAltGround && alt_ft < kHysteresisFt) shown = prev;
        } else if (prev != kAltUnknown && alt_ft != kAltGround &&
                   std::abs(alt_ft - prev) < kHysteresisFt) {
          shown = prev;
        }
        break;
      }
      if (next_count_ < kSlots) {
        next_hex_[next_count_] = hex;
        next_alt_[next_count_] = shown;
        ++next_count_;
      }
    }
    return shown;
  }

  void endFrame() {
    for (size_t i = 0; i < next_count_; ++i) {
      hex_[i] = next_hex_[i];
      alt_[i] = next_alt_[i];
    }
    count_ = next_count_;
  }

 private:
  static constexpr size_t kSlots = services::adsb::kMaxAircraft;
  uint32_t hex_[kSlots] = {};
  int32_t alt_[kSlots] = {};
  size_t count_ = 0;
  uint32_t next_hex_[kSlots] = {};
  int32_t next_alt_[kSlots] = {};
  size_t next_count_ = 0;
};

}  // namespace ui::status
