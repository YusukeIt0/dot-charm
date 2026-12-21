#include "watch_pet.h"
#include <Arduino.h>
#include "watch_transport.h"
#include <esp_partition.h>
#include <mbedtls/sha256.h>
#include <time.h>

namespace watchpet {
namespace {
constexpr size_t bytes = 13 * 192 * 208 * 2;
constexpr size_t slotSize = 0x100000;
constexpr uint32_t format = 0x31544550;
struct Credentials {
  char host[256], root[1024], certificate[1024], key[512];
};
extern "C" const Credentials charm_pair;
static_assert(sizeof(Credentials) == 2816, "USB slot layout");

struct Header {
  uint32_t magic, generation;
  uint8_t owner[32], hash[32];
};
static_assert(bytes + sizeof(Header) <= slotSize, "cache slot size");
struct Result {
  Header header;
  uint8_t* data;
  int slot;
  unsigned state;
};
const esp_partition_t* store;
QueueHandle_t replies;
Result current = {{}, nullptr, -1, 0};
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
  Result r = {{}, nullptr, current.slot == 0 ? 1 : 0, 1};
  auto c = watchnet::client("/v1/pet");
  bool received = false;
  if (c) {
    if (current.data) {
      char etag[67] = {34};
      for (int i = 0; i < 32; ++i) snprintf(etag + 1 + 2*i, 3, "%02x", current.header.hash[i]);
      etag[65] = 34;
      esp_http_client_set_header(c, "If-None-Match", etag);
    }
    if (esp_http_client_open(c, 0) == ESP_OK) {
      int length = esp_http_client_fetch_headers(c);
      int code = esp_http_client_get_status_code(c);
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
      current = {h, p, i, 0};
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
    if (r.state == 2 || r.state == 3) failures = 0;
    else if (failures < 5) failures++;
    nextCheck = now + (r.state == 3 ? 300000u : r.state == 2 ? 1500u : (2000u << failures));
  }
  if (online && !wasOnline) { nextCheck = now; failures = 0; }
  wasOnline = online;
  if (pause || busy || !online || int32_t(now - nextCheck) < 0 || time(nullptr) < 1704067200) return;
  busy = xTaskCreate(fetch, "charm-pet", 16384, nullptr, 1, nullptr) == pdPASS;
  if (!busy) nextCheck = now + 10000;
}
}

namespace watchnet {
esp_http_client_handle_t client(const char* path) {
  using namespace watchpet;
  if (!paired()) return nullptr;
  esp_http_client_config_t cfg = {};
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
