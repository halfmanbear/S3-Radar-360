#include "services/performance.h"
#include "services/firmware_update.h"
#include "services/update_package.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_http_client.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>

#include <algorithm>
#include <atomic>

#include "config.h"
#include "release_notes.h"
#include "services/install.h"

// The Arduino WiFiClientSecure library has a different header of the same name.
extern "C" esp_err_t esp_crt_bundle_attach(void* config);

// Arduino normally confirms a pending image before setup() runs.
extern "C" bool verifyRollbackLater() { return true; }

namespace services::update {
namespace {

constexpr size_t kImagePrefixSize = 36;
constexpr size_t kReleaseLimit = 24576;
constexpr uint32_t kRequestTimeoutMs = 180000;
constexpr char kAsset[] = "s3-radar-360-";  // followed by the board ID and .pru

std::atomic<bool> s_busy{false};
std::atomic<bool> s_restart{false};
std::atomic<unsigned> s_progress{0};
std::atomic<const char*> s_status{"Ready"};
bool s_display_ready = false;
char s_latest[32] = "";
String s_download_url;
Schedule schedule;
Notice online;
std::atomic<bool> transferring_now{false};

/**
 * The other stock firmware slot. Nothing while the layout is not the stock
 * one, or during a trial installation: a trial is kept or undone first.
 */
const esp_partition_t* slot() {
  if (!config::kWebFirmwareUpdate || install::trial()) return nullptr;
  const auto* next = install::updateSlot();
  return next && next->size == config::kUpdateSlotLength ? next : nullptr;
}

class PackageWriter {
 public:
  void begin(const Notice& selected, bool local, bool replace_stock) {
    reset();
    replace_stock_ = replace_stock;
    expected_version_ = selected.version;
    local_ = local ? &selected : nullptr;
    record_.begin(selected);
    s_progress = 0;
    s_status = "Receiving update";
  }

  bool write(const uint8_t* data, size_t size) {
    if (failed_) return false;
    if (prefix_size_ < sizeof(prefix_)) {
      const size_t copied = std::min(size, sizeof(prefix_) - prefix_size_);
      memcpy(reinterpret_cast<uint8_t*>(&prefix_) + prefix_size_, data, copied);
      prefix_size_ += copied;
      size -= copied;
      data += copied;
      if (prefix_size_ < sizeof(prefix_)) return true;
      if (!startImage() || !writeImage(prefix_.image, sizeof(prefix_.image))) return false;
    }
    return writeImage(data, size);
  }

  bool finish() {
    if (failed_) return false;
    if (!handle_ || written_ != length_) return fail("Incomplete update package");
    if (!record_.found()) return fail("Release notes do not match the package");
    uint8_t digest[32];
    if (mbedtls_sha256_finish_ret(&sha_, digest) ||
        memcmp(digest, prefix_.header + kDigestOffset, sizeof(digest)) != 0) {
      return fail("Update SHA-256 does not match");
    }
    const auto result = esp_ota_end(handle_);
    handle_ = 0;
    if (result != ESP_OK) return fail("Invalid firmware image");
    if (esp_ota_set_boot_partition(partition_) != ESP_OK) return fail("Could not select the new boot slot");
    reset();
    s_progress = 100;
    s_status = "Installed. Restarting";
    s_restart = true;
    return true;
  }

  bool fail(const char* reason) {
    reset();
    failed_ = true;
    s_status = reason;
    return false;
  }

 private:
  void reset() {
    if (handle_) esp_ota_abort(handle_);
    if (sha_ready_) mbedtls_sha256_free(&sha_);
    sha_ready_ = false;
    handle_ = 0;
    length_ = written_ = prefix_size_ = 0;
    failed_ = false;
  }

  bool startImage() {
    partition_ = slot();
    const char* error = validateHeader(prefix_.header, config::kUpdateTarget, expected_version_,
                                       partition_ ? partition_->size : 0, kImagePrefixSize, length_);
    if (error) return fail(error);
    if (local_ && !local_->matches(prefix_.header))
      return fail("Package differs from confirmed file");
    const uint8_t* image = prefix_.image;
    if (image[0] != 0xe9 || (image[12] | image[13] << 8) != CONFIG_IDF_FIRMWARE_CHIP_ID ||
        memcmp(image + 32, "\x32\x54\xcd\xab", 4) != 0) {
      return fail("Package does not contain a compatible app image");
    }
    if (install::stockAvailable() && !replace_stock_) {
      return fail("Confirm that this update replaces the original GeekMagic firmware");
    }
    if (esp_ota_begin(partition_, OTA_WITH_SEQUENTIAL_WRITES, &handle_) != ESP_OK) {
      return fail("Could not open the inactive firmware slot");
    }
    install::forgetStock();  // the slot has started to be erased
    mbedtls_sha256_init(&sha_);
    sha_ready_ = true;
    if (mbedtls_sha256_starts_ret(&sha_, 0)) return fail("Could not start SHA-256");
    return true;
  }

  bool writeImage(const uint8_t* data, size_t size) {
    if (!size) return true;
    if (size > length_ - written_) return fail("Update exceeds its declared length");
    if (mbedtls_sha256_update_ret(&sha_, data, size) ||
        esp_ota_write(handle_, data, size) != ESP_OK) return fail("Writing the update failed");
    record_.feed(data, size);
    written_ += size;
    s_progress = written_ * 99 / length_;
    return true;
  }

  struct Prefix {
    uint8_t header[kHeaderSize];
    uint8_t image[kImagePrefixSize];
  } prefix_;
  static_assert(sizeof(Prefix) == kHeaderSize + kImagePrefixSize, "Unexpected package padding");
  size_t prefix_size_ = 0;
  size_t length_ = 0;
  size_t written_ = 0;
  bool failed_ = false;
  bool sha_ready_ = false;
  esp_ota_handle_t handle_ = 0;
  mbedtls_sha256_context sha_;
  const esp_partition_t* partition_ = nullptr;
  RecordCheck record_;
  const Notice* local_ = nullptr;
  const char* expected_version_ = nullptr;
  bool replace_stock_ = false;
};

PackageWriter s_writer;

bool githubUrl(const String& url) {
  return url.startsWith("https://api.github.com/") ||
         url.startsWith("https://github.com/") ||
         url.startsWith("https://release-assets.githubusercontent.com/") ||
         url.startsWith("https://objects.githubusercontent.com/");
}

struct Request {
  explicit Request(bool is_firmware) : firmware(is_firmware) {}
  bool firmware;
  String response;
  String redirect;
  bool rejected = false;
  uint32_t started = millis();
};

esp_err_t onHttpEvent(esp_http_client_event_t* event) {
  auto& request = *static_cast<Request*>(event->user_data);
  if (event->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(event->header_key, "Location")) {
    request.redirect = event->header_value;
  }
  if (event->event_id != HTTP_EVENT_ON_DATA ||
      esp_http_client_get_status_code(event->client) != 200 || request.rejected) return ESP_OK;

  if (millis() - request.started > kRequestTimeoutMs) {
    request.rejected = true;
    s_status = "GitHub transfer timed out";
    if (request.firmware) s_writer.fail("Firmware download timed out");
  } else if (request.firmware) {
    request.rejected = !s_writer.write(static_cast<const uint8_t*>(event->data), event->data_len);
  } else {
    request.rejected = request.response.length() + event->data_len > kReleaseLimit ||
                       !request.response.concat(static_cast<const char*>(event->data), event->data_len);
  }
  return request.rejected ? ESP_FAIL : ESP_OK;
}

bool githubGet(String url, Request& request) {
  for (int hop = 0; hop < 5 && githubUrl(url); ++hop) {
    request.redirect = "";
    esp_http_client_config_t config{};
    config.url = url.c_str();
    config.crt_bundle_attach = esp_crt_bundle_attach;
    // GitHub signs asset redirects. Both Location and the next request
    // line can exceed the ESP HTTP client's default 512-byte buffers.
    if (request.firmware) {
      config.buffer_size = 2048;
      config.buffer_size_tx = 2048;
    }
    config.timeout_ms = 12000;
    config.disable_auto_redirect = true;
    config.event_handler = onHttpEvent;
    config.user_data = &request;
    config.user_agent = "PlaneRadar";
    auto client = esp_http_client_init(&config);
    if (!client) {
      Serial.printf("OTA HTTP init failed hop=%d heap=%u\n", hop, ESP.getFreeHeap());
      return false;
    }
    esp_http_client_set_header(client, "Accept", request.firmware
        ? "application/octet-stream" : "application/vnd.github+json");
    const auto result = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    const bool complete = esp_http_client_is_complete_data_received(client);
    // Avoid logging signed URLs or authorization parameters.
    Serial.printf("OTA %s hop=%d result=%s HTTP=%d complete=%d rejected=%d "
                  "url_len=%u redirect_len=%u elapsed_ms=%lu heap=%u\n",
                  request.firmware ? "asset" : "metadata", hop, esp_err_to_name(result),
                  status, complete, request.rejected, unsigned(url.length()),
                  unsigned(request.redirect.length()), millis() - request.started, ESP.getFreeHeap());
    esp_http_client_cleanup(client);
    if (status == 200) return result == ESP_OK && complete && !request.rejected;
    if (status < 300 || status >= 400 || request.redirect.isEmpty()) return false;
    url = request.redirect;
  }
  return false;
}

bool checkRelease() {
  perf::Timer timer(perf::Release);
  Request request(false);
  if (!githubGet("https://api.github.com/repos/" PLANE_RADAR_RELEASE_REPO "/releases/latest", request)) {
    s_status = "Could not reach GitHub over verified HTTPS";
    return false;
  }
  JsonDocument filter;
  filter["body"] = true;
  filter["tag_name"] = true;
  filter["draft"] = true;
  filter["prerelease"] = true;
  auto asset = filter["assets"].add<JsonObject>();
  asset["name"] = true;
  asset["id"] = true;
  asset["browser_download_url"] = true;
  JsonDocument release;
  if (deserializeJson(release, request.response, DeserializationOption::Filter(filter))) {
    s_status = "Could not read the GitHub release";
    return false;
  }
  const char* tag = release["tag_name"] | "";
  Version version{};
  if (*tag == 'v') ++tag;
  if (strlen(tag) > 15 || !parseVersion(tag, version) || release["draft"] == true || release["prerelease"] == true) {
    s_status = "GitHub did not return a stable version";
    return false;
  }
  s_download_url = "";
  snprintf(s_latest, sizeof(s_latest), "%s", tag);
  if (!newerVersion(s_latest, config::kFirmwareVersion)) {
    s_status = "Firmware is up to date";
    return true;
  }
  const String name = String(kAsset) + config::kUpdateTarget + ".pru";
  for (JsonObject entry : release["assets"].as<JsonArray>()) {
    const char* url = entry["browser_download_url"] | "";
    if (name == (entry["name"] | "") &&
        String(url).startsWith("https://github.com/" PLANE_RADAR_RELEASE_REPO "/releases/download/")) {
      const char* record = strstr(release["body"] | "", "RD03NOTES|");
      if (!online.parse(tag, record)) {
        s_status = "Invalid release highlights";
        return false;
      }
      // Pin the immutable asset ID. Replacing a file under the same tag
      // must not silently change the package after a physical tap.
      const uint64_t id = entry["id"] | uint64_t(0);
      if (!id) {
        s_status = "Missing release asset ID";
        return false;
      }
      char endpoint[192];
      snprintf(endpoint, sizeof(endpoint), "https://api.github.com/repos/"
               PLANE_RADAR_RELEASE_REPO "/releases/assets/%llu", (unsigned long long)id);
      s_download_url = endpoint;
      s_status = "Update available";
      return true;
    }
  }
  s_status = "No update package for this board in the latest release";
  return false;
}

bool s_replace_stock = false;

void updateTask(void* download) {
  if (download) {
    s_writer.begin(online, false, s_replace_stock);
    Request request(true);
    if (githubGet(s_download_url, request)) {
      s_writer.finish();
    } else if (!request.rejected) {
      s_writer.fail("Firmware download failed or was interrupted");
    }
  } else {
    const bool ok = checkRelease();
    schedule.complete(millis(), ok);
  }
  transferring_now = false;
  s_busy = false;
  vTaskDelete(nullptr);
}

bool startTask(bool install, bool replace_stock = false) {
  if (!available() || s_busy || s_restart || (install && s_download_url.isEmpty())) return false;
  transferring_now = install;
  s_replace_stock = replace_stock;
  s_status = install ? "Connecting to GitHub" : "Checking GitHub releases";
  s_progress = 0;
  s_busy = true;
  if (xTaskCreate(updateTask, "fw-update", 10240, install ? &s_writer : nullptr, 1, nullptr) == pdPASS) {
    return true;
  }
  s_status = "Could not start update task";
  transferring_now = false;
  s_busy = false;
  return false;
}

}  // namespace

bool available() { return slot() != nullptr; }

void setDisplayReady(bool ready) { s_display_ready = ready; }

void confirmBoot() {
  Serial.println(RELEASE_RECORD);
  // A trial installation is kept only when the user asks (services::install).
  if (install::trial()) return;
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
      state == ESP_OTA_IMG_PENDING_VERIFY) {
    if (!s_display_ready || esp_ota_mark_app_valid_cancel_rollback() != ESP_OK) {
      Serial.println("Failed to confirm OTA boot");
      esp_ota_mark_app_invalid_rollback_and_reboot();
    }
  }
}

bool check() { return startTask(false); }
bool download(bool replace_stock) { return startTask(true, replace_stock); }
bool busy() { return s_busy; }
bool downloadAvailable() { return !s_busy && !s_download_url.isEmpty() && !s_restart; }
bool restartReady() { return s_restart; }
const char* latest() { return s_busy ? "" : s_latest; }
const char* status() { return s_status; }
unsigned progress() { return s_progress; }

void poll(bool connected) {
  if (connected && !s_busy && !s_restart && schedule.due(millis()) && !check())
    schedule.complete(millis(), false);
}
bool transferring() { return transferring_now; }
const Notice& onlineNotice() { return online; }

bool beginUpload(const Notice& notice, bool replace_stock) {
  if (!available() || s_busy || s_restart) return false;
  s_busy = true;
  transferring_now = true;
  s_writer.begin(notice, true, replace_stock);
  return true;
}

bool writeUpload(const uint8_t* data, size_t size) { return s_writer.write(data, size); }

bool finishUpload() {
  const bool ok = s_writer.finish();
  transferring_now = false;
  s_busy = false;
  return ok;
}

void abortUpload() {
  s_writer.fail("Upload interrupted");
  transferring_now = false;
  s_busy = false;
}

}  // namespace services::update
