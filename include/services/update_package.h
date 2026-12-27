#pragma once

#include <cstdint>
#include <cstddef>
#include <cstring>

namespace services::update {

// PRU1, board[16], version[32], little-endian app length, SHA-256[32].
constexpr size_t kHeaderSize = 88;
constexpr size_t kBoardOffset = 4;
constexpr size_t kVersionOffset = 20;
constexpr size_t kLengthOffset = 52;
constexpr size_t kDigestOffset = 56;

struct Version {
  uint32_t parts[3];
};

inline bool parseVersion(const char* text, Version& version) {
  if (*text == 'v') ++text;
  for (size_t i = 0; i < 3; ++i) {
    if (*text < '0' || *text > '9') return false;
    if (*text == '0' && text[1] >= '0' && text[1] <= '9') return false;
    uint32_t value = 0;
    do {
      if (value > (UINT32_MAX - (*text - '0')) / 10) return false;
      value = value * 10 + (*text++ - '0');
    } while (*text >= '0' && *text <= '9');
    version.parts[i] = value;
    if (*text != (i == 2 ? '\0' : '.')) return false;
    if (i < 2) ++text;
  }
  return true;
}

inline bool newerVersion(const char* candidate, const char* installed) {
  Version a{}, b{};
  if (!parseVersion(candidate, a) || !parseVersion(installed, b)) return false;
  for (size_t i = 0; i < 3; ++i) {
    if (a.parts[i] != b.parts[i]) return a.parts[i] > b.parts[i];
  }
  return false;
}

inline const char* validateHeader(const uint8_t (&header)[kHeaderSize], const char* target,
                                  const char* expected_version, size_t slot_size,
                                  size_t minimum, size_t& length) {
  if (memcmp(header, "PRU1", 4) != 0) return "Choose a radar update package (.pru)";
  const char* board = reinterpret_cast<const char*>(header + kBoardOffset);
  if (!memchr(board, 0, 16) || strcmp(board, target)) return "Update is for a different board";
  const char* version = reinterpret_cast<const char*>(header + kVersionOffset);
  Version parsed{};
  if (!memchr(version, 0, 32) || !parseVersion(version, parsed) ||
      (expected_version && strcmp(version, expected_version))) return "Invalid update version";
  size_t declared = 0;
  for (size_t i = 0; i < 4; ++i) declared |= size_t(header[kLengthOffset + i]) << (8 * i);
  if (declared < minimum || declared > slot_size) return "Update does not fit the inactive firmware slot";
  length = declared;
  return nullptr;
}

}  // namespace services::update
