#include "watch_emoji.h"
#include "emoji_cache.h"
#include "typeface.h"
#include "watch_history.h"
#include "watch_pet.h"
#include <Arduino.h>
#include "watch_transport.h"
#include <esp_partition.h>
#include <mbedtls/sha256.h>
#include <new>
#include <time.h>

namespace emoji {
namespace {
static_assert(0x10000 + charm::fontBytes <= first, "font overlaps the emoji cache");
struct Flash {
  const esp_partition_t* part;
  bool locate() {
    part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, esp_partition_subtype_t(0x40), "typeface");
    uint8_t id[sizeof(charm::fontId)];
    return part && part->address == 0x10000 && part->size == end - part->address &&
        !part->encrypted && esp_partition_read(part, 0, id, sizeof(id)) == ESP_OK &&
        !memcmp(id, charm::fontId, sizeof(id));
  }
  size_t offset(size_t i) const { return first - part->address + i*sector; }
  bool read(size_t i, Record& r) {
    return i < slots && esp_partition_read(part, offset(i), &r, sector) == ESP_OK;
  }
  bool write(size_t i, const Record& r) {
    return i < slots && esp_partition_write(part, offset(i), &r, sector) == ESP_OK;
  }
  bool erase(size_t i) {
    return i < slots && esp_partition_erase_range(part, offset(i), sector) == ESP_OK;
  }
  bool digest(const Record& r, uint8_t* sum) {
    return mbedtls_sha256_ret(reinterpret_cast<const uint8_t*>(&r), offsetof(Record, hash), sum, 0) == 0;
  }
};

struct Cell {
  Key key;
  uint8_t pixels[imageBytes];
};

struct Transfer {
  Batch request;
  uint8_t bytes[Batch::maxReply];
  const uint8_t* cells[batchSize];
  int status;

  int receive(esp_http_client_handle_t c, watchnet::Headers& headers) {
    uint8_t body[Batch::maxRequest];
    int size = request.encode(body);
    const uint32_t start = millis();
    if (esp_http_client_set_method(c, HTTP_METHOD_POST) != ESP_OK ||
        esp_http_client_set_header(c, "Content-Type", "application/octet-stream") != ESP_OK ||
        esp_http_client_set_timeout_ms(c, 5000) != ESP_OK ||
        watchnet::openPaired(c, size, headers, 5000) != ESP_OK ||
        esp_http_client_write(c, reinterpret_cast<const char*>(body), size) != size) return 0;
    const int64_t length = esp_http_client_fetch_headers(c);
    int code = esp_http_client_get_status_code(c);
    if (code == 404) return 404;
    if (code != 200 || length <= 0 || length > int64_t(sizeof(bytes)) ||
        esp_http_client_is_chunked_response(c)) return 0;
    int at = 0;
    while (at < length && millis()-start < 12000) {
      int n = esp_http_client_read(c, reinterpret_cast<char*>(bytes+at), length-at);
      if (n <= 0) return 0;
      at += n;
    }
    return at == length && request.decode(bytes, at, cells) ? 200 : 0;
  }
};

// Only the main loop accesses flash, history and visible cells. The transport
// owns a separate client and a copy of the keys until it signals completion.
struct State {
  Flash flash;
  Index index;
  bool writable;
  Cell hot[40];
  size_t cursor;
  Key negative[64];
  size_t rejected;
  Batch pending;
  Transfer transfer;
  QueueHandle_t ready;
  uint32_t next, sequence;
  unsigned failures;
  bool busy, wasOnline, unsupported, stale;

  const uint8_t* remember(const Key& key, const uint8_t* bytes) {
    auto& cell = hot[cursor++ % 40];
    cell.key = key;
    memcpy(cell.pixels, bytes, imageBytes);
    return cell.pixels;
  }
  const uint8_t* find(const Key& key, bool visible) {
    for (auto& cell : hot) if (cell.key.same(key)) return cell.pixels;
    const int i = writable ? index.find(key) : -1;
    if (i >= 0) {
      if (!visible) return nullptr;
      auto* data = index.load(flash, i);
      if (data) return remember(key, data);
    }
    if (unsupported || pending.count == batchSize) return nullptr;
    for (const auto& k : negative) if (k.same(key)) return nullptr;
    if (busy) for (size_t j=0; j<transfer.request.count; ++j)
      if (transfer.request.keys[j].same(key)) return nullptr;
    pending.add(key);
    return nullptr;
  }
  void scan(const char* text, bool protect) {
    while (*text) {
      size_t length = charm::Typeface::emojiBytes(text);
      if (!length) { charm::nextChar(text); continue; }
      Key key = {};
      key.length = length;
      memcpy(key.text,text,length);
      if (protect) index.pin(key);
      else find(key, false);
      text += length;
    }
  }
  void history(const charm::History& h, bool protect) {
    if (protect) index.unpin();
    for (size_t off = 0; off < h.bytes();) {
      auto t = h.at(off);
      if (protect || t.header.sequence > sequence) {
        if (t.header.example == charm::inboxTag) scan(t.question+charm::prefixBytes, protect);
        else if (!t.header.example) scan(t.question, protect);
        if (!t.header.example || t.header.example == charm::inboxTag) scan(t.answer, protect);
      }
      off += t.bytes();
    }
    if (!protect) sequence = h.latestSequence();
  }
  bool finish(uint32_t now, const charm::History& h) {
    busy = false;
    auto& req = transfer.request;
    if (transfer.status == 404 && !stale) {
      unsupported = true;
      pending.count = 0;
    } else if (transfer.status != 200 || stale) {
      if (++failures <= 3) {
        for (size_t i=0; i<req.count; ++i) pending.add(req.keys[i]);
        next = now + (1000u << failures);
      } else {
        // Stop a failing session. A network reconnect clears the backoff.
        next = now + 60000;
        failures = 0;
      }
    } else {
      failures = 0;
      next = now + 250;
      // Do not reclaim a slot belonging to any retained turn.
      if (writable) {
        size_t free = 0;
        for (auto& e : index.entries) if (e.kind == Index::Free) ++free;
        if (free < req.count || index.count + req.count > capacity) history(h,true);
      }
      for (size_t i=0; i<req.count; ++i) {
        const Key& k = req.keys[i];
        const auto* cell = transfer.cells[i];
        if (cell) {
          remember(k, cell);
          if (writable && h.available()) index.save(flash, k, cell);
        } else negative[rejected++ % 64] = k;
      }
    }
    memset(&transfer, 0, sizeof(transfer));
    return true;
  }
};
State* state;

void fetch(void*) {
  auto& t = state->transfer;
  watchnet::Headers headers;
  auto c = watchnet::client("/v1/emoji", &headers);
  t.status = c ? t.receive(c, headers) : 0;
  if (c) esp_http_client_cleanup(c);
  uint8_t done = 1;
  xQueueSend(state->ready, &done, portMAX_DELAY);
  vTaskDelete(nullptr);
}
} // namespace

void begin() {
  auto owner = watchpet::identity();
  if (!owner || state) return;
  void* mem = ps_malloc(sizeof(State));
  if (!mem) return;
  auto* s = new (mem) State{};
  s->ready = xQueueCreate(1,sizeof(uint8_t));
  if (!s->ready) { free(s); return; }
  s->writable = s->flash.locate() && s->index.open(s->flash,owner);
  if (device::history()) s->sequence = device::history()->latestSequence();
  state = s;
}

const uint8_t* lookup(const char* text, size_t bytes) {
  if (!state || !bytes || bytes > CHARM_EMOJI_BYTES) return nullptr;
  Key key = {};
  key.length = bytes;
  memcpy(key.text,text,bytes);
  return state->find(key,true);
}

bool poll(uint32_t now, bool online, bool paused) {
  auto h = device::history();
  if (!state || !h || !h->available()) return false;
  auto& s = *state;
  if (s.wasOnline != online) {
    s.wasOnline = online;
    s.unsupported = false;
    s.next = now;
    s.failures = 0;
    if (s.busy) s.stale = true;
  }
  if (paused) return false;
  uint8_t done;
  if (s.busy && xQueueReceive(s.ready, &done, 0) == pdTRUE) return s.finish(now,*h);
  if (s.sequence != h->latestSequence()) s.history(*h,false);
  if (!online || s.busy || s.unsupported || !s.pending.count ||
      int32_t(now-s.next) < 0 || time(nullptr) < 1704067200) return false;
  s.transfer.request = s.pending;
  s.stale = false;
  if (xTaskCreate(fetch, "charm-emoji", 16384, nullptr, 1, nullptr) == pdPASS) {
    s.busy = true;
    s.pending.count = 0;
  } else s.next = now + 30000;
  return false;
}
} // namespace emoji
