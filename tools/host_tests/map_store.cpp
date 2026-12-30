// Map storage on GeekMagic's LittleFS volume: only our folder is touched,
// replacements are atomic, compressed maps inflate, bad uploads leave nothing.
#include <cassert>
#include <cstring>
#include <string>
#include <vector>

#include <zlib.h>

#include "Arduino.h"
#include "LittleFS.h"
#include "esp_heap_caps.h"
#include "services/map_store.h"
#include "ui/map_layer.h"

HostSerial Serial;
HostLittleFS LittleFS;
size_t host_psram_largest = 8u << 20;

namespace {
double latitude = 51;
bool layout_ok = true;
ui::map::Info active;

void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i));
}
uint32_t get32(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

/** A map blob: real header layout, a body that compresses, a simple checksum. */
std::vector<uint8_t> mapBlob(double lat, size_t body = 3000) {
  std::vector<uint8_t> b(ui::map::kHeaderSize + body);
  std::memcpy(b.data(), "C3MP", 4);
  b[4] = 2;
  put32(b, 8, b.size());
  put32(b, 16, uint32_t(int32_t(lat * 1e7)));
  uint32_t sum = 0;
  for (size_t i = 0; i < body; ++i) sum += b[32 + i] = uint8_t(i % 7);
  put32(b, 12, sum);
  return b;
}

std::vector<uint8_t> packed(const std::vector<uint8_t>& plain) {
  z_stream z{};
  assert(deflateInit2(&z, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK);
  std::vector<uint8_t> out(40 + compressBound(plain.size()));
  z.next_in = const_cast<uint8_t*>(plain.data() + 32);
  z.avail_in = plain.size() - 32;
  z.next_out = out.data() + 40;
  z.avail_out = out.size() - 40;
  assert(deflate(&z, Z_FINISH) == Z_STREAM_END);
  out.resize(40 + z.total_out);
  deflateEnd(&z);
  std::memcpy(out.data(), "C3MZ", 4);
  put32(out, 4, out.size() - 40);
  std::memcpy(out.data() + 8, plain.data(), 32);
  return out;
}

bool upload(const std::vector<uint8_t>& file) {
  using namespace services::mapstore;
  if (!uploadBegin(file.size())) return false;
  const size_t half = file.size() / 2;
  if (!uploadWrite(file.data(), half) || !uploadWrite(file.data() + half, file.size() - half)) {
    return false;
  }
  return uploadEnd();
}

size_t ourFiles() {
  size_t n = 0;
  for (const auto& [path, node] : LittleFS.nodes) {
    n += path.rfind(std::string(services::mapstore::kDir) + "/", 0) == 0;
  }
  return n;
}
}  // namespace

namespace services::location {
double lat() { return latitude; }
double lon() { return 0; }
}
namespace services::boot {
bool skipMaps() { return false; }
}
namespace services::install {
bool layoutSupported() { return layout_ok; }
}
namespace services::mapstore {
bool inflateRaw(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len) {
  uLongf n = out_len;
  z_stream z{};
  if (inflateInit2(&z, -15) != Z_OK) return false;
  z.next_in = const_cast<uint8_t*>(in);
  z.avail_in = in_len;
  z.next_out = out;
  z.avail_out = n;
  const int r = inflate(&z, Z_FINISH);
  const bool ok = r == Z_STREAM_END && z.total_out == out_len;
  inflateEnd(&z);
  return ok;
}
}

// Model the map validator: these tests cover storage, not drawing.
namespace ui::map {
bool validate(const uint8_t* blob, size_t size, Info* out, const char*) {
  if (size < kHeaderSize || std::memcmp(blob, "C3MP", 4) || get32(blob + 8) != size) return false;
  uint32_t sum = 0;
  for (size_t i = kHeaderSize; i < size; ++i) sum += blob[i];
  if (sum != get32(blob + 12)) return false;
  if (out) *out = Info{true, int32_t(get32(blob + 16)) * 1e-7, 0, uint32_t(size)};
  return true;
}
bool attach(const uint8_t* blob, size_t size) { return validate(blob, size, &active, nullptr); }
void detach() { active = {}; }
const Info& info() { return active; }
}

int main() {
  using namespace services::mapstore;
  // GeekMagic's own files at the root of the volume must survive everything.
  LittleFS.open("/map_0.bin", "w").write(reinterpret_cast<const uint8_t*>("stock"), 5);

  layout_ok = false;
  init();
  assert(!ready() && !uploadBegin(100) && !LittleFS.mounted);
  layout_ok = true;
  init();
  assert(ready() && !LittleFS.formatted_on_fail && LittleFS.exists(kDir) && count() == 0);

  assert(upload(mapBlob(51)));
  assert(count() == 1 && active.lat > 50.9 && activeIndex() == 0);

  // An interrupted upload leaves no file behind.
  const auto other = mapBlob(51.01);
  assert(uploadBegin(other.size()) && uploadWrite(other.data(), 10));
  uploadAbort();
  assert(!uploadEnd() && ourFiles() == 1);

  // A corrupt map is rejected and nothing changes.
  auto bad = mapBlob(51);
  bad[100] ^= 1;
  assert(!upload(bad) && count() == 1 && ourFiles() == 1);

  // A new map for the same spot replaces the old one.
  assert(upload(mapBlob(51.001)) && count() == 1 && ourFiles() == 1 && entry(0).id == 2);

  // Compressed maps inflate into PSRAM and take less space.
  latitude = 52;
  const auto plain = mapBlob(52, 20000);
  const auto small = packed(plain);
  assert(small.size() < plain.size() / 4);
  assert(upload(small) && count() == 2 && active.lat > 51.9);
  assert(entry(activeIndex()).stored == small.size() && entry(activeIndex()).bytes == plain.size());
  assert(mapBytes() == small.size() + mapBlob(51).size());

  // A bad deflate stream is rejected.
  auto broken = small;
  broken[50] ^= 0xff;
  latitude = 53;
  assert(!upload(broken) && count() == 2);

  // Not enough PSRAM: the map cannot be loaded, so it is not stored.
  host_psram_largest = 1000;
  assert(rawLimit() == 500 && !upload(mapBlob(53)) && count() == 2);
  host_psram_largest = 8u << 20;

  // A restart rebuilds the index; files that are not ours are ignored.
  LittleFS.open("/s3-radar-360/map-9.tmp", "w");
  LittleFS.open("/s3-radar-360/upload.tmp", "w");  // interrupted by a restart
  latitude = 51;
  init();
  assert(count() == 2 && active.lat > 50.9 && !LittleFS.exists("/s3-radar-360/upload.tmp"));
  assert(hasMapNear(52, 0) && hasMapNear(51, 0) && !hasMapNear(55, 0));

  // Space: a file larger than the free space is refused before it is written.
  assert(!uploadBegin(LittleFS.total));
  assert(roomForCurrentLocation() == freeBytes() && freeBytes() + kReserveBytes <= capacity());

  assert(services::mapstore::remove(0) && count() == 1);
  assert(removeAll() && count() == 0);
  assert(LittleFS.exists("/map_0.bin") && LittleFS.exists("/s3-radar-360/map-9.tmp"));
  std::printf("map_store: ok\n");
}
