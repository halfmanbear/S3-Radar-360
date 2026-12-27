#include <array>
#include <cassert>
#include <cstring>

#include "Arduino.h"
#include "esp_partition.h"
#include "services/map_store.h"
#include "ui/map_layer.h"

namespace {
constexpr size_t sector = 4096;
std::array<uint8_t, 4 * sector> flash;
const esp_partition_t partition{flash.size()};
double latitude = 51;
ui::map::Info active;
bool fail_retirement = false;

auto mapBlob(uint8_t lat) {
  std::array<uint8_t, ui::map::kHeaderSize> blob{};
  std::memcpy(blob.data(), "C3MP", 4);
  blob[4] = lat;
  return blob;
}
}

HostSerial Serial;
namespace services::location {
double lat() { return latitude; }
double lon() { return 0; }
}
namespace services::boot {
bool skipMaps() { return false; }
}

const esp_partition_t* esp_partition_find_first(int, int, const char*) {
  return &partition;
}
esp_err_t esp_partition_mmap(const esp_partition_t*, size_t, size_t, int,
                             const void** mapped, spi_flash_mmap_handle_t*) {
  *mapped = flash.data();
  return ESP_OK;
}
esp_err_t esp_partition_erase_range(const esp_partition_t*, size_t offset, size_t count) {
  assert(offset % sector == 0 && count % sector == 0 && offset + count <= flash.size());
  std::memset(flash.data() + offset, 0xff, count);
  return ESP_OK;
}
esp_err_t esp_partition_write(const esp_partition_t*, size_t offset,
                              const void* data, size_t count) {
  assert(offset + count <= flash.size());
  const auto* bytes = static_cast<const uint8_t*>(data);
  if (fail_retirement && count == 4 && bytes[0] == 'B') return -1;
  for (size_t i = 0; i < count; ++i) {
    assert((flash[offset + i] & bytes[i]) == bytes[i]);
    flash[offset + i] &= bytes[i];
  }
  return ESP_OK;
}

// Model the map validator independently so these tests exercise flash
// transaction ordering without requiring the graphics stack.
namespace ui::map {
bool validate(const uint8_t* blob, size_t size, Info* out, const char* magic) {
  if (size < kHeaderSize ||
      std::memcmp(magic ? magic : reinterpret_cast<const char*>(blob), "C3MP", 4) ||
      blob[4] == 0xff) return false;
  if (out) *out = Info{true, static_cast<double>(blob[4]), 0, kHeaderSize};
  return true;
}
bool attach(const uint8_t* blob, size_t size) { return validate(blob, size, &active); }
void detach() { active = {}; }
const Info& info() { return active; }
}

int main() {
  using namespace services::mapstore;
  flash.fill(0xff);
  init();
  const auto first = mapBlob(51);
  const auto second = mapBlob(52);
  const auto upload = [](const auto& blob) {
    assert(uploadBegin(blob.size()));
    assert(uploadWrite(blob.data(), 2));
    assert(uploadWrite(blob.data() + 2, blob.size() - 2));
    assert(uploadEnd());
  };
  upload(first);
  assert(count() == 1 && active.lat == 51);

  assert(uploadBegin(first.size()));
  assert(uploadWrite(first.data(), first.size()));
  uploadAbort();
  assert(!uploadEnd());
  init();  // Rebuild the index with all staged bytes still in flash.
  assert(count() == 1 && entry(0).offset == 0);

  latitude = 52;
  upload(second);
  latitude = 51;
  fail_retirement = true;  // Simulate power loss just after committing the replacement.
  upload(first);
  init();
  assert(count() == 3 && active.lat == 51 && entry(activeIndex()).offset == 2 * sector);
  fail_retirement = false;
  assert(services::mapstore::remove(0));
  init();
  assert(count() == 2 && hasMapNear(52, 0) && hasMapNear(51, 0));
  assert(!uploadBegin(2 * sector));  // Cannot stage this beside the originals.
  assert(count() == 2);
  assert(removeAll());
  assert(count() == 0 && freeBytes() == flash.size());
}
