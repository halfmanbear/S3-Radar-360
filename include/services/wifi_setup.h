#pragma once

#include <cstdint>

/** True when the next boot should show the setup screen first (after credential reset). */
bool wifiShowsSetupScreenOnBoot();
void wifiResetCredentialsAndReboot();
/** Boot flow: connect with UI, open portal only if saved creds fail. */
bool wifiSetupConnect();
/** Reconnect using saved creds; never opens the captive portal. */
bool wifiReconnect();
/** Keeps the LAN config portal alive; call every loop() iteration. */
void wifiLoop();
bool wifiBootButtonPressed();
/**
 * Second network, tried when the saved one cannot be joined. The password is
 * write-only. An empty SSID removes it. Returns false for an over-long value.
 */
bool wifiSetBackup(const char* ssid, const char* pass);
/** SSID of the backup network ("" if none). */
const char* wifiBackupSsid();
/** GPIO + interrupt setup; call once early in setup(). */
void bootButtonInit();
/** Oldest debounced release and its duration, captured independently of rendering. */
bool bootButtonConsumeTap(uint32_t& released, uint32_t& held);
void bootButtonClearTaps();
/** Call each loop iteration; triggers WiFi reset on long hold. */
void bootButtonPollLongPress();
/** True while the button is down; `held` is how long, so far. */
bool bootButtonHeld(uint32_t& held);
