#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// Country flags for the aircraft card.

namespace data::flags {

constexpr int kW = 16;
constexpr int kH = 12;

struct Flag {
  char code[3];             // ISO 3166 alpha-2, such as "GB"
  uint16_t px[kW * kH];     // RGB565, row by row
};

extern const Flag kFlags[];
extern const size_t kFlagCount;

/** The flag for a two-letter country code (any case), or nullptr. */
inline const uint16_t* find(const char* code) {
  if (!code || !code[0] || !code[1] || code[2]) return nullptr;
  const char key[3] = {static_cast<char>(code[0] & ~0x20), static_cast<char>(code[1] & ~0x20), 0};
  size_t lo = 0, hi = kFlagCount;
  while (lo < hi) {
    const size_t mid = (lo + hi) / 2;
    const int c = strcmp(kFlags[mid].code, key);
    if (c == 0) return kFlags[mid].px;
    if (c < 0) lo = mid + 1; else hi = mid;
  }
  return nullptr;
}

}  // namespace data::flags