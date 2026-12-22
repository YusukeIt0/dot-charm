#include <Arduino.h>
#include <atomic>
#include <time.h>
#include "watch_inbox.h"
#include "watch_history.h"
#include "watch_pet.h"
#include "watch_transport.h"

namespace inbox {
namespace {
using namespace charm;
std::atomic<bool> enabled{false};
std::atomic<uint32_t> epoch{0};
struct Envelope { char* data; size_t size; uint32_t network; watchimage::Token image; };
QueueHandle_t incoming;
QueueHandle_t results;

// Use a separate, reusable long poll. Never reserve the voice/Pet connection
// or touch NVS on the network task. POST only after the main loop commits.
bool exchange(esp_http_client_handle_t c, watchnet::Headers& headers, char* ack) {
  const bool confirming = ack[0] != 0;
  const uint32_t network = epoch.load();
  headers = watchnet::Headers{};
  if (esp_http_client_set_method(c, confirming ? HTTP_METHOD_POST : HTTP_METHOD_GET) != ESP_OK ||
      esp_http_client_set_timeout_ms(c, 12000) != ESP_OK) return false;
  if (confirming) {
    if (esp_http_client_set_header(c, "X-Charm-Received", ack) != ESP_OK) return false;
  } else {
    esp_http_client_delete_header(c, "X-Charm-Received");
    esp_http_client_delete_header(c, "Content-Length");
  }
  if (watchnet::openPaired(c, 0, headers) != ESP_OK ||
      (!confirming && esp_http_client_set_timeout_ms(c, 33000) != ESP_OK)) return false;
  const int n = esp_http_client_fetch_headers(c);
  const int code = esp_http_client_get_status_code(c);
  if (code == 204 && n == 0) {
    if (confirming) ack[0] = 0;
    return true;
  }
  if (confirming || code != 200 || n < int(prefixBytes + 2) || n > int(maxDelivery)) return false;
  Envelope m{static_cast<char*>(ps_malloc(n+1)), size_t(n), network, headers.image};
  if (!m.data) return false;
  bool saved = false;
  if (watchnet::readAll(c, reinterpret_cast<uint8_t*>(m.data), n) &&
      xQueueSend(incoming, &m, 0) == pdTRUE) {
    xQueueReceive(results, &saved, portMAX_DELAY);
    if (saved) {
      memcpy(ack, m.data, tokenBytes);
      ack[tokenBytes] = 0;
    }
  }
  memset(m.data, 0, n+1);
  free(m.data);
  return saved;
}

void listen(void*) {
  watchnet::Headers headers;
  esp_http_client_handle_t client = nullptr;
  char ack[tokenBytes+1] = {};
  uint32_t network = 0;
  unsigned retry = 0;
  for (;;) {
    if (!enabled || network != epoch.load()) {
      if (client) esp_http_client_cleanup(client);
      client = nullptr;
      network = epoch.load();
      retry = 0;
      delay(500);
      continue;
    }
    if (!client) client = watchnet::client("/v1/inbox", &headers);
    const bool ok = client && exchange(client, headers, ack);
    if (!ok || headers.closing) {
      if (client) esp_http_client_cleanup(client);
      client = nullptr;
    }
    if (ok) {
      retry = 0;
      delay(100);
    } else {
      if (retry < 6) ++retry;
      delay(1000u << retry);
    }
  }
}
} // namespace

bool poll(bool online, bool pause) {
  static bool wasOnline = false;
  if (wasOnline && !online) ++epoch;
  wasOnline = online;
  enabled = online && !pause && watchpet::paired() && time(nullptr) >= 1704067200;
  if (!incoming) {
    if (!enabled) return false;
    incoming = xQueueCreate(1, sizeof(Envelope));
    results = xQueueCreate(1, sizeof(bool));
    if (!incoming || !results ||
        xTaskCreate(listen, "charm-inbox", 16384, nullptr, 1, nullptr) != pdPASS) {
      if (incoming) vQueueDelete(incoming);
      if (results) vQueueDelete(results);
      incoming = results = nullptr;
    }
    return false;
  }
  Envelope m;
  if (xQueueReceive(incoming, &m, 0) != pdTRUE) return false;
  auto result = enabled && m.network == epoch.load() ?
      device::receiveMessage(m.data, m.size, uint32_t(time(nullptr))) : Admission::Retry;
  const bool saved = result != Admission::Retry;
  if (result == Admission::Stored) watchimage::attach(m.image);
  xQueueSend(results, &saved, portMAX_DELAY);
  return result == Admission::Stored;
}
} // namespace inbox
