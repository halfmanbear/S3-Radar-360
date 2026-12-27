#include "services/map_store.h"

#include <Arduino.h>
#include <algorithm>
#include <esp_partition.h>

#include <cmath>
#include <cstring>

#include "services/boot_guard.h"
#include "services/radar_location.h"
#include "ui/map_layer.h"

namespace services::mapstore {

namespace {

constexpr size_t kSector = 4096;

const esp_partition_t* s_part = nullptr;
const uint8_t* s_mapped = nullptr;
Entry s_entries[kMaxMaps];
size_t s_count = 0;
int s_active = -1;

size_t s_write_start = 0;
/** Old map for the same spot, removed only once the new one is in place. */
int s_replace_index = -1;
size_t s_expected_bytes = 0;
size_t s_end = 0;
char s_upload_magic[4];
constexpr char kDeletedMagic[4] = {'B', '3', 'M', 'P'};
size_t s_write_pos = 0;
size_t s_erased_to = 0;
bool s_upload_ok = false;

size_t roundUp(size_t n) { return (n + kSector - 1) / kSector * kSector; }

/** First free byte (sector aligned) after the last stored map. */
size_t endOfMaps() {
  return s_end;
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

/** Rebuild the index by walking the partition from the start. */
void scan() {
  s_count = 0;
  s_end = 0;
  size_t off = 0;
  while (s_count < kMaxMaps && off + ui::map::kHeaderSize <= s_part->size) {
    ui::map::Info info;
    const bool deleted = memcmp(s_mapped + off, kDeletedMagic, 4) == 0;
    if (!ui::map::validate(s_mapped + off, s_part->size - off, &info,
                           deleted ? "C3MP" : nullptr)) {
      break;
    }
    const size_t next = roundUp(off + info.bytes);
    if (!deleted) {
      s_entries[s_count++] = Entry{static_cast<uint32_t>(off), info.bytes, info.lat, info.lon};
      s_end = next;
    }
    off = next;
  }
}

int mapNearCurrentLocation(float within_km, int skip = -1) {
  int best = -1;
  float best_km = within_km;
  for (size_t i = 0; i < s_count; ++i) {
    if (static_cast<int>(i) == skip) {
      continue;
    }
    const float km = distanceKm(s_entries[i].lat, s_entries[i].lon);
    if (km <= best_km) {
      best_km = km;
      best = static_cast<int>(i);
    }
  }
  return best;
}

// Retire the record with a single flash write. Moving later records in place
// can destroy unrelated maps if power is lost during the copy.
bool retire(size_t index) {
  return esp_partition_write(s_part, s_entries[index].offset, kDeletedMagic,
                             sizeof(kDeletedMagic)) == ESP_OK;
}

}  // namespace

void init() {
  s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                    ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  if (s_part == nullptr) {
    Serial.println("map: no storage partition");
    return;
  }
  const void* ptr = nullptr;
  spi_flash_mmap_handle_t handle = 0;
  if (esp_partition_mmap(s_part, 0, s_part->size, SPI_FLASH_MMAP_DATA, &ptr, &handle) !=
      ESP_OK) {
    Serial.println("map: mmap failed");
    s_part = nullptr;
    return;
  }
  s_mapped = static_cast<const uint8_t*>(ptr);
  scan();
  Serial.printf("map: %u stored, %u KB free\n", static_cast<unsigned>(s_count),
                static_cast<unsigned>(freeBytes() / 1024));
  selectForLocation();
}

size_t capacity() { return s_part != nullptr ? s_part->size : 0; }

size_t freeBytes() {
  if (s_part == nullptr || s_count >= kMaxMaps) {
    return 0;
  }
  return s_part->size - endOfMaps();
}

size_t roomForCurrentLocation() {
  return freeBytes();
}

size_t count() { return s_count; }

const Entry& entry(size_t index) { return s_entries[index]; }

int activeIndex() { return s_active; }

void selectForLocation() {
  if (s_mapped == nullptr) {
    return;
  }
  if (boot::skipMaps()) {
    // Safe mode: a stored map is the first suspect, so none is loaded.
    ui::map::detach();
    s_active = -1;
    return;
  }
  const int best = mapNearCurrentLocation(ui::map::kMaxCenterOffsetKm);
  if (best == s_active && best >= 0 &&
      ui::map::info().valid) {
    return;
  }
  s_active = best;
  if (best < 0) {
    ui::map::detach();
    return;
  }
  ui::map::attach(s_mapped + s_entries[best].offset, s_entries[best].bytes);
}

bool uploadBegin(size_t expected_bytes) {
  uploadAbort();
  if (s_part == nullptr || s_count >= kMaxMaps ||
      expected_bytes < ui::map::kHeaderSize || expected_bytes > freeBytes()) {
    return false;
  }
  s_replace_index = mapNearCurrentLocation(kSameSpotKm);
  s_expected_bytes = expected_bytes;
  s_write_start = endOfMaps();
  s_write_pos = s_write_start;
  s_erased_to = s_write_start;
  s_upload_ok = true;
  return true;
}

bool uploadWrite(const uint8_t* data, size_t len) {
  if (!s_upload_ok) {
    return false;
  }
  if (len > s_expected_bytes - (s_write_pos - s_write_start)) {
    s_upload_ok = false;
    return false;
  }
  // Erase just ahead of the data, one sector at a time, so a long erase never
  // stalls the connection.
  while (s_erased_to < s_write_pos + len) {
    if (esp_partition_erase_range(s_part, s_erased_to, kSector) != ESP_OK) {
      s_upload_ok = false;
      return false;
    }
    s_erased_to += kSector;
  }
  // Leave the magic erased until the complete payload has been validated.
  const size_t header_offset = s_write_pos - s_write_start;
  const size_t magic_bytes = header_offset < 4 ? std::min(len, 4 - header_offset) : 0;
  if (magic_bytes != 0) memcpy(s_upload_magic + header_offset, data, magic_bytes);
  if (len > magic_bytes &&
      esp_partition_write(s_part, s_write_pos + magic_bytes, data + magic_bytes,
                          len - magic_bytes) != ESP_OK) {
    s_upload_ok = false;
    return false;
  }
  s_write_pos += len;
  return true;
}

void uploadAbort() {
  // The staged bytes are invisible to scan() until the magic is committed.
  s_upload_ok = false;
}

bool uploadEnd() {
  ui::map::Info info;
  if (!s_upload_ok || s_write_pos - s_write_start != s_expected_bytes ||
      !ui::map::validate(s_mapped + s_write_start, s_expected_bytes, &info,
                         s_upload_magic) ||
      info.bytes != s_expected_bytes) {
    uploadAbort();
    return false;
  }
  uploadAbort();
  const size_t after = roundUp(s_write_pos);
  if (after < s_part->size &&
      esp_partition_erase_range(s_part, after, kSector) != ESP_OK) {
    return false;
  }
  if (esp_partition_write(s_part, s_write_start, s_upload_magic, 4) != ESP_OK) {
    return false;
  }
  if (s_replace_index >= 0 &&
      distanceKm(info.lat, info.lon, s_entries[s_replace_index].lat,
                 s_entries[s_replace_index].lon) <= kSameSpotKm &&
      !retire(static_cast<size_t>(s_replace_index))) {
    Serial.println("map: uploaded replacement, but could not retire old map");
  }
  s_active = -1;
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
  if (s_part == nullptr || index >= s_count) {
    return false;
  }
  ui::map::detach();
  s_active = -1;
  const bool ok = retire(index);
  scan();
  selectForLocation();
  return ok;
}

bool removeAll() {
  if (s_part == nullptr) return false;
  ui::map::detach();
  s_active = -1;
  const bool ok = esp_partition_erase_range(s_part, 0, kSector) == ESP_OK;
  scan();
  selectForLocation();
  return ok;
}

}  // namespace services::mapstore
