#pragma once

#include <cstdlib>
#include <cstring>
#include "config.h"
#include "ui/strip_canvas.h"
#ifndef PLANE_RADAR_HOST
#include <esp_heap_caps.h>
#endif

namespace ui {

// Panel-order pixels throughout. DMA owns one packed rectangle while the
// renderer draws the next strip and packs into the other buffer.
class RetainedDisplay {
  static constexpr int width = canvas::kW, height = canvas::kBandH;
  static constexpr int strip = width * height;
  static constexpr int frame = strip * radar::kBandCount;
  uint16_t *previous = nullptr, *dma[2]{};
  unsigned next = 0;
  uint32_t level = 0;
  canvas::MapRecorder map{};
  size_t starts[radar::kBandCount + 1]{};
  uint16_t red[32], green[64], blue[32];

  static uint16_t* allocate(int count, bool external) {
#ifdef PLANE_RADAR_HOST
    if (!external && std::getenv("C3_FAIL_DMA")) return nullptr;
    return static_cast<uint16_t*>(malloc(count * 2));
#else
    return static_cast<uint16_t*>(heap_caps_malloc(count * 2, MALLOC_CAP_8BIT |
        (external ? MALLOC_CAP_SPIRAM : MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)));
#endif
  }

  void send(int left, int right, int top, int bottom) {
    auto* out = dma[next];
    const int w = right - left;
    for (int y = top; y < bottom; ++y) {
      const auto* src = canvas::s_px + y * width + left;
      memcpy(previous + (canvas::s_by + y) * width + left, src, w * 2);
      if (level == 32) {
        memcpy(out, src, w * 2);
        out += w;
      } else {
        for (int x = 0; x < w; ++x) {
          const auto v = canvas::swap16(src[x]);
          *out++ = red[v >> 11] | green[(v >> 5) & 63] | blue[v & 31];
        }
      }
    }
    auto& panel = displayCanvas();
    const uint32_t start = micros();
    panel.waitDMA();
    panel.pushImageDMA(left, canvas::s_by + top, w, bottom - top,
                       reinterpret_cast<const lgfx::swap565_t*>(dma[next]));
    transferUs += uint32_t(micros() - start);
    next ^= 1;
    pixels += w * (bottom - top);
  }

 public:
  uint16_t* background = nullptr;
  bool dirty = true, rebuild = true;
  uint32_t pixels = 0, transferUs = 0;

  bool active() const { return previous != nullptr; }
  const uint16_t* band(int i) const { return previous + i * strip; }

  void init() {
    if (config::kDisplayMountTrimDeg != 0) return;
    previous = allocate(frame, true);
    dma[0] = allocate(strip, false);
    dma[1] = allocate(strip, false);
    background = allocate(frame, true);
    if (!previous || !dma[0] || !dma[1] || !background) {
      free(previous);
      free(background);
      free(dma[0]);
      free(dma[1]);
      previous = background = dma[0] = dma[1] = nullptr;
      return;
    }
    map.capacity = 196608;
    const size_t bytes = map.capacity * sizeof(canvas::MapSample);
#ifdef PLANE_RADAR_HOST
    map.samples = static_cast<canvas::MapSample*>(malloc(bytes));
#else
    map.samples = static_cast<canvas::MapSample*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#endif
    if (!map.samples) {
      map.capacity = 0;
    }
  }

  // Recording is optional. If a dense map exhausts the budget, draw it
  // normally until the next change of map, range or palette.
  bool replayMap(int band) {
    if (!map.samples || map.overflow) return false;
    if (rebuild) {
      canvas::recorder = &map;
      return false;
    }
    for (size_t i = starts[band]; i < starts[band + 1]; ++i) {
      const auto& op = map.samples[i];
      auto& p = canvas::s_px[op.offset];
      p = canvas::swap16(canvas::mix565(canvas::swap16(p), op.color, op.alpha));
    }
    return true;
  }

  void finishMap(int band) {
    canvas::recorder = nullptr;
    starts[band + 1] = map.used;
  }

  void begin(uint32_t brightness) {
    if (rebuild) {
      map.used = 0;
      map.overflow = false;
    }
    pixels = transferUs = 0;
    if (level == brightness) return;
    dirty = true;
    level = brightness;
    for (unsigned i = 0; i < 64; ++i) {
      const auto v = i * level / 32;
      green[i] = canvas::swap16(v << 5);
      if (i < 32) {
        red[i] = canvas::swap16(v << 11);
        blue[i] = canvas::swap16(v);
      }
    }
  }

  void submit() {
    if (dirty) return send(0, width, 0, height);
    // Merge adjacent changed tiles, trimming empty rows above and below.
    constexpr int tile = 24;
    static_assert(width % tile == 0);
    const auto* old = previous + canvas::s_by * width;
    int left = -1, top = height, bottom = 0;
    for (int x = 0; x < width; x += tile) {
      bool changed = false;
      for (int y = 0; y < height; ++y) {
        int i = y * width + x;
        if (memcmp(old + i, canvas::s_px + i, tile * 2) == 0) continue;
        changed = true;
        if (left < 0) left = x;
        if (y < top) top = y;
        if (y >= bottom) bottom = y + 1;
      }
      if (!changed && left >= 0) {
        send(left, x, top, bottom);
        left = -1;
        top = height;
        bottom = 0;
      }
    }
    if (left >= 0) send(left, width, top, bottom);
  }
};
}  // namespace ui
