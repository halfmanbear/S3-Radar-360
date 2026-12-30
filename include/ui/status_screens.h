#pragma once

#include <cstdint>

/** First thing on screen at power-up: name, version and an optional notice. */
void statusScreenBoot(const char* version, const char* notice);
void statusScreenPortal(const char* active_ssid = nullptr);
void statusScreenConnectFailed();
void statusScreenWifiReset();
#include "services/update_notice.h"
void statusScreenUpdateConfirm(const services::update::Notice& notice, unsigned seconds);
void statusScreenUpdateCountdown(unsigned seconds);
/** Waits for a tap that confirms going back to GeekMagic's own firmware. */
void statusScreenStockConfirm(const char* stock_version, unsigned seconds);
/** Trial installation: the button is being held to return to the original firmware. */
void statusScreenRevertHold(unsigned seconds_left);
void statusScreenReturningToStock();

/** Saved-network connect animation (call Tick until connect finishes). */
void statusScreenConnectingBegin(const char* ssid);
void statusScreenConnectingTick();

/** Shown briefly after joining Wi-Fi: where to find the web page. */
void statusScreenConnected(const char* ip, uint16_t http_port);
