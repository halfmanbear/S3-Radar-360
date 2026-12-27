#pragma once

#include <cstddef>
#include <cstdint>

#if defined(RD03_FAST_DISPLAY) && (defined(BOARD_GEEKMAGIC_RD03) || defined(PLANE_RADAR_HOST))
#define RADAR_RETAINED
#endif

namespace ui {

struct DisplayStats {
  bool retained = false;
  uint32_t actions = 0, action_us = 0;
  float fps = 0, refresh_hz = 0;
  uint32_t prepare_us = 0, render_us = 0, transfer_us = 0, pixels = 0;
};
const DisplayStats& displayStats();
void invalidateDisplay();

/** Allocate the strip buffer. Call once at boot, before Wi-Fi fragments the heap. */
bool radarDisplayInit();

/** Compose a fresh frame (grid, runways, aircraft) and send it to the panel. */
void radarDisplayDraw();
void radarDisplayAction(uint32_t recognized);
/** Open the aircraft card on the nearest aircraft, or move it to the next one out. */
void radarDisplaySelectNext();
void radarDisplayCloseCard();
bool radarDisplayCardOpen();
void radarDisplaySetWeatherPage(bool enabled);

/** Same as radarDisplayDraw(); kept for the periodic redraw call site. */
void radarDisplayRefreshAircraft();

/** A short notice shown as the badge, ahead of everything else (nullptr = none). */
void radarDisplaySetNotice(const char* text);
/** Wi-Fi state, for the OFFLINE badge. */
void radarDisplaySetOnline(bool online);

/** Tell the renderer a status screen replaced the radar (stops the web mirror). */
void radarDisplayHidden();

/** Average time to draw and send one frame, in milliseconds. */
uint32_t radarDisplayFrameMs();

/** Aircraft drawn in the last frame: inside the outer ring / as rim markers. */
size_t radarDisplayInRangeCount();
size_t radarDisplayBeyondCount();

/**
 * Stream the frame that is currently on the panel, strip by strip, as
 * little-endian RGB565 rows (top to bottom) - used for the web page mirror.
 * `sink` returns false to abort. Returns false if the radar is not on screen.
 * Pass a null sink to just ask whether a frame is available.
 */
using FrameSink = bool (*)(const uint8_t* rows, size_t bytes, void* ctx);
bool radarDisplayStreamFrame(FrameSink sink, void* ctx);

}  // namespace ui
