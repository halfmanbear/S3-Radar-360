#pragma once

#include <cstdint>

#include <esp_partition.h>

/**
 * Native installation on GeekMagic's stock flash layout.
 *
 * S3-Radar-360 runs from one of the two stock firmware slots. It leaves the
 * bootloader, the partition table, GeekMagic's settings in NVS and its LittleFS
 * volume alone, so the original firmware in the other slot stays bootable.
 *
 * The first start after GeekMagic's web updater installed this firmware is a
 * trial. The firmware returns to the original if any of these happens before
 * the user keeps it:
 *  - the radar restarts for any reason;
 *  - kTrialMs passes;
 *  - the button is held for kRevertHoldMs;
 *  - the user asks for it on the web page.
 *
 * The bootloader's own rollback handles a restart while the image is pending
 * verification. For a bootloader without rollback support, which leaves the
 * image NEW, a record in NVS detects the second start of the same trial.
 */
namespace services::install {

constexpr uint32_t kTrialMs = 30UL * 60UL * 1000UL;
constexpr uint32_t kRevertHoldMs = 8000;

/**
 * Call first in setup(), before anything writes to flash. Checks the layout
 * and returns to the original firmware after an unconfirmed trial restart
 * (it then does not return).
 */
void begin();
/**
 * Call often, also while the setup portal waits: returns to the original
 * firmware when the trial runs out. (bootButtonPollLongPress() calls it.)
 */
void loop();

/** The flash matches the stock GeekMagic RD03 layout. Flash writes need this. */
bool layoutSupported();
/** Why the layout is not supported, or nullptr. */
const char* layoutProblem();

/** Running as an unconfirmed trial installation. */
bool trial();
/** Seconds left before the trial returns to the original firmware (0 outside a trial). */
uint32_t trialSecondsLeft();
/** Keep this firmware: ends the trial. */
bool keep();

/** The other slot still holds GeekMagic's original firmware. */
bool stockAvailable();
/** An update has started to overwrite the other slot. */
void forgetStock();
/** Version of the original firmware in the other slot, or "". */
const char* stockVersion();
/**
 * Start the original GeekMagic firmware. It keeps its own settings. This
 * firmware stays in its slot but is marked invalid, so the original runs from
 * then on. Returns false (and does nothing) when the original is not intact.
 * Does not return on success.
 */
bool returnToStock(const char* why);

/** Wi-Fi and location saved by the original firmware. */
struct StockSettings {
  /** Empty when the original firmware has no network saved. */
  char ssid[33];
  char password[65];
  bool has_location;
  double lat;
  double lon;
};
/**
 * Read the original firmware's saved settings, so a new installation starts
 * on the same network and location. Only for the tested GeekMagic version,
 * whose record layout is known; false otherwise.
 */
bool stockSettings(StockSettings& out);

/** The slot updates are written to, or nullptr when the layout is not supported. */
const esp_partition_t* updateSlot();

}  // namespace services::install
