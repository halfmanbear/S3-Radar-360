#include "services/wifi_setup.h"

#include <WiFi.h>
#include <WiFiManager.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <Preferences.h>
#include <esp_system.h>
#include <esp_wifi.h>

#ifdef WM_MDNS
#include <ESPmDNS.h>
#endif

#include "config.h"
#include "services/adsb_client.h"
#include "services/device_settings.h"
#include "services/radar_location.h"
#include "services/radar_extras.h"
#include "services/web_ui.h"
#include "services/firmware_update.h"
#include "services/install.h"
#include "ui/radar_display.h"
#include "ui/radar_range.h"
#include "ui/status_screens.h"
#include "ui/theme.h"

portMUX_TYPE s_boot_mux = portMUX_INITIALIZER_UNLOCKED;
constexpr unsigned kTapQueueSize = 16;
volatile uint32_t s_tap_times[kTapQueueSize];
volatile uint32_t s_tap_holds[kTapQueueSize];
volatile unsigned s_tap_read = 0;
volatile unsigned s_tap_write = 0;
volatile bool s_boot_is_down = false;
volatile bool s_reset_pending = false;
volatile uint32_t s_boot_down_ms = 0;
bool s_boot_interrupt_attached = false;

void IRAM_ATTR onBootButtonIsr() {
  const bool down = digitalRead(config::kBootPin) == LOW;
  const uint32_t now = millis();
  portENTER_CRITICAL_ISR(&s_boot_mux);
  if (down && !s_boot_is_down) {
    s_boot_is_down = true;
    s_boot_down_ms = now;
  } else if (!down && s_boot_is_down) {
    const uint32_t held = now - s_boot_down_ms;
    if (held >= config::kBootResetHoldMs) {
      s_reset_pending = true;
    } else if (services::extras::shortPress(held, config::kBootTapMinMs,
                                            config::kBootResetHoldMs)) {
      const unsigned next = (s_tap_write + 1) % kTapQueueSize;
      if (next != s_tap_read) {
        s_tap_times[s_tap_write] = now;
        s_tap_holds[s_tap_write] = held;
        s_tap_write = next;
      }
    }
    s_boot_is_down = false;
  }
  portEXIT_CRITICAL_ISR(&s_boot_mux);
}

void initBootButton() {
  pinMode(config::kBootPin, INPUT_PULLUP);
  if (s_boot_interrupt_attached) {
    return;
  }
  s_boot_is_down = digitalRead(config::kBootPin) == LOW;
  s_boot_down_ms = millis();
  attachInterrupt(digitalPinToInterrupt(static_cast<uint8_t>(config::kBootPin)),
                  onBootButtonIsr, CHANGE);
  s_boot_interrupt_attached = true;
}

namespace {

/** Separate from planeradar prefs (rangeInit) to avoid NVS handle conflicts. */
constexpr char kWifiPrefsNamespace[] = "wifi";
constexpr char kPrefsForcePortalKey[] = "portal";
constexpr char kPrefsBackupSsidKey[] = "b_ssid";
constexpr char kPrefsBackupPassKey[] = "b_pass";
constexpr size_t kSsidMax = 32;
constexpr size_t kPassMax = 64;
char s_backup_ssid[kSsidMax + 1] = {};
bool s_backup_loaded = false;
// The saved network, captured before the backup is tried: joining the backup
// is not persisted, so the radio's own config then names the backup instead.
char s_primary_ssid[kSsidMax + 1] = {};
char s_primary_pass[kPassMax + 1] = {};
bool s_primary_cached = false;

bool s_force_config_portal = false;
WiFiManager s_wm;
bool s_wm_configured = false;
/** true while (re)starting the LAN web server, false for the setup hotspot. */
bool s_lan_routes = false;

void ensureWifiManager();
void startLanWebPortal();
void stopLanWebPortal();
bool wifiLinkUp();

constexpr int kCoordParamLen = 20;
// Plain text, not type="number": number boxes report an empty value (or block
// the form) for input the browser dislikes, such as extra decimals or a
// decimal comma. The radar parses and checks the text itself.
constexpr char kCoordInputAttrs[] =
    " type=\"text\" inputmode=\"decimal\" autocomplete=\"off\"";

WiFiManagerParameter s_param_lat("radar_lat", "Latitude (deg)", "0",
                                kCoordParamLen, kCoordInputAttrs);
WiFiManagerParameter s_param_lon("radar_lon", "Longitude (deg)", "0",
                                kCoordParamLen, kCoordInputAttrs);

char s_miles_checkbox_attrs[32] = "type=\"checkbox\"";
WiFiManagerParameter s_param_miles("use_miles", "Display distances in miles", "T", 2,
                                   s_miles_checkbox_attrs, WFM_LABEL_AFTER);

char s_runways_checkbox_attrs[32] = "type=\"checkbox\"";
WiFiManagerParameter s_param_runways("show_runways", "Show airport runways", "T", 2,
                                     s_runways_checkbox_attrs, WFM_LABEL_AFTER);

char s_military_checkbox_attrs[32] = "type=\"checkbox\"";
WiFiManagerParameter s_param_military("mil_only", "Show military aircraft only", "T", 2,
                                      s_military_checkbox_attrs, WFM_LABEL_AFTER);

WiFiManagerParameter s_param_name("dev_name", "Device name", "",
                                  services::device::kMaxNameLen);

constexpr int kPortParamLen = 6;
WiFiManagerParameter s_param_port("http_port", "Web server port (after setup)", "80",
                                  kPortParamLen,
                                  " type=\"number\" min=\"1\" max=\"65535\"");

/** Port the LAN web server is currently listening on (0 = not running). */
uint16_t s_lan_port = 0;
/** mDNS name it is announced under. */
char s_lan_host[40] = "";

void refreshPortalParamValues() {
  char lat_buf[kCoordParamLen + 1];
  char lon_buf[kCoordParamLen + 1];
  snprintf(lat_buf, sizeof(lat_buf), "%.6f", services::location::lat());
  snprintf(lon_buf, sizeof(lon_buf), "%.6f", services::location::lon());
  s_param_lat.setValue(lat_buf, kCoordParamLen);
  s_param_lon.setValue(lon_buf, kCoordParamLen);
  snprintf(s_miles_checkbox_attrs, sizeof(s_miles_checkbox_attrs), "type=\"checkbox\"%s",
           ui::radar::useMiles() ? " checked" : "");
  s_param_miles.setValue("T", 2);
  snprintf(s_runways_checkbox_attrs, sizeof(s_runways_checkbox_attrs),
           "type=\"checkbox\"%s", ui::radar::showRunways() ? " checked" : "");
  s_param_runways.setValue("T", 2);
  snprintf(s_military_checkbox_attrs, sizeof(s_military_checkbox_attrs),
           "type=\"checkbox\"%s", ui::radar::militaryOnly() ? " checked" : "");
  s_param_military.setValue("T", 2);
  char port_buf[kPortParamLen + 1];
  snprintf(port_buf, sizeof(port_buf), "%u",
           static_cast<unsigned>(services::device::httpPort()));
  s_param_port.setValue(port_buf, kPortParamLen);
  s_param_name.setValue(services::device::name(), services::device::kMaxNameLen);
}

void onPortalParamsSaved() {
  if (!services::location::saveFromStrings(s_param_lat.getValue(),
                                           s_param_lon.getValue())) {
    Serial.println("Invalid lat/lon in portal — keeping previous location");
  }
  ui::radar::saveMilesFromPortal(s_param_miles.getValue());
  ui::radar::saveRunwaysFromPortal(s_param_runways.getValue());
  ui::radar::saveMilitaryFromPortal(s_param_military.getValue());
  if (!services::device::setHttpPort(atol(s_param_port.getValue()))) {
    Serial.println("Invalid web server port in portal - keeping previous port");
  }
  services::device::setName(s_param_name.getValue());
  services::adsb::syncFetchSettings();

  refreshPortalParamValues();
}

void attachPortalParams(WiFiManager& wm) {
  refreshPortalParamValues();
  wm.addParameter(&s_param_lat);
  wm.addParameter(&s_param_lon);
  wm.addParameter(&s_param_miles);
  wm.addParameter(&s_param_runways);
  wm.addParameter(&s_param_military);
  wm.addParameter(&s_param_port);
  wm.addParameter(&s_param_name);
  wm.setSaveParamsCallback(onPortalParamsSaved);
}

void markForceConfigPortal() {
  s_force_config_portal = true;
  Preferences prefs;
  if (!prefs.begin(kWifiPrefsNamespace, false)) {
    return;
  }
  prefs.putBool(kPrefsForcePortalKey, true);
  prefs.end();
}

bool consumeForceConfigPortal() {
  if (s_force_config_portal) {
    s_force_config_portal = false;
    Preferences prefs;
    if (prefs.begin(kWifiPrefsNamespace, false)) {
      prefs.remove(kPrefsForcePortalKey);
      prefs.end();
    }
    return true;
  }

  Preferences prefs;
  if (!prefs.begin(kWifiPrefsNamespace, false)) {
    return false;
  }
  const bool pending = prefs.getBool(kPrefsForcePortalKey, false);
  prefs.end();
  if (!pending) {
    return false;
  }

  if (prefs.begin(kWifiPrefsNamespace, false)) {
    prefs.remove(kPrefsForcePortalKey);
    prefs.end();
  }
  return true;
}

bool storedWifiCredentials() {
  wifi_mode_t mode = WIFI_MODE_NULL;
  if (esp_wifi_get_mode(&mode) != ESP_OK || mode == WIFI_MODE_NULL) {
    WiFi.mode(WIFI_STA);
    delay(50);
  }

  wifi_config_t conf = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) {
    return false;
  }
  return conf.sta.ssid[0] != '\0';
}

void eraseWifiCredentials() {
  stopLanWebPortal();
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_OFF);
  delay(100);

  ensureWifiManager();
  WiFi.persistent(true);
  s_wm.resetSettings();
  s_wm.erase();
  WiFi.disconnect(true, true);
  WiFi.persistent(false);

  WiFi.mode(WIFI_OFF);
  delay(100);
}

void clearBackupNetwork() {
  Preferences prefs;
  if (prefs.begin(kWifiPrefsNamespace, false)) {
    prefs.remove(kPrefsBackupSsidKey);
    prefs.remove(kPrefsBackupPassKey);
    prefs.end();
  }
  s_backup_ssid[0] = '\0';
  s_backup_loaded = true;
}

void loadBackupSsid() {
  if (s_backup_loaded) return;
  s_backup_loaded = true;
  Preferences prefs;
  if (prefs.begin(kWifiPrefsNamespace, true)) {
    if (prefs.isKey(kPrefsBackupSsidKey)) {
      prefs.getString(kPrefsBackupSsidKey, s_backup_ssid, sizeof(s_backup_ssid));
    }
    prefs.end();
  }
}

void resetWifiCredentials() {
  markForceConfigPortal();
  eraseWifiCredentials();
  clearBackupNetwork();
  services::location::clear();
  ui::radar::unitsReset();
  services::device::reset();
  ui::theme::reset();
  Serial.println("WiFi credentials, location and all settings cleared");
}

void onConfigPortalApStarted(WiFiManager* manager) {
  ui::radarDisplayHidden();
  statusScreenPortal(manager->getConfigPortalSSID().c_str());
#ifdef WM_MDNS
  if (MDNS.begin(services::device::hostname())) {
    MDNS.addService("http", "tcp", 80);
    Serial.printf("Setup portal: http://%s.local (or http://%s)\n",
                  services::device::hostname(), config::kPortalIp);
  } else {
    Serial.printf("Setup portal: http://%s (mDNS unavailable)\n", config::kPortalIp);
  }
#else
  Serial.printf("Setup portal: http://%s\n", config::kPortalIp);
#endif
}

bool wifiLinkUp() {
  return WiFi.status() == WL_CONNECTED &&
         WiFi.localIP() != IPAddress(0, 0, 0, 0);
}

void ensureWifiManager() {
  if (s_wm_configured) {
    return;
  }
  s_wm.setConfigPortalTimeout(config::kWifiPortalTimeoutSec);
  s_wm.setAPStaticIPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1),
                           IPAddress(255, 255, 255, 0));
  s_wm.setHostname(services::device::hostname());
  s_wm.setAPCallback(onConfigPortalApStarted);
  s_wm.setTitle("Plane Radar");
  // Runs each time the manager (re)creates its web server, before it adds its
  // own handlers - so on the LAN our page wins "/". The setup hotspot keeps
  // the manager's own captive-portal pages.
  s_wm.setWebServerCallback([]() {
    if (s_lan_routes && s_wm.server) {
      services::web::registerRoutes(*s_wm.server);
    }
  });
  attachPortalParams(s_wm);
  s_wm_configured = true;
}

void startLanWebPortal() {
  if (!wifiLinkUp() || s_wm.getWebPortalActive() ||
      s_wm.getConfigPortalActive()) {
    return;
  }
  refreshPortalParamValues();
  WiFi.mode(WIFI_STA);
  s_wm.setConfigPortalBlocking(false);
  const uint16_t port = services::device::httpPort();
  s_wm.setHttpPort(port);
#ifdef WM_MDNS
  MDNS.end();
  if (MDNS.begin(services::device::hostname())) {
    MDNS.addService("http", "tcp", port);
  }
#endif
  s_lan_routes = true;
  s_wm.startWebPortal();
  if (s_wm.getWebPortalActive() && s_wm.server) services::update::confirmBoot();
  s_lan_routes = false;
  s_lan_port = port;
  strncpy(s_lan_host, services::device::hostname(), sizeof(s_lan_host) - 1);
  if (port == 80) {
    Serial.printf("Web page: http://%s.local or http://%s\n", services::device::hostname(),
                  WiFi.localIP().toString().c_str());
  } else {
    Serial.printf("Web page: http://%s.local:%u or http://%s:%u\n",
                  services::device::hostname(), static_cast<unsigned>(port),
                  WiFi.localIP().toString().c_str(), static_cast<unsigned>(port));
  }
}

void stopLanWebPortal() {
  s_lan_port = 0;
  if (!s_wm.getWebPortalActive()) {
    return;
  }
  s_wm.stopWebPortal();
#ifdef WM_MDNS
  MDNS.end();
#endif
}

void prepareSta() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(WIFI_PS_NONE);
  WiFi.setAutoReconnect(true);
}

void startStaConnect(const String& ssid, const String& pass) {
  prepareSta();
  if (ssid.length() > 0) {
    WiFi.begin(ssid.c_str(), pass.c_str());
  } else {
    WiFi.begin();
  }
}

bool waitForLinkWithUi(const char* ssid_for_ui, unsigned long attempt_ms) {
  const unsigned long deadline = millis() + attempt_ms;
  while (millis() < deadline) {
    if (wifiLinkUp()) {
      return true;
    }
    bootButtonPollLongPress();
    statusScreenConnectingTick();
    delay(config::kWifiConnectingFrameMs);
  }
  return wifiLinkUp();
}

bool tryConnectWithUi(const String& ssid, const String& pass, bool show_ui) {
  if (wifiLinkUp()) {
    return true;
  }

  const char* ui_ssid = ssid.length() > 0 ? ssid.c_str() : "network";
  if (show_ui) {
    ui::radarDisplayHidden();
    statusScreenConnectingBegin(ui_ssid);
  }

  for (uint8_t attempt = 1; attempt <= config::kWifiConnectAttempts; ++attempt) {
    if (attempt > 1) {
      Serial.printf("WiFi connect retry %u/%u\n", attempt,
                    config::kWifiConnectAttempts);
      WiFi.disconnect(true);
      WiFi.mode(WIFI_OFF);
      delay(400);
    }

    startStaConnect(ssid, pass);

    if (waitForLinkWithUi(ui_ssid, config::kWifiConnectAttemptMs)) {
      return true;
    }
  }

  return false;
}

bool connectSavedNetwork(bool show_ui) {
  wifi_mode_t mode = WIFI_MODE_NULL;
  if (esp_wifi_get_mode(&mode) != ESP_OK || mode == WIFI_MODE_NULL) {
    WiFi.mode(WIFI_STA);
    delay(50);
  }

  wifi_config_t conf = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) {
    return false;
  }

  if (conf.sta.ssid[0] == '\0') {
    return false;
  }

  // ESP-IDF stores the SSID in a fixed 32-byte field. A maximum-length
  // SSID has no room for a trailing NUL, so copy it to a larger buffer
  // and explicitly terminate it before constructing an Arduino String.
  if (!s_primary_cached) {
    static_assert(sizeof(conf.sta.ssid) == kSsidMax && sizeof(conf.sta.password) == kPassMax,
                  "wifi_config_t field sizes");
    memcpy(s_primary_ssid, conf.sta.ssid, kSsidMax);
    s_primary_ssid[kSsidMax] = '\0';
    memcpy(s_primary_pass, conf.sta.password, kPassMax);
    s_primary_pass[kPassMax] = '\0';
    s_primary_cached = true;
  }

  if (tryConnectWithUi(String(s_primary_ssid), String(s_primary_pass), show_ui)) {
    return true;
  }

  loadBackupSsid();
  if (s_backup_ssid[0] == '\0' || strcmp(s_backup_ssid, s_primary_ssid) == 0) {
    return false;
  }
  char backup_pass[kPassMax + 1] = {};
  Preferences prefs;
  if (prefs.begin(kWifiPrefsNamespace, true)) {
    if (prefs.isKey(kPrefsBackupPassKey)) {
      prefs.getString(kPrefsBackupPassKey, backup_pass, sizeof(backup_pass));
    }
    prefs.end();
  }
  Serial.printf("Saved WiFi failed - trying backup network %s\n", s_backup_ssid);
  WiFi.persistent(false);  // keep the saved network as the one to try first
  const bool ok = tryConnectWithUi(String(s_backup_ssid), String(backup_pass), show_ui);
  WiFi.persistent(true);   // the core's default
  return ok;
}

bool openConfigPortal() {
  // With a network already saved (it was just unreachable - say the router
  // was still starting after a power cut), close the hotspot after a while
  // and go back to retrying it. Using the setup page keeps the hotspot open.
  const bool have_saved = storedWifiCredentials();
  s_wm.setConfigPortalTimeout(have_saved ? config::kWifiSavedNetworkPortalSec
                                         : config::kWifiPortalTimeoutSec);
  stopLanWebPortal();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  delay(50);
  ui::radarDisplayHidden();
  statusScreenPortal();
  s_wm.setConfigPortalBlocking(false);
  s_wm.setHttpPort(80);  // the captive portal only works on the default port
  s_lan_routes = false;
  s_wm.startConfigPortal(services::device::setupApName());
  if (s_wm.getConfigPortalActive() && s_wm.server &&
      WiFi.softAPIP() != IPAddress(0, 0, 0, 0)) services::update::confirmBoot();
  s_primary_cached = false;  // the portal may save a different network
  while (s_wm.getConfigPortalActive()) {
    bootButtonPollLongPress();
    if (s_wm.process()) {
      return true;
    }
    delay(10);
  }
  return wifiLinkUp();
}

}  // namespace

bool wifiShowsSetupScreenOnBoot() {
  if (s_force_config_portal) {
    return true;
  }
  Preferences prefs;
  if (!prefs.begin(kWifiPrefsNamespace, false)) {
    return false;
  }
  const bool pending = prefs.getBool(kPrefsForcePortalKey, false);
  prefs.end();
  return pending;
}

bool wifiSetBackup(const char* ssid, const char* pass) {
  if (!ssid || !pass || strlen(ssid) > kSsidMax || strlen(pass) > kPassMax) return false;
  if (ssid[0] == '\0') {
    clearBackupNetwork();
    return true;
  }
  Preferences prefs;
  if (!prefs.begin(kWifiPrefsNamespace, false)) return false;
  prefs.putString(kPrefsBackupSsidKey, ssid);
  prefs.putString(kPrefsBackupPassKey, pass);
  prefs.end();
  strncpy(s_backup_ssid, ssid, kSsidMax);
  s_backup_ssid[kSsidMax] = '\0';
  s_backup_loaded = true;
  return true;
}

const char* wifiBackupSsid() {
  loadBackupSsid();
  return s_backup_ssid;
}

bool wifiBootButtonPressed() {
  return digitalRead(config::kBootPin) == LOW;
}

void bootButtonInit() { initBootButton(); }

bool bootButtonConsumeTap(uint32_t& released, uint32_t& held) {
  portENTER_CRITICAL(&s_boot_mux);
  const bool tap = s_tap_read != s_tap_write;
  if (tap) {
    released = s_tap_times[s_tap_read];
    held = s_tap_holds[s_tap_read];
    s_tap_read = (s_tap_read + 1) % kTapQueueSize;
  }
  portEXIT_CRITICAL(&s_boot_mux);
  return tap;
}

void bootButtonClearTaps() {
  portENTER_CRITICAL(&s_boot_mux);
  s_tap_read = s_tap_write;
  portEXIT_CRITICAL(&s_boot_mux);
}

bool bootButtonHeld(uint32_t& held) {
  portENTER_CRITICAL(&s_boot_mux);
  const bool down = s_boot_is_down;
  held = down ? uint32_t(millis() - s_boot_down_ms) : 0;
  portEXIT_CRITICAL(&s_boot_mux);
  return down;
}

void bootButtonPollLongPress() {
  portENTER_CRITICAL(&s_boot_mux);
  const uint32_t held = s_boot_is_down ? uint32_t(millis() - s_boot_down_ms) : 0;
  const bool reset = s_reset_pending || held >= config::kBootResetHoldMs;
  portEXIT_CRITICAL(&s_boot_mux);
  // During a trial installation a shorter hold returns to the original
  // firmware, before the Wi-Fi reset could start.
  if (services::install::trial()) {
    s_reset_pending = false;
    // Polled from the main loop and from the setup portal's loops alike.
    services::install::loop();
    if (held >= services::install::kRevertHoldMs) {
      ui::radarDisplayHidden();
      statusScreenReturningToStock();
      delay(800);
      services::install::returnToStock("button held");
    }
    return;
  }
  if (reset) {
    Serial.println("BOOT held — resetting WiFi");
    wifiResetCredentialsAndReboot();
  }
}

void wifiResetCredentialsAndReboot() {
  resetWifiCredentials();
  ui::radarDisplayHidden();
  statusScreenWifiReset();
  delay(800);
  esp_restart();
}

bool wifiReconnect() {
  initBootButton();
  Serial.println("WiFi reconnecting...");
  return connectSavedNetwork(true);
}

void wifiLoop() {
  ensureWifiManager();
  // Port or device name changed (web page or portal form): restart the server on the new one.
  // Done here, outside the request handler, so the reply has already gone out.
  const bool port_changed =
      services::web::consumeRestartRequest() ||
      (s_lan_port != 0 && (s_lan_port != services::device::httpPort() ||
                           strcmp(s_lan_host, services::device::hostname()) != 0));
  if (port_changed && s_wm.getWebPortalActive()) {
    delay(150);  // let the HTTP response drain
    stopLanWebPortal();
  }
  if (wifiLinkUp()) {
    if (!s_wm.getWebPortalActive() && !s_wm.getConfigPortalActive()) {
      startLanWebPortal();
    }
    if (s_wm.getWebPortalActive() || s_wm.getConfigPortalActive()) {
      bootButtonPollLongPress();
      s_wm.process();
    }
  } else {
    stopLanWebPortal();
  }
}

/** A new installation joins the network the original GeekMagic firmware used. */
static void importStockWifi() {
  services::install::StockSettings stock;
  if (!services::install::stockSettings(stock) || stock.ssid[0] == '\0') return;
  wifi_config_t conf = {};
  memcpy(conf.sta.ssid, stock.ssid, strnlen(stock.ssid, sizeof(conf.sta.ssid)));
  memcpy(conf.sta.password, stock.password,
         strnlen(stock.password, sizeof(conf.sta.password)));
  memset(&stock, 0, sizeof(stock));
  // Saved to flash like a network entered in the portal.
  if (esp_wifi_set_config(WIFI_IF_STA, &conf) == ESP_OK) {
    Serial.println("Using the Wi-Fi network saved by the original firmware");
  }
  memset(&conf, 0, sizeof(conf));
}

bool wifiSetupConnect() {
  initBootButton();
  ensureWifiManager();

  const bool force_portal = consumeForceConfigPortal();
  WiFi.setAutoReconnect(false);

  if (force_portal) {
    eraseWifiCredentials();
    WiFi.mode(WIFI_OFF);
    delay(100);
  }

  if (force_portal) {
    Serial.println("Opening WiFi setup portal (after reset)");
    if (openConfigPortal() && wifiLinkUp()) {
      WiFi.setAutoReconnect(true);
      Serial.printf("Connected: %s  IP %s\n", WiFi.SSID().c_str(),
                    WiFi.localIP().toString().c_str());
      return true;
    }
    Serial.println("WiFi connection failed");
    ui::radarDisplayHidden();
    statusScreenConnectFailed();
    return false;
  }

  Serial.println("Connecting to WiFi (portal opens if needed)...");

  if (wifiLinkUp()) {
    WiFi.setAutoReconnect(true);
    Serial.printf("Connected: %s  IP %s\n", WiFi.SSID().c_str(),
                  WiFi.localIP().toString().c_str());
    return true;
  }

  if (!storedWifiCredentials()) importStockWifi();
  if (storedWifiCredentials() && connectSavedNetwork(true)) {
    WiFi.setAutoReconnect(true);
    Serial.printf("Connected: %s  IP %s\n", WiFi.SSID().c_str(),
                  WiFi.localIP().toString().c_str());
    return true;
  }

  if (storedWifiCredentials()) {
    Serial.println("Saved WiFi could not connect — opening setup portal");
  } else {
    Serial.println("No saved WiFi — opening setup portal");
  }

  if (openConfigPortal() && wifiLinkUp()) {
    WiFi.setAutoReconnect(true);
    Serial.printf("Connected: %s  IP %s\n", WiFi.SSID().c_str(),
                  WiFi.localIP().toString().c_str());
    return true;
  }

  Serial.println("WiFi connection failed");
  ui::radarDisplayHidden();
  statusScreenConnectFailed();
  return false;
}
