#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>
#include "services/update_package.h"

namespace services::update {
struct Notice {
  char version[16]{};
  char lines[4][25]{};
  uint8_t digest[32]{};
  bool matches(const uint8_t* header) const {
    return !memcmp(header + kDigestOffset, digest, sizeof(digest));
  }
  bool parse(const char* tag, const char* record) {
    *this = {};
    Version v{};
    if (strlen(tag) > 15 || !parseVersion(tag, v)) return false;
    strcpy(version, tag);
    if (!record || !*record) {
      strcpy(lines[0], "No release notes");
      return true;
    }
    char prefix[32];
    snprintf(prefix, sizeof(prefix), "RD03NOTES|%s|", tag);
    if (strncmp(record, prefix, strlen(prefix))) return false;
    record += strlen(prefix);
    for (auto& line : lines) {
      const char* end = strchr(record, '|');
      if (!end || end == record || end - record > 24) return false;
      for (auto p = record; p < end; ++p) if (*p < 32 || *p > 126) return false;
      memcpy(line, record, end - record);
      record = end + 1;
    }
    return !strncmp(record, "END", 3);
  }
};
// The app may arrive in arbitrary HTTP chunks. Verify the displayed record
// is present in the exact image covered by the package digest.
class RecordCheck {
  char expected[136]{};
  size_t offset = 0;
 public:
  void begin(const Notice& n) {
    offset = 0;
    expected[0] = 0;
    if (n.lines[3][0])
      snprintf(expected, sizeof(expected), "RD03NOTES|%s|%s|%s|%s|%s|END", n.version,
               n.lines[0], n.lines[1], n.lines[2], n.lines[3]);
  }
  void feed(const uint8_t* data, size_t length) {
    for (size_t i = 0; i < length && expected[offset]; ++i) {
      if (!offset) {
        auto p = static_cast<const uint8_t*>(memchr(data + i, 'R', length - i));
        if (!p) break;
        i = p - data;
      }
      offset = data[i] == expected[offset] ? offset + 1 : size_t(data[i] == 'R');
    }
  }
  bool found() const { return expected[offset] == 0; }
};

struct Schedule {
  uint32_t last = 0, interval = 0, retry = 60000;
  bool due(uint32_t now) const { return now - last >= interval; }
  void complete(uint32_t now, bool ok) {
    last = now;
    interval = ok ? 86400000 : retry;
    retry = ok ? 60000 : retry < 1800000 ? retry * 2 : 3600000;
  }
};
inline bool withinWindow(uint32_t now, uint32_t armed) { return now - armed < 30000; }
}
