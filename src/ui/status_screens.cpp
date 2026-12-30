#include "ui/status_screens.h"

#include <Arduino.h>
#include <lgfx/utility/lgfx_qrcode.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "config.h"
#include "hardware/display.h"
#include "hardware/display_font.h"
#include "services/device_settings.h"
#include "ui/radar_theme.h"

namespace {

constexpr int kLineGap = 7;
constexpr int kCenterX = config::kDisplayWidth / 2;
constexpr int kCenterY = config::kDisplayHeight / 2;

constexpr int kSpinnerDotCount = 12;
constexpr int kSpinnerRadius = 166;
constexpr int kSpinnerDotRadius = 4;
constexpr int kSpinnerEraseRadius = 7;
constexpr float kSpinnerStepDeg = 6.0f;

constexpr uint16_t kColorGreen = ui::radar::rgb565(95, 208, 190);
constexpr uint16_t kAmber = ui::radar::rgb565(255, 190, 95);
constexpr uint16_t kSetupBg = ui::radar::rgb565(12, 20, 27);
constexpr uint16_t kColorDim = ui::radar::rgb565(185, 198, 214);

struct SpinnerDot {
  int x = 0;
  int y = 0;
  bool drawn = false;
};

char s_connecting_ssid[33];
char s_ssid_line[40];
constexpr int kConnectingTextMaxWidthPx = 300;
float s_spinner_angle_deg = -90.0f;
SpinnerDot s_spinner_dots[kSpinnerDotCount];
bool s_connecting_text_drawn = false;

struct TextLine {
  const char* text;
  UiFont font;
  uint16_t color;
};

int lineHeight(UiFont font) {
  displayCanvas().setFont(uiFont(font));
  displayCanvas().setTextSize(1);
  return displayCanvas().fontHeight();
}

// Blend VLW glyph edges against a readable background, as the radar does.
// Reuse one line in PSRAM even when the panel itself cannot be read back.
void drawLine(const char* text, int y, UiFont font, uint16_t ink, uint16_t bg,
              int width = config::kDisplayWidth) {
  constexpr int kHeight = 32;
  static LGFX_Sprite strip;
  static const bool ready = [] {
    strip.setPsram(true);
    strip.setColorDepth(lgfx::color_depth_t::rgb565_2Byte);
    if (!strip.createSprite(config::kDisplayWidth, kHeight)) return false;
    strip.setTextWrap(false);
    strip.setTextDatum(textdatum_t::middle_center);
    return true;
  }();
  auto& canvas = displayCanvas();
  const int height = lineHeight(font) + 4;
  const int left = kCenterX - width / 2;
  const int top = y - height / 2;
  if (!ready || height > kHeight) {
    canvas.fillRect(left, top, width, height, bg);
    canvas.setTextDatum(textdatum_t::middle_center);
    canvas.setTextColor(ink, bg);
    canvas.drawString(text, kCenterX, y);
    return;
  }
  strip.fillScreen(bg);
  strip.setFont(uiFont(font));
  strip.setTextColor(ink);
  strip.drawString(text, kCenterX, kHeight / 2);
  canvas.setClipRect(left, top, width, height);
  strip.pushSprite(&canvas, 0, y - kHeight / 2);
  canvas.clearClipRect();
}

/** Largest font, starting from `wanted`, in which `text` fits the round screen. */
UiFont fitFont(const char* text, UiFont wanted) {
  constexpr int kMaxWidth = 322;
  int f = static_cast<int>(wanted);
  while (f > 0) {
    displayCanvas().setFont(uiFont(static_cast<UiFont>(f)));
    if (displayCanvas().textWidth(text) <= kMaxWidth) {
      break;
    }
    --f;
  }
  return static_cast<UiFont>(f);
}

/** Vertically centred block of centred lines on a solid background. */
void drawTextBlock(uint16_t bg, const TextLine* lines, size_t count) {
  displayCanvas().fillScreen(bg);
  displayCanvas().setTextDatum(textdatum_t::middle_center);

  int total_h = 0;
  for (size_t i = 0; i < count; ++i) {
    total_h += lineHeight(lines[i].font);
    if (i + 1 < count) {
      total_h += kLineGap;
    }
  }

  int y = (config::kDisplayHeight - total_h) / 2;
  for (size_t i = 0; i < count; ++i) {
    const int h = lineHeight(lines[i].font);
    drawLine(lines[i].text, y + h / 2, lines[i].font, lines[i].color, bg);
    y += h + kLineGap;
  }
  displayPresent();
}

/** SSID on one line; truncate with an ellipsis if wider than the text area. */
void fitSsidLine() {
  strncpy(s_ssid_line, s_connecting_ssid, sizeof(s_ssid_line) - 1);
  s_ssid_line[sizeof(s_ssid_line) - 1] = '\0';
  displayCanvas().setFont(uiFont(UiFont::kTitle26));
  if (displayCanvas().textWidth(s_ssid_line) <= kConnectingTextMaxWidthPx) {
    return;
  }
  const size_t len = strlen(s_connecting_ssid);
  for (size_t n = len; n > 0; --n) {
    snprintf(s_ssid_line, sizeof(s_ssid_line), "%.*s\xE2\x80\xA6", static_cast<int>(n),
             s_connecting_ssid);
    if (displayCanvas().textWidth(s_ssid_line) <= kConnectingTextMaxWidthPx) {
      return;
    }
  }
  strncpy(s_ssid_line, "\xE2\x80\xA6", sizeof(s_ssid_line) - 1);
  s_ssid_line[sizeof(s_ssid_line) - 1] = '\0';
}

void drawConnectingText() {
  const TextLine lines[] = {
      {"Connecting to", UiFont::kBody22, kColorDim},
      {s_ssid_line, UiFont::kTitle26, config::kTextOnBlack},
  };
  drawTextBlock(config::kColorBlack, lines, sizeof(lines) / sizeof(lines[0]));
  s_connecting_text_drawn = true;
}

void eraseSpinnerDots() {
  for (int i = 0; i < kSpinnerDotCount; ++i) {
    if (!s_spinner_dots[i].drawn) {
      continue;
    }
    displayCanvas().fillCircle(s_spinner_dots[i].x, s_spinner_dots[i].y, kSpinnerEraseRadius,
                   config::kColorBlack);
    s_spinner_dots[i].drawn = false;
  }
}

void drawSpinnerDots() {
  constexpr float kDegToRad = 0.01745329252f;
  const float head_rad = s_spinner_angle_deg * kDegToRad;

  for (int i = 0; i < kSpinnerDotCount; ++i) {
    const float a = head_rad - static_cast<float>(i) * (6.283185307f / kSpinnerDotCount);
    const int x = kCenterX + static_cast<int>(std::lround(std::cos(a) * kSpinnerRadius));
    const int y = kCenterY + static_cast<int>(std::lround(std::sin(a) * kSpinnerRadius));

    const int fade = 255 - i * 19;
    const uint16_t color = ui::radar::rgb565(static_cast<uint8_t>(fade / 4),
                                             static_cast<uint8_t>(fade),
                                             static_cast<uint8_t>(fade / 2));
    displayCanvas().fillSmoothCircle(x, y, kSpinnerDotRadius, color);

    s_spinner_dots[i].x = x;
    s_spinner_dots[i].y = y;
    s_spinner_dots[i].drawn = true;
  }
  displayPresent();
}

void drawSetupLabel(const char* text, int y, UiFont font, uint16_t color) {
  drawLine(text, y, fitFont(text, font), color, kSetupBg);
}

void drawQrScreen(const char* title, const char* payload, const char* line,
                  const char* fallback) {
  auto& canvas = displayCanvas();
  canvas.fillScreen(kSetupBg);
  canvas.setTextDatum(textdatum_t::middle_center);
  drawSetupLabel(title, 58, UiFont::kBody22, kColorGreen);

  // LovyanGFX's encoder, with exactly four white modules on each side.
  constexpr int kVersion = 4;
  constexpr int kModule = 4;
  constexpr int kQuiet = 4;
  uint8_t modules[((4 * kVersion + 17) * (4 * kVersion + 17) + 7) / 8]{};
  QRCode qr{};
  if (lgfx_qrcode_initText(&qr, modules, kVersion, ECC_LOW, payload) == 0) {
    const int side = (qr.size + 2 * kQuiet) * kModule;
    const int x0 = kCenterX - side / 2;
    const int y0 = kCenterY - side / 2;
    canvas.fillRect(x0, y0, side, side, uint16_t{0xffff});
    for (int y = 0; y < qr.size; ++y) {
      for (int x = 0; x < qr.size; ++x) {
        if (lgfx_qrcode_getModule(&qr, x, y)) {
          canvas.fillRect(x0 + (x + kQuiet) * kModule, y0 + (y + kQuiet) * kModule,
                          kModule, kModule, config::kColorBlack);
        }
      }
    }
  }
  drawSetupLabel(line, 280, UiFont::kCardinal20, config::kTextOnBlack);
  drawSetupLabel(fallback, 307, UiFont::kMedium16, kColorDim);
  displayPresent();
}

}  // namespace

void statusScreenConnectingBegin(const char* ssid) {
  const char* name = (ssid != nullptr && ssid[0] != '\0') ? ssid : "network";
  strncpy(s_connecting_ssid, name, sizeof(s_connecting_ssid) - 1);
  s_connecting_ssid[sizeof(s_connecting_ssid) - 1] = '\0';
  fitSsidLine();
  s_spinner_angle_deg = -90.0f;
  for (auto& dot : s_spinner_dots) {
    dot.drawn = false;
  }
  s_connecting_text_drawn = false;
  drawConnectingText();
  drawSpinnerDots();
}

void statusScreenConnectingTick() {
  if (!s_connecting_text_drawn) {
    drawConnectingText();
  }
  eraseSpinnerDots();
  s_spinner_angle_deg += kSpinnerStepDeg;
  if (s_spinner_angle_deg >= 270.0f) {
    s_spinner_angle_deg -= 360.0f;
  }
  drawSpinnerDots();
}

void statusScreenConnected(const char* ip, uint16_t http_port) {
  char url[40];
  if (http_port == 80) {
    snprintf(url, sizeof(url), "http://%s", ip);
  } else {
    snprintf(url, sizeof(url), "http://%s:%u", ip, static_cast<unsigned>(http_port));
  }
  drawQrScreen("Open radar settings", url, url, "Tap to return to radar");
  s_connecting_text_drawn = false;
}

void statusScreenBoot(const char* version, const char* notice) {
  char line[32];
  snprintf(line, sizeof(line), "version %s", version);
  const bool has_notice = notice != nullptr && notice[0] != '\0';
  const TextLine lines[] = {
      {"S3-Radar-360", UiFont::kTitle26, config::kTextOnBlack},
      {line, UiFont::kCardinal20, kColorDim},
      {has_notice ? notice : "starting", UiFont::kBody22,
       has_notice ? ui::radar::rgb565(255, 190, 70) : kColorGreen},
  };
  drawTextBlock(config::kColorBlack, lines, sizeof(lines) / sizeof(lines[0]));
  s_connecting_text_drawn = false;
}

void statusScreenPortal(const char* active_ssid) {
  if (!active_ssid || !*active_ssid) {
    const TextLine lines[] = {
        {"Wi-Fi setup", UiFont::kTitle26, kColorGreen},
        {"Starting hotspot...", UiFont::kBody22, kColorDim},
    };
    drawTextBlock(kSetupBg, lines, sizeof(lines) / sizeof(lines[0]));
    return;
  }
  // The generated setup SSID uses only letters, digits and a hyphen.
  char payload[64];
  snprintf(payload, sizeof(payload), "WIFI:T:nopass;S:%s;;", active_ssid);
  drawQrScreen("Join Wi-Fi", payload, active_ssid, "Then open 192.168.4.1");
}

void statusScreenConnectFailed() {
  const TextLine lines[] = {
      {"Could not connect", UiFont::kCardinal20, kAmber},
      {"Check Wi-Fi password", UiFont::kBody22, config::kTextOnBlack},
      {"and signal strength.", UiFont::kBody22, config::kTextOnBlack},
      {config::kWifiResetHint, UiFont::kBody22, kColorDim},
      {"to reset Wi-Fi", UiFont::kBody22, kColorDim},
  };
  drawTextBlock(kSetupBg, lines, sizeof(lines) / sizeof(lines[0]));
}

void statusScreenWifiReset() {
  const TextLine lines[] = {
      {"Wi-Fi reset", UiFont::kTitle26, kColorGreen},
      {"Restarting...", UiFont::kBody22, config::kTextOnBlack},
  };
  drawTextBlock(kSetupBg, lines, sizeof(lines) / sizeof(lines[0]));
}


void statusScreenUpdateConfirm(const services::update::Notice& notice, unsigned seconds) {
  auto& screen = displayCanvas();
  screen.fillScreen(config::kColorBlack);
  screen.setTextDatum(textdatum_t::middle_center);
  screen.setTextSize(1);
  auto line = [&](int y, const char* text, uint16_t ink, UiFont font) {
    for (int f = int(font); f >= 0; --f) {
      int d = abs(y - kCenterY) + lineHeight(UiFont(f)) / 2 + 3;
      int w = screen.textWidth(text) / 2 + 4;
      if (w*w + d*d <= 178*178) {
        drawLine(text, y, UiFont(f), ink, config::kColorBlack);
        return;
      }
    }
    // Even 24 very wide glyphs must stay inside the lower chord.
    char shortened[32];
    const int d = abs(y - kCenterY) + lineHeight(UiFont::kSmall14) / 2 + 3;
    for (int n = std::min<int>(24, strlen(text)); n > 0; --n) {
      snprintf(shortened, sizeof(shortened), "%.*s...", n, text);
      const int w = screen.textWidth(shortened) / 2 + 4;
      if (w*w + d*d <= 178*178) {
        drawLine(shortened, y, UiFont::kSmall14, ink, config::kColorBlack);
        break;
      }
    }
  };
  char buf[40];
  line(59, "UPDATE AVAILABLE", kAmber, UiFont::kCardinal20);
  const char* current = config::kFirmwareVersion;
#ifdef PLANE_RADAR_HOST
  if (std::getenv("C3_CURRENT")) current = std::getenv("C3_CURRENT");
#endif
  snprintf(buf, sizeof(buf), "Current  %.15s", current);
  line(91, buf, kColorDim, UiFont::kCardinal20);
  snprintf(buf, sizeof(buf), "Update  %s", notice.version);
  line(118, buf, config::kTextOnBlack, UiFont::kBody22);
  for (int i = 0; i < 4; ++i)
    line(153 + 27*i, notice.lines[i], config::kTextOnBlack, UiFont::kCardinal20);
  line(274, "TAP TO INSTALL", kAmber, UiFont::kBody22);
  statusScreenUpdateCountdown(seconds);
}

void statusScreenStockConfirm(const char* stock_version, unsigned seconds) {
  char version[40];
  snprintf(version, sizeof(version), "GeekMagic %.20s", stock_version);
  const TextLine lines[] = {
      {"RETURN TO", UiFont::kCardinal20, kAmber},
      {"ORIGINAL FIRMWARE", UiFont::kCardinal20, kAmber},
      {version, UiFont::kBody22, config::kTextOnBlack},
      {"Radar settings stay saved", UiFont::kCardinal20, kColorDim},
      {"TAP TO CONFIRM", UiFont::kBody22, kAmber},
  };
  drawTextBlock(config::kColorBlack, lines, sizeof(lines) / sizeof(lines[0]));
  statusScreenUpdateCountdown(seconds);
}

void statusScreenRevertHold(unsigned seconds_left) {
  char buf[24];
  snprintf(buf, sizeof(buf), "Keep holding %u sec", seconds_left);
  const TextLine lines[] = {
      {"TRIAL INSTALL", UiFont::kCardinal20, kAmber},
      {buf, UiFont::kBody22, config::kTextOnBlack},
      {"to return to the", UiFont::kCardinal20, kColorDim},
      {"original firmware", UiFont::kCardinal20, kColorDim},
  };
  drawTextBlock(config::kColorBlack, lines, sizeof(lines) / sizeof(lines[0]));
}

void statusScreenReturningToStock() {
  const TextLine lines[] = {
      {"Returning to", UiFont::kTitle26, kColorGreen},
      {"original firmware", UiFont::kTitle26, kColorGreen},
      {"Restarting...", UiFont::kBody22, config::kTextOnBlack},
  };
  drawTextBlock(config::kColorBlack, lines, sizeof(lines) / sizeof(lines[0]));
}

void statusScreenUpdateCountdown(unsigned seconds) {
  // Replace the entire timer in one push, including the old tens digit.
  char buf[16];
  snprintf(buf, sizeof(buf), "%u sec", seconds);
  drawLine(buf, 303, UiFont::kCardinal20, kColorDim, config::kColorBlack, 96);
  displayPresent();
}
