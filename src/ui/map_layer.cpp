#include "ui/map_layer.h"

#include <algorithm>
#ifndef PLANE_RADAR_HOST
#include <esp_heap_caps.h>
#endif
#include <cmath>
#include <cstdio>
#include <cstring>

#include "data/world_map.h"
#include "services/radar_location.h"
#include "ui/radar_range.h"
#include "ui/radar_theme.h"
#include "ui/strip_canvas.h"
#include "ui/theme.h"

namespace ui::map {

namespace {

constexpr int kCx = radar::kCenterX;
constexpr int kCy = radar::kCenterY;
constexpr int kClipR = radar::kGridOuterRadius - 1;
constexpr float kKmPerDeg = 111.0f;
constexpr float kDegToRad = 0.01745329252f;
constexpr size_t kLineHeader = 12;

const uint8_t* s_blob = nullptr;
uint32_t s_line_bytes = 0;
uint32_t s_total = 0;
Info s_info;
uint32_t s_generation = 0;

// Transform for the last prepare(): screen = centre + (unit + shift) * q / 65536
int32_t s_q16 = 0;
int32_t s_shift_x = 0;
int32_t s_shift_y = 0;
bool s_drawable = false;
uint8_t s_toggles = 0;
/** Zoomed out past radar::kMapMaxOuterKm on a wide map: minor features hidden. */
bool s_wide = false;

/** A line record that is on screen, with its screen-row span for strip culling. */
struct Visible {
  uint32_t offset;
  int16_t y0, y1;
};
// The wide ranges see thousands of records, so the cache lives in PSRAM.
constexpr size_t kMaxVisible = 6000;
Visible* s_visible = nullptr;
size_t s_visible_cap = 0;
size_t s_visible_count = 0;

void allocVisible() {
  if (s_visible != nullptr) return;
#ifdef PLANE_RADAR_HOST
  s_visible = static_cast<Visible*>(malloc(kMaxVisible * sizeof(Visible)));
#else
  s_visible = static_cast<Visible*>(
      heap_caps_malloc(kMaxVisible * sizeof(Visible), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#endif
  s_visible_cap = s_visible != nullptr ? kMaxVisible : 0;
}
/** More visible records than fit the cache: draw straight from the map instead. */
bool s_overflow = false;

/**
 * Wide ranges (beyond the downloaded map's reach) draw the built-in world map
 * instead; s_visible then holds indices into data::world_map::kLines.
 */
bool s_world = false;
int16_t s_world_lon = 0;  // centre, in world map units
int16_t s_world_lat = 0;
int64_t s_world_qx = 0;   // world units -> screen px, * 65536
int64_t s_world_qy = 0;

uint16_t rd16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
int16_t rdS16(const uint8_t* p) { return static_cast<int16_t>(rd16(p)); }
uint32_t rd32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline int toScreenX(int32_t ux) {
  return kCx + static_cast<int>(((ux + s_shift_x) * s_q16 + 0x8000) >> 16);
}
inline int toScreenY(int32_t uy) {
  return kCy - static_cast<int>(((uy + s_shift_y) * s_q16 + 0x8000) >> 16);
}

bool layerEnabled(uint8_t layer, uint8_t toggles) {
  switch (layer) {
    case kLayerCoast:
    case kLayerLake:
      return (toggles & kShowWater) != 0;
    case kLayerRiver:
      return (toggles & kShowRivers) != 0;
    case kLayerBorder:
      return (toggles & kShowBorders) != 0;
    case kLayerTrunk:
      return (toggles & kShowMainRoads) != 0;
    case kLayerMotorway:
      return (toggles & kShowMotorways) != 0;
    case kLayerRunway:
    case kLayerAirfield:
      return (toggles & kShowAirfields) != 0;
    case kLayerTown:
      return (toggles & kShowTowns) != 0;
    default:
      return false;
  }
}

canvas::LineStyle styleFor(uint8_t layer) {
  const theme::Palette& pal = theme::palette();
  switch (layer) {
    case kLayerCoast:
      return {pal.coast, static_cast<uint8_t>(s_world ? 32 : 26), false};
    case kLayerLake:
      return {pal.lake, static_cast<uint8_t>(s_world ? 31 : 22), false};
    case kLayerRiver:
      return {pal.river, static_cast<uint8_t>(s_world ? 26 : 22), false};
    case kLayerBorder:
      return {pal.border, static_cast<uint8_t>(s_world ? 32 : 24), !s_world};
    case kLayerTrunk:
      return {pal.trunk, 20, false};
    case kLayerMotorway:
      return {pal.motorway, 24, false};
    default:  // runways
      return {pal.runway, 32, false};
  }
}

}  // namespace

uint32_t crc32(const uint8_t* data, size_t len) {
  // Standard CRC-32 (zlib), nibble table.
  static const uint32_t kTable[16] = {
      0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4,
      0x4DB26158, 0x5005713C, 0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
      0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    crc = kTable[crc & 0x0F] ^ (crc >> 4);
    crc = kTable[crc & 0x0F] ^ (crc >> 4);
  }
  return ~crc;
}

bool validate(const uint8_t* blob, size_t max_len, Info* out, const char* magic) {
  if (blob == nullptr || max_len < kHeaderSize || memcmp(magic != nullptr ? magic : reinterpret_cast<const char*>(blob), "C3MP", 4) != 0 ||
      blob[4] < kVersionMin || blob[4] > kVersion) {
    return false;
  }
  // Version 1 leaves these 0; a version 2 map must fill them in.
  const uint8_t meters_per_unit = blob[5] != 0 ? blob[5] : 2;
  const uint32_t reach_m = rd32(blob + 28) != 0 ? rd32(blob + 28) : 40000;
  if ((blob[4] >= 2 && (blob[5] == 0 || rd32(blob + 28) == 0)) || reach_m > 32767u * meters_per_unit) {
    return false;
  }
  const uint32_t total = rd32(blob + 8);
  const uint32_t line_bytes = rd32(blob + 24);
  if (total < kHeaderSize || total > max_len || line_bytes > total - kHeaderSize) {
    return false;
  }
  if (crc32(blob + kHeaderSize, total - kHeaderSize) != rd32(blob + 12)) {
    return false;
  }
  // Walk the records once so a damaged blob can never run off the end later.
  uint32_t off = kHeaderSize;
  const uint32_t lines_end = kHeaderSize + line_bytes;
  while (off < lines_end) {
    if (lines_end - off < kLineHeader) {
      return false;
    }
    const uint32_t n = rd16(blob + off + 2);
    const uint32_t size = kLineHeader + n * 4;
    if (size > lines_end - off) {
      return false;
    }
    off += size;
  }
  while (off < total) {
    if (total - off < 7) {
      return false;
    }
    const uint32_t size = 7u + blob[off + 6];
    if (size > total - off) {
      return false;
    }
    off += size;
  }

  if (out != nullptr) {
    out->valid = true;
    out->lat = static_cast<int32_t>(rd32(blob + 16)) * 1e-7;
    out->lon = static_cast<int32_t>(rd32(blob + 20)) * 1e-7;
    out->bytes = total;
    out->meters_per_unit = meters_per_unit;
    out->reach_km = static_cast<float>(reach_m) / 1000.0f;
  }
  return true;
}

bool attach(const uint8_t* blob, size_t max_len) {
  detach();
  Info info;
  if (!validate(blob, max_len, &info)) {
    return false;
  }
  const uint32_t total = info.bytes;
  const uint32_t line_bytes = rd32(blob + 24);
  s_blob = blob;
  s_total = total;
  s_line_bytes = line_bytes;
  s_info = info;
  ++s_generation;
  return true;
}

void detach() {
  if (s_blob != nullptr) {
    ++s_generation;
  }
  s_blob = nullptr;
  s_total = 0;
  s_line_bytes = 0;
  s_info = Info{};
  s_visible_count = 0;
  s_drawable = false;
}

const Info& info() { return s_info; }

uint32_t generation() { return s_generation; }

float centerOffsetKm() {
  if (s_blob == nullptr) {
    return 0.0f;
  }
  const float lat = static_cast<float>(services::location::lat());
  const float dx = static_cast<float>(s_info.lon - services::location::lon()) *
                   kKmPerDeg * cosf(lat * kDegToRad);
  const float dy = static_cast<float>(s_info.lat - services::location::lat()) * kKmPerDeg;
  return sqrtf(dx * dx + dy * dy);
}

namespace {

inline int worldX(int16_t lon) {
  const int16_t d = static_cast<int16_t>(static_cast<uint16_t>(lon - s_world_lon));
  return kCx + static_cast<int>((d * s_world_qx + 0x8000) >> 16);
}
inline int worldY(int16_t lat) {
  return kCy - static_cast<int>(((lat - s_world_lat) * s_world_qy + 0x8000) >> 16);
}

// Vertical even-odd scan from the Arctic Ocean. Include crossings above
// the viewport so an inland view with no visible coast still fills correctly.
constexpr int side = radar::kSize;
uint8_t* land = nullptr;
void buildMask(int half_lon) {
  namespace wm = data::world_map;
  constexpr int bytes = side * side / 8;
  if (!land) {
#ifdef PLANE_RADAR_HOST
    land = static_cast<uint8_t*>(malloc(bytes));
#else
    land = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#endif
  }
  if (!land) return;
  memset(land, 0, bytes);
  for (size_t i = 0; i < wm::kLineCount; ++i) {
    const auto& l = wm::kLines[i];
    if (l.layer > kLayerLake || worldY(l.max_lat) >= side) continue;
    int16_t left = l.min_lon - s_world_lon, right = l.max_lon - s_world_lon;
    if (left <= right && (right < -half_lon || left > half_lon)) continue;
    const int8_t* step = wm::kSteps + 2*l.first;
    int16_t lon = l.lon, lat = l.lat;
    for (int j = 1; j < l.count; ++j, step += 2) {
      const int16_t lon0 = lon, lat0 = lat;
      lon = static_cast<int16_t>(lon + step[0]);
      lat = static_cast<int16_t>(lat + step[1]);
      int a = worldX(lon0), b = worldX(lon);
      if (abs(a-b) > 8*side) continue;
      int top = worldY(lat0), bottom = worldY(lat);
      for (int x = std::max(0, std::min(a,b)); x < std::min(side, std::max(a,b)); ++x) {
        int y = top + int(int64_t(bottom-top)*(x-a)/(b-a));
        if (y < side) land[std::max(0,y)*(side/8)+x/8] ^= 1 << (x%8);
      }
    }
  }
  for (int i = side/8; i < bytes; ++i) land[i] ^= land[i-side/8];
}

void prepareWorld() {
  namespace wm = data::world_map;
  const float lat = static_cast<float>(services::location::lat());
  const float lon = static_cast<float>(services::location::lon());
  const float px_per_km = static_cast<float>(radar::kGridOuterRadius) /
                          radar::rangeCurrent().outer_km;
  const float px_per_unit = wm::kDegPerUnit * kKmPerDeg * px_per_km;
  const float cos_lat = std::max(0.05f, cosf(lat * kDegToRad));
  s_world_qx = static_cast<int64_t>(llroundf(px_per_unit * cos_lat * 65536.0f));
  s_world_qy = static_cast<int64_t>(llroundf(px_per_unit * 65536.0f));
  s_world_lon = static_cast<int16_t>(lroundf(lon / wm::kDegPerUnit));
  s_world_lat = static_cast<int16_t>(lroundf(lat / wm::kDegPerUnit));
  // Half the screen, in world units, with a margin.
  const int half_lat = static_cast<int>(kCx / px_per_unit) + 8;
  const int half_lon = static_cast<int>(kCx / (px_per_unit * cos_lat)) + 8;
  if (s_toggles & kShowWater) buildMask(half_lon);
  const bool detail = radar::rangeCurrent().outer_km <= radar::kWorldDetailMaxOuterKm;
  for (size_t i = 0; i < wm::kLineCount; ++i) {
    const wm::Line& line = wm::kLines[i];
    if (!layerEnabled(line.layer, s_toggles) || (line.detail && !detail)) continue;
    if (line.max_lat < s_world_lat - half_lat || line.min_lat > s_world_lat + half_lat) continue;
    const int16_t d0 = static_cast<int16_t>(static_cast<uint16_t>(line.min_lon - s_world_lon));
    const int16_t d1 = static_cast<int16_t>(static_cast<uint16_t>(line.max_lon - s_world_lon));
    if (d0 <= d1 && (d1 < -half_lon || d0 > half_lon)) continue;
    if (s_visible_count >= s_visible_cap) break;
    Visible& v = s_visible[s_visible_count++];
    v.offset = static_cast<uint32_t>(i);
    v.y0 = static_cast<int16_t>(std::max(worldY(line.max_lat), 0));
    v.y1 = static_cast<int16_t>(std::min(worldY(line.min_lat), radar::kSize - 1));
  }
  s_drawable = true;
}

/**
 * Trim a segment to the screen square (Liang-Barsky). World runs can reach far
 * off screen, and the line drawer expects nearby coordinates.
 */
bool clipToScreen(int& x0, int& y0, int& x1, int& y1) {
  const float lo = 0.0f, hi = static_cast<float>(radar::kSize - 1);
  const float dx = static_cast<float>(x1 - x0), dy = static_cast<float>(y1 - y0);
  float t0 = 0.0f, t1 = 1.0f;
  const float p[4] = {-dx, dx, -dy, dy};
  const float q[4] = {x0 - lo, hi - x0, y0 - lo, hi - y0};
  for (int i = 0; i < 4; ++i) {
    if (p[i] == 0.0f) {
      if (q[i] < 0.0f) return false;
      continue;
    }
    const float t = q[i] / p[i];
    if (p[i] < 0.0f) t0 = std::max(t0, t);
    else t1 = std::min(t1, t);
    if (t0 > t1) return false;
  }
  const int ax = x0, ay = y0;
  x0 = ax + static_cast<int>(lroundf(t0 * dx));
  y0 = ay + static_cast<int>(lroundf(t0 * dy));
  x1 = ax + static_cast<int>(lroundf(t1 * dx));
  y1 = ay + static_cast<int>(lroundf(t1 * dy));
  return true;
}

void drawWorldRun(const data::world_map::Line& line) {
  const canvas::LineStyle style = styleFor(line.layer);
  const int8_t* step = data::world_map::kSteps + 2 * line.first;
  int16_t lon = line.lon, lat = line.lat;
  int px = worldX(lon);
  int py = worldY(lat);
  for (uint32_t k = 1; k < line.count; ++k, step += 2) {
    lon = static_cast<int16_t>(lon + step[0]);
    lat = static_cast<int16_t>(lat + step[1]);
    const int x = worldX(lon);
    const int y = worldY(lat);
    if (k + 1 < line.count && std::abs(x - px) + std::abs(y - py) < 2) continue;
    if (std::abs(x - px) > 8 * radar::kSize) {  // wrapped round the world
      px = x;
      py = y;
      continue;
    }
    int ax = px, ay = py, bx = x, by = y;
    if (clipToScreen(ax, ay, bx, by)) {
      canvas::thinLine(ax, ay, bx, by, style, kClipR);
      if (line.layer == kLayerBorder) {
        int dx = abs(by-ay) > abs(bx-ax);
        canvas::thinLine(ax+dx, ay+1-dx, bx+dx, by+1-dx, style, kClipR);
      }
    }
    px = x;
    py = y;
  }
}

}  // namespace

void drawFill() {
  if (!s_world || !land || !(s_toggles & kShowWater)) return;
  const auto& p = theme::palette();
  const uint16_t colors[] = {canvas::swap16(canvas::mix565(p.scope,p.coast,7)),
                             canvas::swap16(canvas::mix565(p.scope,p.town_major,3))};
  for (int y = canvas::s_by; y < canvas::s_by + canvas::kBandH; ++y) {
    int dy = y-kCy;
    if (abs(dy) > kClipR) continue;
    int r = canvas::isqrt32(kClipR*kClipR-dy*dy);
    auto row = canvas::s_px + (y-canvas::s_by)*side;
    for (int x = kCx-r; x <= kCx+r; ++x)
      row[x] = colors[(land[(y*side+x)/8] >> (x%8)) & 1];
  }
}

bool worldMode() { return s_world; }

void prepare(uint8_t toggles) {
  s_visible_count = 0;
  s_overflow = false;
  s_drawable = false;
  s_toggles = toggles;
  allocVisible();
  const float outer_km = radar::rangeCurrent().outer_km;
  s_wide = outer_km > radar::kMapMaxOuterKm;
  // Past the full-detail ranges a stored map is used only while it still
  // reaches the screen edge; otherwise it would be a patch in the middle.
  s_world = outer_km > radar::kMapWideMaxOuterKm ||
            (s_wide && (s_blob == nullptr || s_info.reach_km - centerOffsetKm() < outer_km));
  if (s_world) {
    if (toggles != 0) prepareWorld();
    return;
  }
  if (s_blob == nullptr || toggles == 0 || centerOffsetKm() > kMaxCenterOffsetKm) {
    return;
  }

  const float meters_per_unit = s_info.meters_per_unit;
  const float px_per_km = static_cast<float>(radar::kGridOuterRadius) / outer_km;
  const float px_per_unit = px_per_km * meters_per_unit / 1000.0f;
  s_q16 = static_cast<int32_t>(lroundf(px_per_unit * 65536.0f));
  // Map centre relative to the radar centre, in map units.
  const float lat = static_cast<float>(services::location::lat());
  const float units_per_deg = kKmPerDeg * 1000.0f / meters_per_unit;
  s_shift_x = static_cast<int32_t>(
      lroundf(static_cast<float>(s_info.lon - services::location::lon()) *
              units_per_deg * cosf(lat * kDegToRad)));
  s_shift_y = static_cast<int32_t>(lroundf(
      static_cast<float>(s_info.lat - services::location::lat()) * units_per_deg));
  s_drawable = true;

  const int lo = kCx - kClipR;
  const int hi = kCx + kClipR;
  uint32_t off = kHeaderSize;
  const uint32_t end = kHeaderSize + s_line_bytes;
  while (off < end) {
    const uint8_t* rec = s_blob + off;
    const uint32_t n = rd16(rec + 2);
    const uint32_t this_off = off;
    off += kLineHeader + n * 4;
    if (n < 2 || !layerEnabled(rec[0], toggles) || (s_wide && rec[1] != 0)) {
      continue;
    }
    const int x0 = toScreenX(rdS16(rec + 4));
    const int x1 = toScreenX(rdS16(rec + 8));
    const int y_top = toScreenY(rdS16(rec + 10));     // max north = smallest y
    const int y_bottom = toScreenY(rdS16(rec + 6));
    if (x1 < lo || x0 > hi || y_bottom < lo || y_top > hi) {
      continue;
    }
    if (s_visible_count >= s_visible_cap) {
      // Stopping here would silently drop the layers stored last in the file
      // (roads, runways), so draw from the whole map instead.
      s_overflow = true;
      s_visible_count = 0;
      break;
    }
    Visible& v = s_visible[s_visible_count++];
    v.offset = this_off;
    v.y0 = static_cast<int16_t>(std::max(y_top, 0));
    v.y1 = static_cast<int16_t>(std::min(y_bottom, radar::kSize - 1));
  }
}

void drawRecord(const uint8_t* rec) {
  const uint32_t n = rd16(rec + 2);
  const canvas::LineStyle style = styleFor(rec[0]);
  const uint8_t* pt = rec + kLineHeader;
  int px = toScreenX(rdS16(pt));
  int py = toScreenY(rdS16(pt + 2));
  for (uint32_t k = 1; k < n; ++k) {
    pt += 4;
    const int x = toScreenX(rdS16(pt));
    const int y = toScreenY(rdS16(pt + 2));
    // Zoomed out, many points land within a pixel of each other: skip them
    // (but always close the line at its last point).
    if (k + 1 < n && std::abs(x - px) + std::abs(y - py) < 2) {
      continue;
    }
    canvas::thinLine(px, py, x, y, style, kClipR);
    px = x;
    py = y;
  }
}

void drawLines() {
  if (!s_drawable) {
    return;
  }
  const int band_top = canvas::s_by - 1;
  const int band_bottom = canvas::s_by + canvas::kBandH;
  if (s_world) {
    for (size_t i = 0; i < s_visible_count; ++i) {
      const Visible& v = s_visible[i];
      if (v.y1 >= band_top && v.y0 <= band_bottom) {
        drawWorldRun(data::world_map::kLines[v.offset]);
      }
    }
    return;
  }
  if (!s_overflow) {
    for (size_t i = 0; i < s_visible_count; ++i) {
      const Visible& v = s_visible[i];
      if (v.y1 >= band_top && v.y0 <= band_bottom) {
        drawRecord(s_blob + v.offset);
      }
    }
    return;
  }
  // Very dense map at a wide range: walk every record, culling by its bounds.
  const int lo = kCx - kClipR;
  const int hi = kCx + kClipR;
  uint32_t off = kHeaderSize;
  const uint32_t end = kHeaderSize + s_line_bytes;
  while (off < end) {
    const uint8_t* rec = s_blob + off;
    const uint32_t n = rd16(rec + 2);
    off += kLineHeader + n * 4;
    if (n < 2 || !layerEnabled(rec[0], s_toggles) || (s_wide && rec[1] != 0)) {
      continue;
    }
    const int y_top = toScreenY(rdS16(rec + 10));
    const int y_bottom = toScreenY(rdS16(rec + 6));
    if (y_bottom < band_top || y_top > band_bottom) {
      continue;
    }
    const int x0 = toScreenX(rdS16(rec + 4));
    const int x1 = toScreenX(rdS16(rec + 8));
    if (x1 < lo || x0 > hi || y_bottom < lo || y_top > hi) {
      continue;
    }
    drawRecord(rec);
  }
}

size_t collectLabels(LabelCandidate* out, size_t max_out) {
  if (!s_drawable || max_out == 0) {
    return 0;
  }
  if (s_world) {
    if (!(s_toggles & kShowTowns)) return 0;
    const int limit = radar::kGridOuterRadius - 14;
    size_t count = 0;
    for (size_t i = 0; i < data::world_map::kCityCount && count < max_out; ++i) {
      const data::world_map::City& city = data::world_map::kCities[i];
      const int x = worldX(city.lon);
      const int y = worldY(city.lat);
      const int dx = x - kCx;
      const int dy = y - kCy;
      if (dx * dx + dy * dy > limit * limit) continue;
      bool near = false;
      for (size_t j = 0; j < count; ++j)
        near |= abs(out[j].x-x) < 84 && abs(out[j].y-y) < 38;
      if (near || count >= 6) continue;
      LabelCandidate& c = out[count++];
      c.x = static_cast<int16_t>(x);
      c.y = static_cast<int16_t>(y);
      c.rank = city.rank;
      c.airfield = false;
      snprintf(c.text, sizeof(c.text), "%s", city.name);
    }
    return count;
  }
  // Villages only when zoomed in enough for them to be useful.
  const float px_per_km = static_cast<float>(radar::kGridOuterRadius) /
                          radar::rangeCurrent().outer_km;
  const uint8_t min_town_rank = px_per_km >= 9.0f ? 1 : 2;
  const int limit = radar::kGridOuterRadius - 14;

  size_t count = 0;
  uint32_t off = kHeaderSize + s_line_bytes;
  while (off < s_total && count < max_out) {
    const uint8_t* rec = s_blob + off;
    const uint8_t len = rec[6];
    off += 7u + len;
    const uint8_t layer = rec[0];
    if (len == 0 || !layerEnabled(layer, s_toggles)) {
      continue;
    }
    if (layer == kLayerTown && rec[1] < min_town_rank) {
      continue;
    }
    // Zoomed out on a wide map, only airports with an IATA code are named.
    if (layer == kLayerAirfield && s_wide && rec[1] == 0) {
      continue;
    }
    const int x = toScreenX(rdS16(rec + 2));
    const int y = toScreenY(rdS16(rec + 4));
    const int dx = x - kCx;
    const int dy = y - kCy;
    if (dx * dx + dy * dy > limit * limit) {
      continue;
    }
    LabelCandidate& c = out[count++];
    c.x = static_cast<int16_t>(x);
    c.y = static_cast<int16_t>(y);
    c.rank = rec[1];
    c.airfield = layer == kLayerAirfield;
    const size_t copy = std::min<size_t>(len, sizeof(c.text) - 1);
    memcpy(c.text, rec + 7, copy);
    c.text[copy] = '\0';
  }
  return count;
}

}  // namespace ui::map
