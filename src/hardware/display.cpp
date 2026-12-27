#include "hardware/display.h"

#include <Arduino.h>

#include "config.h"
#include "ui/radar_display.h"
#include "hardware/display_font.h"
#include "services/device_settings.h"

LGFX tft;

namespace {

#if defined(BOARD_GEEKMAGIC_RD03)
LGFX_Sprite s_mount_canvas;
bool s_mount_canvas_ready = false;
constexpr float kCenterX = (config::kDisplayWidth - 1) / 2.0f;
constexpr float kCenterY = (config::kDisplayHeight - 1) / 2.0f;
#endif

}  // namespace

lgfx::LovyanGFX& displayCanvas() {
#if defined(BOARD_GEEKMAGIC_RD03)
  if (s_mount_canvas_ready) {
    return s_mount_canvas;
  }
#endif
  return tft;
}

void displayPresent() {
#if defined(BOARD_GEEKMAGIC_RD03)
  if (s_mount_canvas_ready) {
    s_mount_canvas.pushRotateZoom(&tft, kCenterX, kCenterY, config::kDisplayMountTrimDeg,
                                  1.0f, 1.0f);
    tft.waitDMA();
  }
#endif
}

void displayInit() {
  tft.init();
#if defined(BOARD_GEEKMAGIC_RD03)
  if (config::kDisplayMountTrimDeg != 0.0f) {
    s_mount_canvas.setPsram(true);
    s_mount_canvas.setColorDepth(lgfx::color_depth_t::rgb565_2Byte);
    s_mount_canvas_ready =
        s_mount_canvas.createSprite(config::kDisplayWidth, config::kDisplayHeight) != nullptr;
    if (s_mount_canvas_ready) {
      s_mount_canvas.setPivot(kCenterX, kCenterY);
    } else {
      Serial.println("Display calibration buffer unavailable; using quarter turns only");
    }
  }
#endif
  displayCanvas().setTextWrap(false);
  displayApplySettings();
  displayFontInit();
}

void displayApplySettings() {
  ui::invalidateDisplay();
  tft.setRotation((services::device::rotation() + config::kDisplayMountQuarterTurns) & 3);
  tft.applyColorMode(services::device::invertColors(), config::kDisplayRgbOrder);
  // The radar is dimmed in software (see radar_display.cpp) so the slider
  // works without the BL wire. If BL is wired, the backlight follows too, on a
  // gentler curve so the two do not multiply into darkness.
  tft.setBrightness(static_cast<uint8_t>(96 + services::device::brightness() * 159 / 255));
}
