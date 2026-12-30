#include "services/map_store.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "services/boot_guard.h"
#include "services/install.h"
#include "services/radar_location.h"
#include "ui/map_layer.h"

namespace services::mapstore {

namespace {

constexpr char kPartitionLabel[] = "storage";
constexpr char kMountPoint[] = "/gmfs";
constexpr char kUploadPath[] = "/s3-radar-360/upload.tmp";
constexpr char kPlainMagic[4] = {'C', '3', 'M', 'P'};
constexpr char kPackedMagic[4] = {'C', '3', 'M', 'Z'};
constexpr size_t kReadChunk = 16 * 1024;

bool s_mounted = false;
Entry s_entries[kMaxMaps];
size_t s_count = 0;
uint32_t s_next_id = 1;
int s_active = -1;
/** The map being drawn, in PSRAM. */
uint8_t* s_loaded = nullptr;

fs::File s_upload;
bool s_upload_ok = false;
size_t s_expected_bytes = 0;
size_t s_written = 0;
/** Old map for the same spot, removed only once the new one is in place. */
int s_replace_index = -1;

uint32_t readU32(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

void pathFor(uint32_t id, char* out, size_t size) {
  snprintf(out, size, "%s/map-%lu.c3m", kDir, static_cast<unsigned long>(id));
}

float distanceKm(double lat_a, double lon_a, double lat_b, double lon_b) {
  const float dx = static_cast<float>(lon_a - lon_b) * 111.0f *
                   cosf(static_cast<float>(lat_b) * 0.01745329252f);
  const float dy = static_cast<float>(lat_a - lat_b) * 111.0f;
  return sqrtf(dx * dx + dy * dy);
}

float distanceKm(double lat, double lon) {
  return distanceKm(lat, lon, location::lat(), location::lon());
}

void* psramAlloc(size_t bytes) {
  return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

/**
 * Read the start of a map file. Fills `stored`/`bytes`/`lat`/`lon` from the
 * plain header (directly, or the copy in a compressed file's header).
 */
bool readHeader(fs::File& file, Entry& out) {
  uint8_t head[kPackedHeaderSize];
  const size_t got = file.read(head, sizeof(head));
  const uint8_t* plain = head;
  if (got >= ui::map::kHeaderSize && memcmp(head, kPlainMagic, 4) == 0) {
    out.stored = file.size();
    out.packed = false;
  } else if (got == kPackedHeaderSize && memcmp(head, kPackedMagic, 4) == 0 &&
             memcmp(head + 8, kPlainMagic, 4) == 0) {
    plain = head + 8;
    out.stored = file.size();
    out.packed = true;
    if (readU32(head + 4) + kPackedHeaderSize != out.stored) return false;
  } else {
    return false;
  }
  out.bytes = readU32(plain + 8);
  out.lat = static_cast<int32_t>(readU32(plain + 16)) * 1e-7;
  out.lon = static_cast<int32_t>(readU32(plain + 20)) * 1e-7;
  return out.bytes >= ui::map::kHeaderSize && out.bytes <= kMaxMapBytes &&
         (out.packed || out.bytes == out.stored);
}

bool readAll(fs::File& file, uint8_t* out, size_t bytes) {
  size_t done = 0;
  while (done < bytes) {
    const size_t got = file.read(out + done, std::min(kReadChunk, bytes - done));
    if (got == 0) return false;
    done += got;
  }
  return true;
}

/** Load a map file into a new PSRAM buffer and validate it. nullptr on failure. */
uint8_t* loadFile(const char* path, Entry* header_out = nullptr) {
  fs::File file = LittleFS.open(path, "r");
  if (!file) return nullptr;
  Entry header{};
  if (!readHeader(file, header)) return nullptr;
  if (header_out != nullptr) *header_out = header;
  uint8_t* map = static_cast<uint8_t*>(psramAlloc(header.bytes));
  if (map == nullptr) {
    Serial.printf("map: no PSRAM for a %u KB map\n", unsigned(header.bytes / 1024));
    return nullptr;
  }
  bool ok = false;
  if (!header.packed) {
    file.seek(0);
    ok = readAll(file, map, header.bytes);
  } else {
    // Compressed: the plain header was already read; inflate the rest.
    const size_t packed = header.stored - kPackedHeaderSize;
    uint8_t* in = static_cast<uint8_t*>(psramAlloc(packed));
    file.seek(8);
    ok = in != nullptr && readAll(file, map, ui::map::kHeaderSize) && readAll(file, in, packed) &&
         inflateRaw(in, packed, map + ui::map::kHeaderSize, header.bytes - ui::map::kHeaderSize);
    free(in);
  }
  ui::map::Info info;
  if (!ok || !ui::map::validate(map, header.bytes, &info) || info.bytes != header.bytes) {
    free(map);
    return nullptr;
  }
  return map;
}

/** Rebuild the index from the files in kDir. */
void scan() {
  s_count = 0;
  if (!s_mounted) return;
  fs::File dir = LittleFS.open(kDir);
  if (!dir || !dir.isDirectory()) return;
  bool stale_upload = false;
  for (fs::File file = dir.openNextFile(); file; file = dir.openNextFile()) {
    const char* name = strrchr(file.name(), '/');
    name = name != nullptr ? name + 1 : file.name();
    if (strcmp(name, kUploadPath + sizeof(kDir)) == 0) {
      stale_upload = !s_upload;  // left by an upload a restart interrupted
      continue;
    }
    const unsigned long id = strncmp(name, "map-", 4) == 0 ? strtoul(name + 4, nullptr, 10) : 0;
    char expected[48];
    pathFor(id, expected, sizeof(expected));
    if (file.isDirectory() || id == 0 || id > 0xFFFFFFF ||
        strcmp(name, expected + sizeof(kDir)) != 0) {
      continue;  // not one of ours
    }
    s_next_id = std::max<uint32_t>(s_next_id, id + 1);
    Entry e{};
    e.id = id;
    if (s_count < kMaxMaps && readHeader(file, e)) s_entries[s_count++] = e;
  }
  dir.close();
  if (stale_upload) LittleFS.remove(kUploadPath);
  // Oldest first, so a replacement is found after the map it replaces.
  std::sort(s_entries, s_entries + s_count,
            [](const Entry& a, const Entry& b) { return a.id < b.id; });
}

int mapNearCurrentLocation(float within_km) {
  int best = -1;
  float best_km = within_km;
  for (size_t i = 0; i < s_count; ++i) {
    const float km = distanceKm(s_entries[i].lat, s_entries[i].lon);
    if (km <= best_km) {
      best_km = km;
      best = static_cast<int>(i);
    }
  }
  return best;
}

void unload() {
  ui::map::detach();
  free(s_loaded);
  s_loaded = nullptr;
  s_active = -1;
}

bool removeFile(const Entry& e) {
  char path[48];
  pathFor(e.id, path, sizeof(path));
  return LittleFS.remove(path);
}

}  // namespace

void init() {
  unload();
  s_mounted = false;
  s_count = 0;
  if (!install::layoutSupported()) {
    Serial.println("map: storage is off (unsupported flash layout)");
    return;
  }
  // Never format: the volume holds GeekMagic's own files.
  if (!LittleFS.begin(false, kMountPoint, 4, kPartitionLabel)) {
    Serial.println("map: could not mount the LittleFS volume");
    return;
  }
  fs::File dir = LittleFS.open(kDir);
  const bool have_dir = dir && dir.isDirectory();
  dir.close();
  if (!have_dir && !LittleFS.mkdir(kDir)) {
    Serial.println("map: could not create the map folder");
    LittleFS.end();
    return;
  }
  s_mounted = true;
  scan();
  Serial.printf("map: %u stored, %u KB free of %u KB, PSRAM room %u KB\n",
                static_cast<unsigned>(s_count), static_cast<unsigned>(freeBytes() / 1024),
                static_cast<unsigned>(capacity() / 1024), static_cast<unsigned>(rawLimit() / 1024));
  selectForLocation();
}

bool ready() { return s_mounted; }

size_t capacity() { return s_mounted ? LittleFS.totalBytes() : 0; }

size_t usedBytes() { return s_mounted ? LittleFS.usedBytes() : 0; }

size_t mapBytes() {
  size_t total = 0;
  for (size_t i = 0; i < s_count; ++i) total += s_entries[i].stored;
  return total;
}

size_t freeBytes() {
  if (!s_mounted) return 0;
  const size_t total = capacity();
  const size_t used = usedBytes();
  return total > used + kReserveBytes ? total - used - kReserveBytes : 0;
}

size_t roomForCurrentLocation() {
  if (!s_mounted) return 0;
  // A full index can still take a replacement for this spot.
  if (s_count >= kMaxMaps && mapNearCurrentLocation(kSameSpotKm) < 0) return 0;
  return freeBytes();
}

size_t rawLimit() {
  // The new map is checked in PSRAM while the old one is still loaded; keep
  // half the largest block for everything else.
  const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
  return std::min(kMaxMapBytes, largest / 2);
}

size_t count() { return s_count; }

const Entry& entry(size_t index) { return s_entries[index]; }

int activeIndex() { return s_active; }

void selectForLocation() {
  if (!s_mounted) return;
  if (boot::skipMaps()) {
    // Safe mode: a stored map is the first suspect, so none is loaded.
    unload();
    return;
  }
  const int best = mapNearCurrentLocation(ui::map::kMaxCenterOffsetKm);
  if (best == s_active && best >= 0 && ui::map::info().valid) return;
  unload();
  if (best < 0) return;
  char path[48];
  pathFor(s_entries[best].id, path, sizeof(path));
  s_loaded = loadFile(path);
  if (s_loaded == nullptr || !ui::map::attach(s_loaded, s_entries[best].bytes)) {
    Serial.printf("map: could not load %s\n", path);
    unload();
    return;
  }
  s_active = best;
}

bool uploadBegin(size_t expected_bytes) {
  uploadAbort();
  if (!s_mounted || expected_bytes < ui::map::kHeaderSize ||
      expected_bytes > roomForCurrentLocation()) {
    return false;
  }
  s_upload = LittleFS.open(kUploadPath, "w");
  if (!s_upload) return false;
  s_replace_index = mapNearCurrentLocation(kSameSpotKm);
  s_expected_bytes = expected_bytes;
  s_written = 0;
  s_upload_ok = true;
  return true;
}

bool uploadWrite(const uint8_t* data, size_t len) {
  if (!s_upload_ok) return false;
  if (len > s_expected_bytes - s_written || s_upload.write(data, len) != len) {
    uploadAbort();
    return false;
  }
  s_written += len;
  return true;
}

void uploadAbort() {
  if (s_upload) s_upload.close();
  if (s_upload_ok || s_written) LittleFS.remove(kUploadPath);
  s_upload_ok = false;
  s_written = 0;
}

bool uploadEnd() {
  if (!s_upload_ok || s_written != s_expected_bytes) {
    uploadAbort();
    return false;
  }
  s_upload.close();
  s_upload_ok = false;
  Entry header{};
  uint8_t* map = loadFile(kUploadPath, &header);
  if (map == nullptr) {
    LittleFS.remove(kUploadPath);
    s_written = 0;
    return false;
  }
  free(map);  // selectForLocation() loads it again from its final file
  Serial.printf("map: stored %u KB for a %u KB map\n", unsigned(header.stored / 1024),
                unsigned(header.bytes / 1024));
  char path[48];
  pathFor(s_next_id, path, sizeof(path));
  if (!LittleFS.rename(kUploadPath, path)) {
    LittleFS.remove(kUploadPath);
    s_written = 0;
    return false;
  }
  s_written = 0;
  ++s_next_id;
  if (s_replace_index >= 0 &&
      distanceKm(header.lat, header.lon, s_entries[s_replace_index].lat,
                 s_entries[s_replace_index].lon) <= kSameSpotKm) {
    if (s_active == s_replace_index) unload();
    if (!removeFile(s_entries[s_replace_index])) {
      Serial.println("map: stored the replacement, but could not remove the old map");
    }
  }
  unload();
  scan();
  selectForLocation();
  return true;
}

bool hasMapNear(double lat, double lon) {
  for (size_t i = 0; i < s_count; ++i) {
    if (distanceKm(s_entries[i].lat, s_entries[i].lon, lat, lon) <= kSameSpotKm) {
      return true;
    }
  }
  return false;
}

bool remove(size_t index) {
  if (!s_mounted || index >= s_count) return false;
  unload();
  const bool ok = removeFile(s_entries[index]);
  scan();
  selectForLocation();
  return ok;
}

bool removeAll() {
  if (!s_mounted) return false;
  unload();
  bool ok = true;
  for (size_t i = 0; i < s_count; ++i) ok = removeFile(s_entries[i]) && ok;
  scan();
  return ok;
}

}  // namespace services::mapstore
