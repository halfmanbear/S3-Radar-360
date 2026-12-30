#include "services/install.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_flash_partitions.h>
#include <esp_image_format.h>
#include <esp_ota_ops.h>
#include <esp_rom_crc.h>
#include <esp_spi_flash.h>

#include <cmath>
#include <cstring>
#include <memory>

namespace services::install {

namespace {

struct Expected {
  esp_partition_type_t type;
  esp_partition_subtype_t subtype;
  const char* label;
  uint32_t address;
  uint32_t size;
};

// GeekMagic's layout, as read from a factory flash dump (partitions/rd03.csv).
constexpr esp_partition_subtype_t kLittleFs = static_cast<esp_partition_subtype_t>(0x83);
const Expected kLayout[] = {
    {ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, "nvs", 0x9000, 0x6000},
    {ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, "otadata", 0xF000, 0x2000},
    {ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_PHY, "phy_init", 0x11000, 0x1000},
    {ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, "ota_0", 0x20000, 0x500000},
    {ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, "ota_1", 0x520000, 0x500000},
    {ESP_PARTITION_TYPE_DATA, kLittleFs, "storage", 0xA20000, 0x5E0000},
};
constexpr size_t kLayoutCount = sizeof(kLayout) / sizeof(kLayout[0]);

/** scripts/app_image.py writes this in front of the version of every image of ours. */
constexpr char kOurVersionPrefix[] = "s3-radar-360 ";
constexpr char kStockProject[] = "radar21en";

constexpr char kNamespace[] = "install";
/** otadata sequence number of the trial that has already started once. */
constexpr char kKeyTrialSeq[] = "trial_seq";

const char* s_problem = "not checked";
const esp_partition_t* s_running = nullptr;
const esp_partition_t* s_other = nullptr;
bool s_trial = false;
bool s_stock = false;
char s_stock_version[32] = "";

const char* checkLayout() {
  if (spi_flash_get_chip_size() < 0x1000000) return "Flash is smaller than 16 MB";
  size_t partitions = 0;
  esp_partition_iterator_t it =
      esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
  for (; it != nullptr; it = esp_partition_next(it)) ++partitions;
  if (partitions != kLayoutCount) return "Partition table is not the stock GeekMagic layout";
  for (const Expected& e : kLayout) {
    const esp_partition_t* p = esp_partition_find_first(e.type, e.subtype, e.label);
    if (p == nullptr || p->address != e.address || p->size != e.size) {
      return "Partition table is not the stock GeekMagic layout";
    }
  }
  s_running = esp_ota_get_running_partition();
  s_other = esp_ota_get_next_update_partition(nullptr);
  if (s_running == nullptr || s_other == nullptr || s_running == s_other ||
      s_running->type != ESP_PARTITION_TYPE_APP || s_other->type != ESP_PARTITION_TYPE_APP) {
    return "Firmware is not running from a stock firmware slot";
  }
  return nullptr;
}

/** True when `part` holds a complete image whose checksum and hash are valid. */
bool imageIntact(const esp_partition_t* part) {
  const esp_partition_pos_t pos = {part->address, part->size};
  esp_image_metadata_t data{};
  return esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &data) == ESP_OK;
}

bool stockImage(const esp_partition_t* part, esp_app_desc_t& desc) {
  return esp_ota_get_partition_description(part, &desc) == ESP_OK &&
         strcmp(desc.project_name, kStockProject) == 0 &&
         strncmp(desc.version, kOurVersionPrefix, sizeof(kOurVersionPrefix) - 1) != 0;
}

/** otadata sequence number that selected the running slot, or 0. */
uint32_t runningSeq() {
  const esp_partition_t* data = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
  if (data == nullptr) return 0;
  const uint32_t slot = s_running->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0 ? 0 : 1;
  uint32_t best = 0;
  for (uint32_t sector = 0; sector < 2; ++sector) {
    esp_ota_select_entry_t entry;
    if (esp_partition_read(data, sector * SPI_FLASH_SEC_SIZE, &entry, sizeof(entry)) != ESP_OK) {
      continue;
    }
    if (entry.ota_seq == 0 || entry.ota_seq == UINT32_MAX ||
        entry.crc != esp_rom_crc32_le(UINT32_MAX, reinterpret_cast<const uint8_t*>(&entry.ota_seq),
                                      sizeof(entry.ota_seq)) ||
        (entry.ota_seq - 1) % 2 != slot) {
      continue;
    }
    if (entry.ota_seq > best) best = entry.ota_seq;
  }
  return best;
}

void forgetTrial() {
  Preferences prefs;
  if (prefs.begin(kNamespace, false)) {
    if (prefs.isKey(kKeyTrialSeq)) prefs.remove(kKeyTrialSeq);
    prefs.end();
  }
}

}  // namespace

void begin() {
  s_problem = checkLayout();
  if (s_problem != nullptr) {
    Serial.printf("install: %s - storage writes and updates are off\n", s_problem);
    return;
  }
  esp_app_desc_t desc{};
  s_stock = stockImage(s_other, desc) && imageIntact(s_other);
  if (s_stock) snprintf(s_stock_version, sizeof(s_stock_version), "%s", desc.version);

  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  const bool known = esp_ota_get_state_partition(s_running, &state) == ESP_OK;
  // No otadata entry (it was erased for a serial upload) means nothing to fall back to.
  s_trial = known && state != ESP_OTA_IMG_VALID && s_stock;
  Serial.printf("install: running %s, state %d, original firmware %s%s\n", s_running->label,
                static_cast<int>(state), s_stock ? s_stock_version : "not present",
                s_trial ? " - TRIAL" : "");
  if (!s_trial) return;

  if (state == ESP_OTA_IMG_PENDING_VERIFY) {
    // The bootloader marked the image pending: it supports rollback and
    // starts the original firmware by itself if the radar restarts before the
    // image is kept. Its abort leaves no trace here, and GeekMagic's next
    // install can reuse the same otadata sequence number, so a record kept
    // for the case below would be stale.
    forgetTrial();
    return;
  }
  // A bootloader without rollback support leaves the image NEW and starts it
  // again after any restart. A second start of the same trial means the radar
  // restarted without the firmware being kept. returnToStock() clears the
  // record, so a later install starts fresh.
  const uint32_t seq = runningSeq();
  Preferences prefs;
  uint32_t started = 0;
  if (prefs.begin(kNamespace, false)) {
    started = prefs.getUInt(kKeyTrialSeq, 0);
    if (seq != 0 && started != seq) prefs.putUInt(kKeyTrialSeq, seq);
    prefs.end();
  }
  if (seq != 0 && started == seq) {
    returnToStock("restarted during the trial");
  }
}

void loop() {
  if (s_trial && millis() >= kTrialMs) returnToStock("trial time ran out");
}

bool layoutSupported() { return s_problem == nullptr; }

const char* layoutProblem() { return s_problem; }

bool trial() { return s_trial; }

uint32_t trialSecondsLeft() {
  if (!s_trial) return 0;
  const uint32_t now = millis();
  return now >= kTrialMs ? 0 : (kTrialMs - now + 999) / 1000;
}

bool keep() {
  if (!s_trial) return true;
  if (esp_ota_mark_app_valid_cancel_rollback() != ESP_OK) {
    Serial.println("install: could not keep this firmware");
    return false;
  }
  forgetTrial();
  s_trial = false;
  Serial.println("install: firmware kept");
  return true;
}

bool stockAvailable() { return s_stock; }

void forgetStock() { s_stock = false; }

const char* stockVersion() { return s_stock ? s_stock_version : ""; }

namespace {

// radar21en 0.4.63 keeps its settings as one blob in NVS. The offsets come
// from a factory flash dump; other versions may differ, so none is read.
constexpr char kStockSettingsVersion[] = "0.4.63";
constexpr char kStockSettingsNamespace[] = "radar_cfg";
constexpr char kStockSettingsKey[] = "settings";
constexpr size_t kStockSettingsSize = 1072;
constexpr size_t kSsidAt = 8;
constexpr size_t kSsidField = 33;
constexpr size_t kPasswordAt = 41;
constexpr size_t kPasswordField = 65;
constexpr size_t kLatAt = 144;
constexpr size_t kLonAt = 152;

/** Length of the NUL-terminated string in a fixed field, or -1. */
int fieldLength(const uint8_t* field, size_t size) {
  const void* end = memchr(field, 0, size);
  return end != nullptr ? static_cast<const uint8_t*>(end) - field : -1;
}

}  // namespace

bool stockSettings(StockSettings& out) {
  memset(&out, 0, sizeof(out));
  if (!s_stock || strcmp(s_stock_version, kStockSettingsVersion) != 0) return false;
  std::unique_ptr<uint8_t[]> blob(new (std::nothrow) uint8_t[kStockSettingsSize]);
  if (!blob) return false;
  Preferences prefs;
  if (!prefs.begin(kStockSettingsNamespace, true)) return false;
  const bool read = prefs.getBytesLength(kStockSettingsKey) == kStockSettingsSize &&
                    prefs.getBytes(kStockSettingsKey, blob.get(), kStockSettingsSize) ==
                        kStockSettingsSize;
  prefs.end();
  if (!read) return false;

  const int ssid = fieldLength(blob.get() + kSsidAt, kSsidField);
  const int pass = fieldLength(blob.get() + kPasswordAt, kPasswordField);
  // WPA passphrases are 8-63 characters (64 for a raw key); empty is open.
  if (ssid >= 1 && ssid <= 32 && (pass == 0 || (pass >= 8 && pass <= 64))) {
    memcpy(out.ssid, blob.get() + kSsidAt, ssid);
    memcpy(out.password, blob.get() + kPasswordAt, pass);
  }
  memcpy(&out.lat, blob.get() + kLatAt, sizeof(double));
  memcpy(&out.lon, blob.get() + kLonAt, sizeof(double));
  out.has_location = std::isfinite(out.lat) && std::isfinite(out.lon) &&
                     fabs(out.lat) <= 90 && fabs(out.lon) <= 180 &&
                     !(out.lat == 0 && out.lon == 0);
  memset(blob.get(), 0, kStockSettingsSize);
  return out.ssid[0] != '\0' || out.has_location;
}

bool returnToStock(const char* why) {
  if (!s_stock || !imageIntact(s_other)) {
    Serial.printf("install: cannot return to the original firmware (%s)\n", why);
    return false;
  }
  Serial.printf("install: returning to the original firmware (%s)\n", why);
  forgetTrial();
  Serial.flush();
  // Marks this image invalid, so the bootloader starts the original from its
  // own otadata entry, as GeekMagic last confirmed it.
  esp_ota_mark_app_invalid_rollback_and_reboot();
  // Only reached when otadata has no entry for the original: select it directly.
  if (esp_ota_set_boot_partition(s_other) == ESP_OK) {
    delay(100);
    esp_restart();
  }
  Serial.println("install: could not select the original firmware");
  return false;
}

const esp_partition_t* updateSlot() { return layoutSupported() ? s_other : nullptr; }

}  // namespace services::install
