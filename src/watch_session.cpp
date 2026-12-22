#include <Arduino.h>
#include "watch_transport.h"

namespace watchnet {
namespace {
Slot slot;
Session shared;
std::atomic<uint32_t> network{0};

void close(Session& s) {
  if (s.handle) esp_http_client_cleanup(s.handle);
  s.handle = nullptr;
}
void retire(void*) {
  close(shared);
  slot.release();
  vTaskDelete(nullptr);
}
}

void networkChanged() {
  ++network;
  forgetRoute();
}

// Run transport teardown off the display loop. Keep ownership through cleanup.
void expire() {
  if (!slot.claim()) return;
  if (shared.handle && !shared.idle.valid(millis(), network.load()) &&
      xTaskCreate(retire, "charm-close", 6144, nullptr, 1, nullptr) == pdPASS) return;
  slot.release();
}

Session& acquire(Session& local, const char* path, bool tryReuse) {
  auto& s = slot.claim() ? shared : local;
  const uint32_t current = network.load();
  s.reused = s.handle && tryReuse && s.idle.valid(millis(), current) &&
             esp_http_client_set_url(s.handle, path) == ESP_OK &&
             esp_http_client_set_timeout_ms(s.handle, 1200) == ESP_OK;
  if (!s.reused) close(s);
  s.headers = Headers{};
  s.idle.network = current;
  if (!s.handle) s.handle = client(path, &s.headers);
  return s;
}

void finish(Session& s, bool keep) {
  if (&s != &shared) {
    close(s);
    return;
  }
  if (s.handle && keep && !s.headers.closing && s.idle.network == network.load()) {
    // Never carry a Pet validator, an installation ticket, or a previous
    // turn's framing into the next voice HEAD.
    for (const auto* name : {"If-None-Match", "X-Charm-Build", "X-Charm-Offer",
                             "X-Charm-Ticket", "X-Charm-State", "X-Charm-Wait",
                             "Content-Type", "Content-Length", "Transfer-Encoding", "Trailer"})
      esp_http_client_delete_header(s.handle, name);
    s.idle.since = millis();
  } else {
    close(s);
  }
  slot.release();
}
}  // namespace watchnet
