#include <Arduino.h>
#include "image_cache.h"
#include "watch_history.h"
#include "watch_pet.h"
#include "watch_transport.h"
#include <atomic>
#include <time.h>

namespace watchimage {
namespace {
Cache cache;
bool busy = false;
std::atomic<bool> done{false};

// Only one transfer may allocate a fifth frame. The worker owns its copy
// until done, and never touches history or the frames being drawn.
Request sent;
Picture received;
int status;

int receive(esp_http_client_handle_t c, watchnet::Headers& headers) {
  const uint32_t start = millis();
  if (esp_http_client_set_method(c, HTTP_METHOD_GET) != ESP_OK ||
      esp_http_client_set_header(c, "X-Charm-Image", sent.token.value) != ESP_OK ||
      esp_http_client_set_timeout_ms(c, 5000) != ESP_OK ||
      watchnet::openPaired(c, 0, headers, 5000) != ESP_OK) return 0;
  const int64_t length = esp_http_client_fetch_headers(c);
  if (length < 0) return 0;
  const int code = esp_http_client_get_status_code(c);
  if (code != 200) return code;
  if (esp_http_client_is_chunked_response(c)) return 0;
  auto read = [&](uint8_t* out, size_t n) {
    while (n && millis() - start < 15000) {
      int count = esp_http_client_read(c, reinterpret_cast<char*>(out), n > 4096 ? 4096 : n);
      if (count <= 0) return false;
      out += count;
      n -= count;
    }
    return !n;
  };
  received = decode(length, read, ps_malloc);
  return received ? 200 : 0;
}

void fetch(void*) {
  watchnet::Headers headers;
  auto c = watchnet::client("/v1/image", &headers);
  status = c ? receive(c, headers) : 0;
  if (c) esp_http_client_cleanup(c);
  done = true;
  vTaskDelete(nullptr);
}
} // namespace

void attach(const Token& token) {
  if (!token.value[0] || !watchpet::paired()) return;
  const auto* h = device::history();
  if (h) cache.add(h->latestSequence(), token, millis());
}

bool pending(uint32_t sequence) {
  return cache.pending(sequence);
}

const uint16_t* lookup(uint32_t sequence, int& width, int& height) {
  const auto* frame = cache.find(sequence);
  if (!frame) return nullptr;
  width = frame->width;
  height = frame->height;
  return frame->pixels;
}

bool poll(uint32_t now, bool online, bool pause) {
  if (!busy && cache.empty()) return false;
  // Pairing is fixed for this boot. No network is needed for cached pixels.
  const auto* h = watchpet::paired() ? device::history() : nullptr;
  uint32_t first = h && h->bytes() ? h->at(0).header.sequence : 0;
  bool changed = cache.prune(first, now);
  if (busy && done) {
    changed |= cache.finish(sent, now, status, std::move(received));
    sent = Request{};
    busy = false;
    done = false;
  }
  if (busy || !online || pause || !first) return changed;
  const auto* next = cache.next(now);
  if (!next || time(nullptr) < 1704067200) return changed;
  sent = *next;
  busy = xTaskCreate(fetch, "charm-image", 16384, nullptr, 1, nullptr) == pdPASS;
  if (!busy) changed |= cache.finish(sent, now, 0, {});
  return changed;
}
} // namespace watchimage
