#include <Arduino.h>
#include "picture_store.h"
#include "picture_codec.h"
#include "charm_font.h"
#include "emoji_cache.h"
#include "watch_history.h"
#include "watch_pet.h"
#include "watch_transport.h"
#include <atomic>
#include <esp_partition.h>
#include <mbedtls/sha256.h>
#include <time.h>

namespace watchimage {
namespace {
Cache cache;
bool busy = false;
std::atomic<bool> done{false};

static_assert(0x10000 + charm::fontBytes <= pictureStart &&
              pictureStart + pictureSlots * pictureBytes == emoji::first, "picture storage bounds");
struct Flash {
  const esp_partition_t* part = nullptr;
  bool locate() {
    part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, esp_partition_subtype_t(0x40), "typeface");
    uint8_t id[sizeof(charm::fontId)];
    return part && part->address == 0x10000 && part->size == emoji::end - part->address &&
        !part->encrypted && esp_partition_read(part, 0, id, sizeof(id)) == ESP_OK &&
        !memcmp(id, charm::fontId, sizeof(id));
  }
  size_t offset(size_t i) const { return pictureStart - part->address + i * pictureBytes; }
  bool read(size_t i, PictureRecord& r) {
    return i < pictureSlots && esp_partition_read(part, offset(i), &r, sizeof(r)) == ESP_OK;
  }
  bool write(size_t i, const PictureRecord& r) {
    return i < pictureSlots && esp_partition_write(part, offset(i), &r, sizeof(r)) == ESP_OK;
  }
  bool erase(size_t i) {
    return i < pictureSlots && esp_partition_erase_range(part, offset(i), pictureBytes) == ESP_OK;
  }
  bool digest(const void* data, size_t n, uint8_t* hash) {
    return mbedtls_sha256_ret(static_cast<const uint8_t*>(data), n, hash, 0) == 0;
  }
} flash;

struct Storage {
  PictureStore store;
  uint8_t jpeg[sizeof(PictureRecord::pixels)];
  size_t length;
};
Storage* storage = nullptr;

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
  if (storage && received)
    storage->length = compressPicture(*received, storage->jpeg, sizeof(storage->jpeg));
  done = true;
  vTaskDelete(nullptr);
}
} // namespace

unsigned begin() {
  const auto* h = device::history();
  if (!h || !watchpet::paired() || !flash.locate()) return 0;
  void* memory = ps_malloc(sizeof(Storage));
  if (!memory) return 0;
  storage = new (memory) Storage{};
  if (!storage->store.open(flash, watchpet::identity(), *h, cache, expandPicture)) {
    storage->~Storage();
    free(storage);
    storage = nullptr;
  }
  return cache.count();
}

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
  if (busy && done && !pause) {
    const bool finished = cache.finish(sent, now, status, std::move(received));
    changed |= finished;
    if (storage && storage->length) {
      if (h && finished && status == 200 && cache.find(sent.sequence)) {
        bool saved = storage->store.save(flash, *h, sent.sequence, storage->jpeg, storage->length);
        if (Serial) Serial.printf("charm: picture_saved=%u\n", unsigned(saved));
      }
      charm::clearBytes(storage->jpeg, sizeof(storage->jpeg));
      storage->length = 0;
    }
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
