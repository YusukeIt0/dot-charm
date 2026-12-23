#pragma once
#include <algorithm>
#include <cstring>
#include <stdint.h>
#include "inbox.h"

namespace charm {
// One NVS blob per exchange. The key orders turns independently of the RTC.
// Keep space for page headers, garbage collection and a new turn before prune.
constexpr size_t historyBytes = 192 * 1024;
constexpr size_t historyBudget = historyBytes * 4 / 5;
constexpr size_t maxTurnBytes = 24 * 1024;

struct TurnHeader {
  uint32_t version, sequence, utc, example, questionBytes, answerBytes;
};
static_assert(sizeof(TurnHeader) == 24, "Review history format");

struct Turn {
  TurnHeader header;
  const char *question, *answer;
  size_t bytes() const { return sizeof(header) + header.questionBytes + header.answerBytes; }
};

class History {
  // This object lives in PSRAM. Keys are scratch space for unordered NVS reads.
  uint8_t data[historyBytes];
  uint32_t keys[historyBytes / 128];
  size_t used = 0, charge = 0;
  uint32_t latest = 0;
  bool ready = false;

  static size_t cost(size_t n) {
    // 32-byte slots, blob index, chunk headers and a possible split across pages.
    return ((n + 31) / 32 + 3 + n / 3968) * 32;
  }

  bool valid(size_t n, uint32_t key) const {
    if (n < sizeof(TurnHeader) + 2 || n > maxTurnBytes) return false;
    TurnHeader h;
    memcpy(&h, data + used, sizeof(h));
    if (h.version != 1 || !key || h.sequence != key ||
        !h.questionBytes || !h.answerBytes || h.questionBytes > n - sizeof(h) ||
        h.answerBytes != n - sizeof(h) - h.questionBytes) return false;
    const uint8_t* q = data + used + sizeof(h);
    const uint8_t* a = q + h.questionBytes;
    if (h.example == inboxTag && (!messageKey(reinterpret_cast<const char*>(q), h.questionBytes - 1) ||
        h.answerBytes < 2 || h.answerBytes > voice::maxAnswer + 1)) return false;
    return memchr(q, 0, h.questionBytes) == a - 1 &&
           memchr(a, 0, h.answerBytes) == a + h.answerBytes - 1;
  }

  template<class Store>
  bool trim(Store& store) {
    size_t drop = 0;
    while (charge > historyBudget) {
      Turn oldest = at(drop);
      if (!store.erase(oldest.header.sequence)) {
        ready = false;
        return false;
      }
      charge -= cost(oldest.bytes());
      drop += oldest.bytes();
    }
    if (drop) {
      used -= drop;
      memmove(data, data + drop, used);
      memset(data + used, 0, drop);
    }
    return true;
  }

 public:
  bool available() const { return ready; }
  size_t bytes() const { return ready ? used : 0; }
  Turn at(size_t offset) const {
    Turn t;
    memcpy(&t.header, data + offset, sizeof(t.header));
    t.question = reinterpret_cast<const char*>(data + offset + sizeof(t.header));
    t.answer = t.question + t.header.questionBytes;
    return t;
  }

  uint32_t latestSequence() const { return ready ? latest : 0; }

  // Use the exact journal bytes, including the timestamp and inbox identifiers,
  // to bind a picture to its original row without copying the conversation.
  const uint8_t* record(uint32_t sequence, size_t& length) const {
    for (size_t offset = 0; offset < bytes();) {
      const auto turn = at(offset);
      if (turn.header.sequence == sequence) {
        length = turn.bytes();
        return data + offset;
      }
      offset += turn.bytes();
    }
    return nullptr;
  }

  // The journal itself is the source of unread messages. A power cut after
  // committing a row needs no additional write to restore its indicator.
  uint32_t newestUnread(uint32_t readThrough) const {
    uint32_t result = 0;
    for (size_t i = 0; i < bytes();) {
      const auto t = at(i);
      if (t.header.example == inboxTag && t.header.sequence > readThrough)
        result = t.header.sequence;
      i += t.bytes();
    }
    return result;
  }

  template<class Store>
  bool restore(Store& store) {
    ready = false;
    used = charge = latest = 0;
    size_t count = 0;
    if (!store.list(keys, sizeof(keys) / sizeof(keys[0]), count)) return false;
    std::sort(keys, keys + count);
    for (size_t i = 0; i < count; ++i) {
      size_t n = std::min(maxTurnBytes, sizeof(data) - used);
      if (keys[i] <= latest || !store.read(keys[i], data + used, n) ||
          n > sizeof(data) - used || !valid(n, keys[i])) return false;
      used += n;
      charge += cost(n);
      latest = keys[i];
    }
    // A reset between the committed append and eviction can leave one extra turn.
    ready = true;
    return trim(store);
  }

  template<class Store>
  Admission receive(Store& store, char* data, size_t size, uint32_t utc) {
    const char* answer = unpackDelivery(data, size);
    if (!ready || !answer) return Admission::Retry;
    for (size_t off = 0; off < used;) {
      Turn t = at(off);
      if (t.header.example == inboxTag && !memcmp(t.question, data, tokenBytes))
        return !strcmp(t.question, data) && !strcmp(t.answer, answer) ?
               Admission::Duplicate : Admission::Retry;
      off += t.bytes();
    }
    return append(store, data, answer, utc, inboxTag) ? Admission::Stored : Admission::Retry;
  }

  template<class Store>
  bool append(Store& store, const char* question, const char* answer,
              uint32_t utc, uint32_t example = 0) {
    if (!ready || !question || !answer || latest == UINT32_MAX) return false;
    size_t q = strlen(question) + 1, a = strlen(answer) + 1;
    if (q > maxTurnBytes || a > maxTurnBytes) return false;
    size_t n = sizeof(TurnHeader) + q + a;
    if (n > maxTurnBytes || n > sizeof(data) - used) return false;
    TurnHeader h{1, latest + 1, utc, example, uint32_t(q), uint32_t(a)};
    uint8_t* out = data + used;
    memcpy(out, &h, sizeof(h));
    memcpy(out + sizeof(h), question, q);
    memcpy(out + sizeof(h) + q, answer, a);
    if (!store.write(h.sequence, out, n)) {
      memset(out, 0, n);
      return false;
    }
    latest = h.sequence;
    used += n;
    charge += cost(n);
    return trim(store);
  }
};
}  // namespace charm
