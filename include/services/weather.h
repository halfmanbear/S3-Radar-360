#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <cstdio>
#include <cstring>

namespace services::weather {

constexpr int kStep = 3;
constexpr int kSide = 120;
constexpr size_t kPixels = kSide * kSide;
/** A raster: kPixels premultiplied RGB565 cells, then kPixels coverage bytes
 *  (0 = clear, 255 = solid). Cell (i, j) is centred on screen pixel
 *  (i * kStep + 1, j * kStep + 1). */
constexpr size_t kRasterBytes = kPixels * (sizeof(uint16_t) + 1);
inline uint8_t* coverage(uint16_t* raster) { return reinterpret_cast<uint8_t*>(raster + kPixels); }
inline const uint8_t* coverage(const uint16_t* raster) {
  return reinterpret_cast<const uint8_t*>(raster + kPixels);
}
constexpr size_t kHistory = 7;
constexpr uint32_t kRefreshMs = 600000;

enum class Mode { Off, Latest, History };
enum class State { Off, Loading, Ready, Stale, Unavailable };

struct View {
  float lat;
  float lon;
  float outer_km;
  bool operator==(const View& other) const {
    return lat == other.lat && lon == other.lon && outer_km == other.outer_km;
  }
};

struct Frame {
  Frame(const uint16_t* raster = nullptr, time_t stamp = 0, State status = State::Off,
        time_t latest = 0)
      : pixels(raster), time(stamp), state(status), newest(latest ? latest : stamp) {}
  const uint16_t* pixels;
  time_t time;
  State state;
  time_t newest;  // the newest frame held, for "-40 min"
};

/** The frame's age label: "Latest", or minutes before the newest ("-40 min"). */
inline void formatAge(time_t frame, time_t newest, char (&label)[12]) {
  const long minutes = newest > frame ? static_cast<long>(newest - frame + 30) / 60 : 0;
  if (minutes <= 0) snprintf(label, sizeof(label), "Latest");
  else snprintf(label, sizeof(label), "-%ld min", minutes);
}

// The main loop owns the selected raster until its next call to snapshot().
void init();
bool available();
void request(View view, Mode mode, bool online);
Frame snapshot(View view, Mode mode, uint32_t now);

struct Entry {
  time_t time = 0;
  char path[80]{};
};

inline bool validFramePath(const char* path) {
  constexpr char kPrefix[] = "/v2/radar/";
  constexpr size_t kPrefixLen = sizeof(kPrefix) - 1;
  if (strncmp(path, kPrefix, kPrefixLen) != 0 || strlen(path) >= sizeof(Entry::path)) return false;
  const char* id = path + kPrefixLen;
  return *id && strspn(id, "0123456789abcdefABCDEF") == strlen(id);
}

inline void insertObserved(Entry (&entries)[kHistory], size_t& count, time_t stamp,
                           const char* path) {
  if (stamp <= 0) return;
  size_t pos = 0;
  while (pos < count && entries[pos].time > stamp) ++pos;
  if (pos == kHistory || (pos < count && entries[pos].time == stamp)) return;
  if (count < kHistory) ++count;
  for (size_t i = count - 1; i > pos; --i) entries[i] = entries[i - 1];
  entries[pos].time = stamp;
  snprintf(entries[pos].path, sizeof(entries[pos].path), "%s", path);
}

inline bool inHistory(time_t frame, time_t newest) {
  return frame > 0 && frame <= newest && newest - frame <= 3600;
}

inline size_t playbackIndex(size_t count, uint32_t elapsed_ms) {
  if (count == 0) return 0;
  constexpr uint32_t kFrameMs = 750;
  constexpr uint32_t kEndMs = 1500;
  const uint32_t lead = (count - 1) * kFrameMs;
  const uint32_t phase = elapsed_ms % (lead + kEndMs);
  return phase < lead ? phase / kFrameMs : count - 1;
}

inline bool stale(time_t frame, time_t now, bool failed, bool online) {
  return failed || !online || (now >= frame && now - frame >= 20 * 60);
}

}  // namespace services::weather
