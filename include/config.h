#pragma once

#include <cstdint>

#include <driver/gpio.h>

#ifndef PLANE_RADAR_VERSION
#define PLANE_RADAR_VERSION "dev"
#endif
#ifndef PLANE_RADAR_RELEASE_REPO
#define PLANE_RADAR_RELEASE_REPO "halfmanbear/S3-Radar-360"
#endif

namespace config {

constexpr char kFirmwareVersion[] = PLANE_RADAR_VERSION;

// --- Wi-Fi portal ---
constexpr char kPortalIp[] = "192.168.4.1";
/**
 * Prefix of the default device name / mDNS host: "plane-radar-xxxx", where
 * xxxx comes from the chip's MAC so several radars can share a network. The
 * name can be changed on the web page (services::device::name()).
 */
constexpr char kPortalHostname[] = "plane-radar";

/** Per-attempt STA connect wait (ms); retried kWifiConnectAttempts times. */
constexpr unsigned long kWifiConnectAttemptMs = 15000;
constexpr uint8_t kWifiConnectAttempts = 3;
constexpr unsigned long kWifiPortalTimeoutSec = 0;  // 0 = no timeout while configuring
/** Hotspot time-out when a network is already saved; then the radar retries it. */
constexpr unsigned long kWifiSavedNetworkPortalSec = 180;
constexpr unsigned long kWifiConnectingFrameMs = 50;
/** Wait after disconnect before reconnecting (avoids portal on brief drops). */
constexpr unsigned long kWifiDownGraceMs = 4000;
/** Minimum interval between background reconnect tries. */
constexpr unsigned long kWifiReconnectIntervalMs = 15000;

// --- Board wiring (GeekMagic Radar 360 RD03) ---
// The function button is active LOW.
constexpr char kBoardName[] = "GeekMagic Radar 360 RD03";
constexpr char kWifiResetHint[] = "Hold button 20 sec";  // kBootResetHoldMs
constexpr gpio_num_t kBootPin = GPIO_NUM_38;  // Function button, independent of IO0
constexpr gpio_num_t kDisplayPinBl = GPIO_NUM_5;
constexpr gpio_num_t kDisplayPinSclk = GPIO_NUM_12;
constexpr gpio_num_t kDisplayPinMosi = GPIO_NUM_11;
constexpr int kDisplayPinCs = -1;  // Tied low on the board
constexpr gpio_num_t kDisplayPinDc = GPIO_NUM_13;
constexpr gpio_num_t kDisplayPinRst = GPIO_NUM_8;
constexpr uint8_t kDisplayMountQuarterTurns = 1;
constexpr float kDisplayMountTrimDeg = 0.0f;
constexpr bool kDisplayBacklightInvert = true;
constexpr bool kDisplaySpi3Wire = false;
constexpr bool kWebFirmwareUpdate = true;
constexpr char kUpdateTarget[] = "rd03";
/** One stock GeekMagic firmware slot (partitions/rd03.csv). */
constexpr uint32_t kUpdateSlotLength = 0x500000;
/** Hold the button this long to erase Wi-Fi and settings. */
constexpr unsigned long kBootResetHoldMs = 20000UL;
/** Holding this long steps to the next range, without waiting for release. */
constexpr unsigned long kBootRangeHoldMs = 1500UL;
/** While still held, step the range again this often. */
constexpr unsigned long kBootRangeRepeatMs = 1000UL;
/** A press shorter than this is a tap (select, double-tap, update confirm). */
constexpr unsigned long kBootTapMaxMs = 700UL;
/** Ignore BOOT taps shorter than this (debounce). */
constexpr unsigned long kBootTapMinMs = 40UL;
/** After any button use, automatic page switching waits this long. */
constexpr unsigned long kAutoSwitchPauseMs = 120000UL;

// --- Display: GC9B72 2.1" round 360x360 (SPI) ---
constexpr uint8_t kDisplayPwmChannel = 0;
constexpr uint32_t kDisplayPwmFreq = 5000;

constexpr int kDisplayWidth = 360;
constexpr int kDisplayHeight = 360;

constexpr uint32_t kDisplaySpiWriteHz = 40000000;
/** Colour inversion default; can be flipped from the web page. */
constexpr bool kDisplayInvert = false;
/** These GC9B72 modules are wired BGR: without this, reds show as blue. */
constexpr bool kDisplayRgbOrder = true;

// --- Web server ---
/** Default HTTP port for the LAN web page (changeable from the web page). */
constexpr uint16_t kDefaultHttpPort = 80;
/** How long the "Connected / address" screen stays up after joining Wi-Fi. */
constexpr unsigned long kConnectedScreenMs = 15000;

// --- Radar center defaults (overridden via WiFi setup portal) ---
// Redmond Municipal Airport (Roberts Field, KRDM), Oregon.
constexpr double kDefaultRadarLat = 44.2541;
constexpr double kDefaultRadarLon = -121.1500;

/** Poll adsb.fi (API public limit: 1 req/s). */
constexpr unsigned long kAdsbFetchIntervalMs = 5000;
/** Redraw cadence; aircraft are dead-reckoned along their track/speed so motion
 *  is smooth. ~4 Hz = 250 ms (panel scanout caps at ~24 Hz; the full-frame
 *  recompose+present is the practical limit ~10-15 Hz). */
constexpr unsigned long kRadarRedrawIntervalMs = 250;
/** Legacy scale unused — fetch uses radar::fetchRadiusKm() to screen edge. */
constexpr float kAdsbFetchRadiusScale = 1.0f;
/** Show a "NO DATA" badge when the last good ADS-B fetch is older than this. */
constexpr unsigned long kAdsbStaleMs = 30000;

// --- UI colors (RGB565) — status screens ---
constexpr uint16_t kColorBlack = 0x0000;
constexpr uint16_t kColorYellow = 0xFFE0;
constexpr uint16_t kTextOnYellow = kColorBlack;
constexpr uint16_t kTextOnBlack = 0xFFFF;

}  // namespace config
