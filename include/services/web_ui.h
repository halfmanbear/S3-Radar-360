#pragma once

#include <WebServer.h>
#include "services/update_notice.h"

/** Device web page: live copy of the round display plus all settings. */
namespace services::web {

/**
 * Add the page and its API to the Wi-Fi manager's web server. Must run before
 * the manager registers its own handlers so "/" resolves to the radar page.
 */
void registerRoutes(WebServer& server);

/** True once after the port or device name changed: the server must be restarted. */
bool consumeRestartRequest();

/** Pause other network work only during firmware transfer. */
bool updateInProgress();
void pollUpdateTimeout();
bool updateAwaitingTap();
const update::Notice& selection();
uint32_t updateArmedAt();
unsigned secondsLeft();
bool consumeUpdateTap(uint32_t pressed, uint32_t held);
/** True after a successful firmware upload: restart the device. */
bool rebootPending();
/** True once after the user asked for the original GeekMagic firmware. */
bool consumeStockReturnRequest();
/** The tap being waited for confirms a return to the original firmware, not an update. */
bool awaitingStockTap();

}  // namespace services::web
