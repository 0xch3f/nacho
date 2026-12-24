#include "ota.h"
#include "net.h"
#include <ArduinoJson.h>
#include <Update.h>
#include <b64.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>

// Tells the Arduino core not to approve a new version just because it started.
extern "C" bool verifyRollbackLater() { return true; }

namespace {
bool busy = false, done = false, trial = false, checked = false;
size_t size = 0, at = 0;
uint32_t heardAt = 0, linkedAt = 0;
std::string want;
mbedtls_sha256_context sha;

std::string fail(const char* why) {
  if (busy) { Update.abort(); mbedtls_sha256_free(&sha); }
  busy = false;
  return std::string("{\"t\":\"fw\",\"err\":\"") + why + "\"}";
}
}  // namespace

std::string ota::build() {
  static std::string b;
  if (b.empty()) {
    uint8_t h[32]; char t[13] = "";
    if (esp_partition_get_sha256(esp_ota_get_running_partition(), h) == ESP_OK) for (int i = 0; i < 6; i++) sprintf(t + i * 2, "%02x", h[i]);
    b = t;
  }
  return b;
}

int ota::percent() { return done ? 100 : busy ? (int)(at * 99ull / size) : -1; }

std::string ota::onLine(const char* s, size_t n) {
  if (done) return "";
  JsonDocument d;
  if (deserializeJson(d, s, n)) return fail("Bad data");
  heardAt = millis();
  if (d["size"].is<size_t>()) {
    if (busy) fail("");
    if (trial) return fail("Still settling in after the last update. Try again in a minute");
    size = d["size"]; want = d["sha"] | ""; at = 0;
    if (!size || want.size() != 64) return fail("Bad details");
    if (!Update.begin(size, U_FLASH)) return fail("No room for it");
    mbedtls_sha256_init(&sha); mbedtls_sha256_starts(&sha, 0); busy = true;
    return "{\"t\":\"fw\",\"at\":0}";
  }
  if (!busy) return fail("No update is running");
  if ((d["at"] | (size_t)-1) != at) return fail("A piece went missing");
  std::string p = unb64(d["d"] | "");
  if (p.empty() || at + p.size() > size) return fail("Bad data");
  mbedtls_sha256_update(&sha, (const uint8_t*)p.data(), p.size());
  if (Update.write((uint8_t*)p.data(), p.size()) != p.size()) return fail("Couldn't store it");
  at += p.size();
  if (at < size) return "{\"t\":\"fw\",\"at\":" + std::to_string(at) + "}";
  uint8_t h[32]; char hex[65]; mbedtls_sha256_finish(&sha, h);
  for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", h[i]);
  if (want != hex) return fail("It got damaged on the way");
  if (!Update.end()) return fail("It isn't valid firmware");
  mbedtls_sha256_free(&sha); busy = false; done = true;
  return "{\"t\":\"fw\",\"done\":true}";
}

void ota::poll(bool linked) {
  uint32_t now = millis();
  if (done && now - heardAt > 900) ESP.restart();                       // leaves time for the last reply and one more frame
  if (busy && now - heardAt > 15000) fail("");                         // the Mac went away: carry on with what we have
  if (!checked) {
    checked = true; esp_ota_img_states_t st;
    trial = esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
  }
  if (!trial) return;
  // First run of a new version. It has to reach the Mac, or there would be no way to fix it without a cable.
  if (!linked) linkedAt = 0; else if (!linkedAt) linkedAt = stamp(now);
  if (linkedAt && now - linkedAt > 5000) { trial = false; esp_ota_mark_app_valid_cancel_rollback(); }
  else if (now > 180000) esp_ota_mark_app_invalid_rollback_and_reboot();
}
