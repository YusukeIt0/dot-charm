#include "watch_pet.h"
#include "wireless.h"
#include <Arduino.h>
#include "watch_transport.h"
#include <esp_partition.h>
#include <esp_system.h>
#include <esp_tls.h>
#include <mbedtls/sha256.h>
#include <time.h>

namespace watchpet {
namespace {
constexpr size_t bytes = 13 * 192 * 208 * 2;
constexpr size_t slotSize = 0x100000;
constexpr uint32_t format = 0x31544550;
using wireless::Credentials;
#ifdef CHARM_WIRELESS
const Credentials& charm_pair = wireless::profile.credentials;
#else
extern "C" const Credentials charm_pair;
#endif
static_assert(sizeof(Credentials) == 2816, "USB slot layout");

struct Header {
  uint32_t magic, generation;
  uint8_t owner[32], hash[32];
};
static_assert(bytes + sizeof(Header) <= slotSize, "cache slot size");
struct Result {
  uint32_t install, started, remaining;
  Header header;
  uint8_t* data;
  int slot;
  unsigned state;
};
const esp_partition_t* store;
QueueHandle_t replies;
Result current = {0, 0, 0, {}, nullptr, -1, 0};
#ifdef CHARM_WIRELESS
// One fetch at a time. Rotate only after complete, authenticated headers.
// A reboot also invalidates commands still in transit.
uint64_t ticket;
#endif
bool busy = false, wasOnline = false;
uint32_t nextCheck = 0;
unsigned failures = 0, lastStatus = 0;
uint8_t owner[32];

bool hash(const uint8_t* data, size_t length, uint8_t* out) {
  return mbedtls_sha256_ret(data, length, out, 0) == 0;
}
bool readPixels(int slot, const Header& h, uint8_t* out) {
  uint8_t sum[32];
  return esp_partition_read(store, slot * slotSize + sizeof(Header), out, bytes) == ESP_OK &&
         hash(out, bytes, sum) && memcmp(sum, h.hash, sizeof(sum)) == 0;
}

// Never erase the current copy. Write the new header only after verifying flash.
bool commit(Result& r) {
  size_t start = r.slot * slotSize;
  if (esp_partition_erase_range(store, start, slotSize) != ESP_OK) return false;
  for (size_t off = 0; off < bytes; off += 4096) {
    const size_t n = bytes - off < 4096 ? bytes - off : 4096;
    if (esp_partition_write(store, start + sizeof(Header) + off, r.data + off, n) != ESP_OK) return false;
    if (off % 32768 == 0) delay(1);
  }
  Header check = {};
  return readPixels(r.slot, r.header, r.data) &&
         esp_partition_write(store, start, &r.header, sizeof(Header)) == ESP_OK &&
         esp_partition_read(store, start, &check, sizeof(check)) == ESP_OK &&
         !memcmp(&check, &r.header, sizeof(check));
}

void fetch(void*) {
  Result r = {0, millis(), 0, {}, nullptr, current.slot == 0 ? 1 : 0, 1};
  int code = 0;
  watchnet::Headers response;
  auto c = watchnet::client("/v1/pet", &response);
#ifdef CHARM_WIRELESS
  char version[16], offered[16], token[24];
  while (!ticket) esp_fill_random(&ticket, sizeof(ticket));
  snprintf(token, sizeof(token), "%llu", static_cast<unsigned long long>(ticket));
  snprintf(version, sizeof(version), "%u", unsigned(wireless::build));
  snprintf(offered, sizeof(offered), "%u", unsigned(wireless::offer()));
  if (c) {
    esp_http_client_set_header(c, "X-Charm-Build", version);
    esp_http_client_set_header(c, "X-Charm-Offer", offered);
    esp_http_client_set_header(c, "X-Charm-Ticket", token);
  }
#endif
  bool received = false;
  if (c) {
    if (current.data) {
      char etag[67] = {34};
      for (int i = 0; i < 32; ++i) snprintf(etag + 1 + 2*i, 3, "%02x", current.header.hash[i]);
      etag[65] = 34;
      esp_http_client_set_header(c, "If-None-Match", etag);
    }
    if (esp_http_client_open(c, 0) == ESP_OK) {
      response.phase = "response";
      int length = esp_http_client_fetch_headers(c);
      if (length >= 0) code = esp_http_client_get_status_code(c);
      if (code == 200 || code == 204 || code == 304) {
        r.install = response.install;
        r.remaining = response.remaining;
      }
      if (code == 304 && current.data) r.state = 3;
      if (code == 200 && length == int(32 + bytes)) {
        uint8_t sum[32];
        r.data = static_cast<uint8_t*>(ps_malloc(bytes));
        received = r.data && watchnet::readAll(c, r.header.hash, 32) && watchnet::readAll(c, r.data, bytes) &&
                   hash(r.data, bytes, sum) && !memcmp(sum, r.header.hash, 32);
      }
    }
    esp_http_client_cleanup(c);
  }
  if (received || code == 204 || (code == 304 && current.data)) response.phase = "done";
  response.report("pet", r.started, code);
  if (received) {
    r.header.magic = format;
    r.header.generation = current.header.generation + 1;
    memcpy(r.header.owner, owner, sizeof(owner));
    if (current.data && !memcmp(current.header.hash, r.header.hash, 32)) r.state = 3;
    else r.state = commit(r) ? 2 : 4;
  }
  if (r.state != 2) { free(r.data); r.data = nullptr; }
  xQueueOverwrite(replies, &r);
  vTaskDelete(nullptr);
}
}

bool fetching() { return busy; }
bool paired() { return replies != nullptr; }
unsigned status() { return lastStatus; }
const uint16_t* pixels() { return reinterpret_cast<const uint16_t*>(current.data); }

void begin() {
  if (!charm_pair.host[0] || charm_pair.host[255] || charm_pair.root[1023] ||
      charm_pair.certificate[1023] || charm_pair.key[511] ||
      !hash(reinterpret_cast<const uint8_t*>(charm_pair.certificate), 1024, owner)) return;
  store = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, esp_partition_subtype_t(0x42), "pet");
  if (!store || store->size != 2 * slotSize || store->address != 0xe00000) return;
  replies = xQueueCreate(1, sizeof(Result));
  if (!replies) return;
  for (int i = 0; i < 2; i++) {
    Header h = {};
    if (esp_partition_read(store, i * slotSize, &h, sizeof(h)) != ESP_OK ||
        h.magic != format || memcmp(h.owner, owner, 32) || h.generation <= current.header.generation) continue;
    auto* p = static_cast<uint8_t*>(ps_malloc(bytes));
    if (p && readPixels(i, h, p)) {
      free(current.data);
      current = {0, 0, 0, h, p, i, 0};
    } else free(p);
  }
}
void poll(uint32_t now, bool online, bool pause) {
  if (!replies) return;
  Result r;
  if (busy && xQueueReceive(replies, &r, 0) == pdTRUE) {
    lastStatus = r.state;
    if (r.data) { free(current.data); current = r; }
    busy = false;
#ifdef CHARM_WIRELESS
    if (r.install) {
      ticket = 0;
      const uint32_t elapsed = millis() - r.started;
      if (elapsed < r.remaining) wireless::remote(r.install, r.remaining - elapsed);
    }
#endif
    if (r.state == 2 || r.state == 3) failures = 0;
    else if (failures < 5) failures++;
    nextCheck = now + (r.state == 3 ? 300000u : r.state == 2 ? 1500u : (2000u << failures));
  }
#ifdef CHARM_WIRELESS
  // Announce a new offer once, then keep the normal idle cadence.
  static wireless::Announce notice;
  if (notice.changed(wireless::offer())) nextCheck = now;
#endif
  if (online && !wasOnline) { nextCheck = now; failures = 0; }
  wasOnline = online;
  if (pause || busy || !online || int32_t(now - nextCheck) < 0 || time(nullptr) < 1704067200) return;
  busy = xTaskCreate(fetch, "charm-pet", 16384, nullptr, 1, nullptr) == pdPASS;
  if (!busy) nextCheck = now + 10000;
}
}

namespace watchnet {
void Headers::report(const char* operation, uint32_t start, int status) const {
  if (Serial) Serial.printf("charm: net=%s phase=%s status=%d elapsed_ms=%lu\n",
                            operation, phase, status, static_cast<unsigned long>(millis() - start));
}

esp_http_client_handle_t client(const char* path, Headers* response) {
  using namespace watchpet;
  if (!paired()) return nullptr;
  esp_http_client_config_t cfg = {};
  if (response) {
    cfg.user_data = response;
    cfg.event_handler = [](esp_http_client_event_t* e) -> esp_err_t {
      auto& headers = *static_cast<Headers*>(e->user_data);
      if (e->event_id == HTTP_EVENT_ON_CONNECTED) headers.phase = "headers";
      if (e->event_id == HTTP_EVENT_ERROR && e->data) {
        int detail = 0, flags = 0;
        const auto error = esp_tls_get_and_clear_last_error(
            static_cast<esp_tls_error_handle_t>(e->data), &detail, &flags);
        if (flags || error == ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED ||
            error == ESP_ERR_MBEDTLS_X509_CRT_PARSE_FAILED) headers.phase = "tls";
      }
      if (e->event_id != HTTP_EVENT_ON_HEADER || !e->header_key || !e->header_value) return ESP_OK;
#ifdef CHARM_WIRELESS
      if (!strcasecmp(e->header_key, "X-Charm-Install"))
        headers.install = strtoul(e->header_value, nullptr, 10);
      if (!strcasecmp(e->header_key, "X-Charm-Remaining-Ms"))
        headers.remaining = strtoul(e->header_value, nullptr, 10);
#endif
      if (!strcasecmp(e->header_key, "X-Charm-Audio") && !strcmp(e->header_value, "rice16-v1"))
        headers.compact = true;
      return ESP_OK;
    };
  }
  cfg.host = charm_pair.host;
  cfg.path = path;
  cfg.port = 443;
  cfg.transport_type = HTTP_TRANSPORT_OVER_SSL;
  cfg.cert_pem = charm_pair.root;
  cfg.client_cert_pem = charm_pair.certificate;
  cfg.client_key_pem = charm_pair.key;
  cfg.disable_auto_redirect = true;
  cfg.timeout_ms = 12000;
  cfg.buffer_size = 4096;
  return esp_http_client_init(&cfg);
}
bool readAll(esp_http_client_handle_t c, uint8_t* out, size_t n) {
  uint32_t start = millis();
  while (n && millis() - start < 90000) {
    int count = esp_http_client_read(c, reinterpret_cast<char*>(out), n > 4096 ? 4096 : n);
    if (count <= 0) return false;
    n -= count;
    out += count;
  }
  return !n;
}
}  // namespace watchnet
