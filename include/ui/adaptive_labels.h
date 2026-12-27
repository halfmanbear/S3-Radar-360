#pragma once

#include <cstddef>
#include <cstdint>

namespace ui::radar {

template <size_t Capacity>
class AdaptiveLabels {
 public:
  bool compact() const { return compact_; }

  bool update(size_t count, bool fits, uint32_t now) {
    if (count >= 5 || !fits) {
      compact_ = true;
      fitting_ = false;
    } else if (compact_ && count <= 3) {
      if (!fitting_) {
        fitting_ = true;
        fit_since_ = now;
      }
      if (now - fit_since_ >= 2000) reset();
    } else {
      fitting_ = false;
    }
    return compact_;
  }

  void reset() { *this = {}; }

  uint32_t select(const uint32_t* nearest, size_t count, uint32_t now, bool advance) {
    // Forget departed aircraft, so a returning aircraft can get another turn.
    size_t retained = 0;
    bool present = false;
    for (size_t i = 0; i < count; ++i) present |= nearest[i] == selected_;
    for (size_t i = 0; i < visited_count_; ++i) {
      for (size_t j = 0; j < count; ++j) {
        if (visited_[i] != nearest[j]) continue;
        visited_[retained++] = visited_[i];
        break;
      }
    }
    visited_count_ = retained;
    if (!count) return selected_ = 0;
    if (present && !advance && now - selected_since_ < 5000) return selected_;
    if (visited_count_ == count) visited_count_ = 0;
    uint32_t next = 0;
    for (size_t i = 0; i < count; ++i) {
      if (nearest[i] == selected_ && count > 1) continue;
      bool visited = false;
      for (size_t j = 0; j < visited_count_; ++j) visited |= nearest[i] == visited_[j];
      if (!visited) { next = nearest[i]; break; }
    }
    if (!next) {
      visited_count_ = 0;
      next = nearest[0] == selected_ && count > 1 ? nearest[1] : nearest[0];
    }
    visited_[visited_count_++] = next;
    selected_since_ = now;
    return selected_ = next;
  }

 private:
  bool compact_ = false;
  bool fitting_ = false;
  uint32_t fit_since_ = 0;
  uint32_t selected_since_ = 0;
  uint32_t selected_ = 0;
  size_t visited_count_ = 0;
  uint32_t visited_[Capacity] = {};
};

}  // namespace ui::radar
