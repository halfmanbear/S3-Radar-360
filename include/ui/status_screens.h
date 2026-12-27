#pragma once

#include <cstdint>

/** First thing on screen at power-up: name, version and an optional notice. */
void statusScreenBoot(const char* version, const char* notice);
void statusScreenPortal(const char* active_ssid = nullptr);
void statusScreenConnectFailed();
void statusScreenWifiReset();
void statusScreenUpdateConfirm();

/** Saved-network connect animation (call Tick until connect finishes). */
void statusScreenConnectingBegin(const char* ssid);
void statusScreenConnectingTick();

/** Shown briefly after joining Wi-Fi: where to find the web page. */
void statusScreenConnected(const char* ip, uint16_t http_port);
