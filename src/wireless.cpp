#ifdef CHARM_WIRELESS
#include "wireless.h"
#include "charm_font.h"
#include <Arduino.h>
#include "watch_transport.h"
#include <M5Unified.h>
#include <Preferences.h>
#include <atomic>
#include <esp_http_client.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ecdsa.h>

#ifndef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "Wireless updates require a rollback-enabled SDK and bootloader"
#endif

// Arduino would otherwise accept a pending image before setup even starts.
extern "C" const uint8_t charm_wireless_stamp[];
extern "C" bool verifyRollbackLater() { return true; }
extern "C" esp_err_t esp_crt_bundle_attach(void*);

namespace wireless {
Profile profile;
const uint16_t* fallback;
namespace {
std::atomic<State> status{Idle};
Request requested;
uint64_t requestTicket, installTicket;
std::atomic<uint32_t> advertised{0};
bool enabled = false;
std::atomic<int> percent{0};
std::atomic<bool> power{false};
Manifest selected;
uint32_t nextCheck = 60000;
const char channel[] = "https://github.com/YusukeIt0/dot-charm/releases/download/watch-updates/";
bool digest(const void* data, size_t length, const uint8_t* expected) {
  uint8_t sum[32];
  return mbedtls_sha256_ret(static_cast<const uint8_t*>(data), length, sum, 0) == 0 &&
         memcmp(sum, expected, 32) == 0;
}
const esp_partition_t* target() {
  auto* running = esp_ota_get_running_partition();
  auto* next = esp_ota_get_next_update_partition(nullptr);
  auto* active = esp_ota_get_boot_partition();
  return running && active && running->address == active->address && next &&
         safeSlot(running->address, next->address, next->size) ? next : nullptr;
}

struct Buffer {
  uint8_t* data;
  size_t capacity, size;
  uint32_t started;
  bool failed;
};
esp_err_t collect(esp_http_client_event_t* e) {
  auto& b = *static_cast<Buffer*>(e->user_data);
  if (e->event_id != HTTP_EVENT_ON_DATA || esp_http_client_get_status_code(e->client) != 200) return ESP_OK;
  if (b.failed || millis() - b.started > 120000 || size_t(e->data_len) > b.capacity - b.size) {
    b.failed = true;
    return ESP_FAIL;
  }
  memcpy(b.data + b.size, e->data, e->data_len);
  b.size += e->data_len;
  if (b.capacity > 1024) percent = b.size * 85 / b.capacity;
  return ESP_OK;
}
size_t get(const char* file, uint8_t* data, size_t size) {
  char url[160];
  snprintf(url, sizeof(url), "%s%s", channel, file);
  Buffer b{data, size, 0, millis(), false};
  // The public download never uses the paired client's credentials.
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.event_handler = collect;
  cfg.user_data = &b;
  cfg.max_redirection_count = 3;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 4096;
  cfg.timeout_ms = 12000;
  auto c = esp_http_client_init(&cfg);
  if (!c) return 0;
  bool ok = esp_http_client_perform(c) == ESP_OK && !b.failed &&
            esp_http_client_get_status_code(c) == 200 && esp_http_client_is_complete_data_received(c);
  esp_http_client_cleanup(c);
  return ok ? b.size : 0;
}

State readOffer() {
  uint8_t bytes[sizeof(Manifest) + 72], sum[32];
  size_t n = get("c152.v1", bytes, sizeof(bytes));
  if (n <= sizeof(Manifest) || mbedtls_sha256_ret(bytes, sizeof(Manifest), sum, 0)) return Failed;
  mbedtls_ecdsa_context key;
  mbedtls_ecdsa_init(&key);
  bool ok = !mbedtls_ecp_group_load(&key.grp, MBEDTLS_ECP_DP_SECP256R1) &&
            !mbedtls_ecp_point_read_binary(&key.grp, &key.Q, profile.verificationKey, 65) &&
            !mbedtls_ecp_check_pubkey(&key.grp, &key.Q) &&
            !mbedtls_ecdsa_read_signature(&key, sum, 32, bytes + sizeof(Manifest), n - sizeof(Manifest));
  mbedtls_ecdsa_free(&key);
  if (!ok) return Failed;
  memcpy(&selected, bytes, sizeof(selected));
  if (!compatible(selected, charm::fontId) || !target()) return Failed;
  if (selected.version <= build) return Current;
  advertised = selected.version;
  return Available;
}

State writeImage(uint8_t* data) {
  auto* next = target();
  if (!next || !data) return Failed;
  char file[48];
  snprintf(file, sizeof(file), "c152-%u.bin", unsigned(selected.version));
  const auto n = selected.size;
  if (get(file, data, n) != n || !digest(data, n, selected.hash) ||
      !imageMatches(data, n, charm_wireless_stamp, selected.version)) return Failed;
  struct Slot {
    const esp_partition_t* dest;
    esp_ota_handle_t handle;
    bool powered() { return power.load(); }
    bool start(size_t n) { return esp_ota_begin(dest, n, &handle) == ESP_OK; }
    bool write(const uint8_t* bytes, size_t n) { return esp_ota_write(handle, bytes, n) == ESP_OK; }
    void abort() { esp_ota_abort(handle); }
    void progress(size_t written, size_t n) { percent = 85 + 14 * written / n; delay(1); }
    bool finish() { return esp_ota_end(handle) == ESP_OK; }
    bool verify(uint8_t* bytes, size_t n) {
      return esp_partition_read(dest, 0, bytes, n) == ESP_OK && digest(bytes, n, selected.hash);
    }
    bool select() {
      if (esp_ota_set_boot_partition(dest) != ESP_OK) return false;
      // Rearm only after selecting a verified image, including retries of
      // the same version in the same slot. Never erase the invalid image.
      Preferences notes;
      if (notes.begin("charm-ota", true)) {
        const bool reported = notes.getBool("reported", false);
        notes.end();
        if (reported && notes.begin("charm-ota", false)) newTrial(notes);
      }
      return true;
    }
  } slot{next, 0};
  auto result = stage(slot, data, n);
  if (result == Restart) percent = 100;
  return result;
}

void worker(void*) {
  State result;
  if (status == Checking) {
    result = readOffer();
  } else {
    // Contact the Mac only for an installation initiated there. A lost
    // acknowledgement must not strand an already authorized installation.
    if (installTicket) message("installing", selected.version, installTicket);
    auto* data = static_cast<uint8_t*>(ps_malloc(selected.size));
    result = writeImage(data);
    free(data);
    if (installTicket) {
      message(result == Restart ? "restart" : result == Charging ? "charge" : "failed",
              selected.version, installTicket);
    }
  }
  status = result;
  vTaskDelete(nullptr);
}
void launch(State task) {
  status = task;
  percent = 0;
  if (task == Checking) advertised = 0;
  if (xTaskCreate(worker, "charm-update", 16384, nullptr, 1, nullptr) != pdPASS) status = Failed;
}
}

// A waiting connection can only ask for a fresh check-in. No update
// command, time allowance or Pet data is accepted on this connection.
int message(const char* stage, uint32_t version, uint64_t ticket) {
  watchnet::Headers headers;
  auto c = watchnet::client("/v1/watch", &headers);
  if (!c) return 0;
  char number[16], token[24];
  snprintf(number, sizeof(number), "%u", unsigned(version));
  snprintf(token, sizeof(token), "%llu", static_cast<unsigned long long>(ticket));
  esp_http_client_set_header(c, "X-Charm-Stage", stage);
  esp_http_client_set_header(c, "X-Charm-Offer", number);
  esp_http_client_set_header(c, "X-Charm-Ticket", token);
  esp_http_client_set_timeout_ms(c, 4000);
  int code = 0;
  if (watchnet::openPaired(c, 0, headers, 4000) == ESP_OK) {
    if (!ticket) esp_http_client_set_timeout_ms(c, 60000);
    if (esp_http_client_fetch_headers(c) >= 0) code = esp_http_client_get_status_code(c);
  }
  esp_http_client_cleanup(c);
  return code;
}

bool begin() {
  const auto* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, esp_partition_subtype_t(0x43), "profile");
  if (!p || p->address != profileAt || p->size != profileSize ||
      esp_partition_read(p, 0, &profile, sizeof(profile)) != ESP_OK ||
      !digest(&profile, offsetof(Profile, checksum), profile.checksum) ||
      memcmp(profile.magic, "DCPROF01", 8) || profile.language >= 9 ||
      profile.verificationKey[0] != 4) return false;
  if (profile.artLength) {
    static spi_flash_mmap_handle_t handle;
    const void* data = nullptr;
    if (profile.artLength != artSize ||
        esp_partition_mmap(p, sizeof(Profile), artSize, SPI_FLASH_MMAP_DATA, &data, &handle) != ESP_OK ||
        !digest(data, artSize, profile.artDigest)) return false;
    fallback = static_cast<const uint16_t*>(data);
  }
  return true;
}

void booted(bool healthy) {
  const auto* running = esp_ota_get_running_partition();
  esp_ota_img_states_t boot;
  if (!running || esp_ota_get_state_partition(running, &boot) != ESP_OK) {
    status = Failed;
    return;
  }
  healthy = healthy && int(M5.getBoard()) == 30 && target();
  // Restart only a trial boot. On an established installation the clock
  // can still be used even if history, touch or storage is unavailable.
  switch (startup(boot == ESP_OTA_IMG_PENDING_VERIFY, healthy)) {
    case RollBack: ESP.restart(); return;
    case Confirm:
      if (esp_ota_mark_app_valid_cancel_rollback() != ESP_OK) { ESP.restart(); return; }
      status = Updated;
      break;
    case Continue:
      if (boot != ESP_OTA_IMG_VALID || !healthy) { status = Failed; return; }
      if (esp_ota_get_last_invalid_partition()) {
        Preferences notes;
        if (notes.begin("charm-ota", false) && firstRecovery(notes)) status = Recovered;
      }
      break;
  }
  enabled = true;
}
State state() { return status; }
void leave() { if (status == Recovered || status == Updated) status = Idle; }
int progress() { return percent; }
bool working() { auto s = state(); return s == Checking || s == Installing || s == Restart; }
uint32_t runningBuild() { return enabled ? build : 0; }
uint32_t offer() {
  const auto s = state();
  return s == Available || s == Charging || s == Failed || s == Busy ? advertised.load() : 0;
}
const char* contact(bool home) {
  if (status == Recovered) return "recovered";
  if (status == Current) return "current";
  if (!offer()) return "idle";
  if (!home) return "busy";
  if (!enoughPower(M5.Power.getBatteryLevel(), M5.Power.isCharging())) return "charge";
  return status == Failed ? "failed" : "ready";
}
bool remote(uint32_t version, uint32_t remaining, uint64_t ticket) {
  if (version && version == offer() && ticket) {
    requestTicket = ticket;
    requested.receive(version, millis(), remaining);
  }
  return requested.pending();
}
void check(bool online, bool busy) {
  if (!enabled || working()) return;
  installTicket = 0;
  nextCheck = millis() + 12u * 3600u * 1000u;
  if (!online || time(nullptr) < 1704067200) status = Failed;
  else if (busy) status = Busy;
  else launch(Checking);
}
static void startInstall(bool online, bool busy, uint64_t ticket) {
  if (!offer()) return;
  if (!online) status = Failed;
  else if (busy) status = Busy;
  else if (!enoughPower(M5.Power.getBatteryLevel(), M5.Power.isCharging())) status = Charging;
  else {
    power = true;
    installTicket = ticket;
    launch(Installing);
  }
}
void install(bool online, bool busy) {
  if (status == Available) startInstall(online, busy, 0);
}
bool canRetry(bool onUpdate, bool idle) {
  return retryScreen(state(), installTicket != 0, onUpdate, idle);
}
void poll(bool online, bool busy, bool atHome, bool retry) {
  if (!enabled) return;
  if (requested.consume(offer(), millis(), (atHome || retry) && online && !busy)) startInstall(true, false, requestTicket);
  if (status == Restart) {
    static const uint32_t ready = millis();
    if (millis() - ready >= 1400) ESP.restart();
  }
  static uint32_t lastPower = 0;
  if (status == Installing && millis() - lastPower >= 1000) {
    lastPower = millis();
    power = enoughPower(M5.Power.getBatteryLevel(), M5.Power.isCharging());
  }
  if (!requested.version && online && atHome && !busy && !working() && time(nullptr) >= 1704067200 &&
      int32_t(millis() - nextCheck) >= 0) check(true, false);
}
}
#endif
