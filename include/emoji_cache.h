#pragma once
#include "emoji_sequence.h"
#include <algorithm>
#include <cstring>

namespace emoji {
constexpr size_t side = 34, imageBytes = side * side * 3, batchSize = 8;
constexpr size_t first = 0x850000, end = 0x9a0000;
constexpr size_t sector = 4096, slots = (end - first) / sector, capacity = 320;
static_assert(slots == capacity + 16 && !(first % sector), "emoji storage layout");

struct Key {
  uint8_t length;
  char text[CHARM_EMOJI_BYTES];
  bool valid() const {
    return length && length <= sizeof(text) && charmEmojiLength(text, length) == length;
  }
  bool same(const Key& k) const {
    return length == k.length && length <= sizeof(text) && !memcmp(text, k.text, length);
  }
};

struct Batch {
  Key keys[batchSize];
  size_t count;
  static constexpr size_t maxRequest = batchSize * sizeof(Key);
  static constexpr size_t maxReply = batchSize * (sizeof(Key) + 1 + imageBytes);

  bool add(const Key& k) {
    if (count >= batchSize || !k.valid()) return false;
    for (size_t i = 0; i < count; ++i) if (keys[i].same(k)) return false;
    keys[count++] = k;
    return true;
  }
  size_t encode(uint8_t* out) const {
    size_t n = 0;
    for (size_t i = 0; i < count; ++i) {
      const auto& k = keys[i];
      out[n++] = k.length;
      memcpy(out+n, k.text, k.length);
      n += k.length;
    }
    return n;
  }
  // Validate the entire response before making any cell visible or durable.
  bool decode(const uint8_t* data, size_t bytes, const uint8_t** result) const {
    if (!count || bytes > maxReply || count > batchSize) return false;
    size_t at = 0;
    for (size_t i = 0; i < count; ++i) {
      auto& k = keys[i];
      if (!k.valid() || bytes - at < size_t(k.length)+2 || data[at++] != k.length ||
          memcmp(data+at, k.text, k.length)) return false;
      at += k.length;
      uint8_t available = data[at++];
      if (available > 1 || (available && bytes - at < imageBytes)) return false;
      result[i] = available ? data + at : nullptr;
      if (available) at += imageBytes;
    }
    return at == bytes;
  }
};

// Each cell is independently recoverable. An incomplete write, unrecognized
// contents or a different owner's sector is never an erase candidate.
struct Record {
  uint8_t magic[8], owner[32];
  Key key;
  uint8_t pixels[imageBytes];
  uint8_t padding[sector-8-32-sizeof(Key)-imageBytes-32], hash[32];
};
static_assert(sizeof(Record) == sector, "single aligned record");
constexpr uint8_t tag[] = {'D','C','E','M','J','0','1',0};

struct Index {
  enum Kind : uint8_t { Unknown, Free, Saved };
  struct Entry { Key key; Kind kind; bool pinned; };
  Entry entries[slots];
  uint8_t owner[32];
  size_t count, cursor;
  Record scratch;

  template<class Store>
  bool verify(Store& s) {
    uint8_t sum[32];
    return !memcmp(scratch.magic, tag, sizeof(tag)) && !memcmp(scratch.owner, owner, 32) &&
        scratch.key.valid() && s.digest(scratch, sum) && !memcmp(sum, scratch.hash, 32);
  }
  bool blank() const {
    const auto* p = reinterpret_cast<const uint8_t*>(&scratch);
    for (size_t j = 0; j < sector; ++j) if (p[j] != 0xff) return false;
    return true;
  }
  template<class Store>
  bool open(Store& s, const uint8_t* identity) {
    if (!identity) return false;
    memcpy(owner, identity, 32);
    cursor = count = 0;
    for (size_t i = 0; i < slots; ++i) {
      if (!s.read(i, scratch)) return false;
      entries[i] = {};
      if (blank()) entries[i].kind = Free;
      else if (verify(s)) {
        entries[i] = {scratch.key, Saved, false};
        ++count;
        cursor = (i+1) % slots;
      }
    }
    return true;
  }
  int find(const Key& k) const {
    for (size_t i = 0; i < slots; ++i) {
      if (entries[i].kind == Saved && entries[i].key.same(k)) return int(i);
    }
    return -1;
  }
  void unpin() {
    for (auto& e : entries) e.pinned = false;
  }
  void pin(const Key& k) {
    int i = find(k);
    if (i >= 0) entries[i].pinned = true;
  }
  template<class Store>
  const uint8_t* load(Store& s, int i) {
    if (i < 0 || i >= int(slots) || entries[i].kind != Saved || !s.read(i, scratch) ||
        !verify(s) || !scratch.key.same(entries[i].key)) return nullptr;
    return scratch.pixels;
  }
  int candidate() const {
    int evict = -1;
    for (size_t j = 0; j < slots; ++j) {
      size_t i = (j+cursor) % slots;
      const Entry& e = entries[i];
      if (e.kind == Free && count < capacity) return int(i);
      if (e.kind == Saved && !e.pinned && evict < 0) evict = int(i);
    }
    return evict;
  }
  template<class Store>
  bool save(Store& s, const Key& k, const uint8_t* data) {
    if (!data || !k.valid()) return false;
    int hit = find(k);
    if (hit >= 0) return load(s, hit) != nullptr;
    int i = candidate();
    if (i < 0) return false;
    Entry& target = entries[i];
    cursor = (i+1) % slots;
    if (target.kind == Saved) {
      if (!load(s,i)) return false;
      target = {};
      --count;
      if (!s.erase(i)) return false;
    }
    target = {};
    if (!s.read(i,scratch) || !blank()) return false;
    memcpy(scratch.magic, tag, sizeof(tag));
    memcpy(scratch.owner, owner, 32);
    scratch.key = k;
    memcpy(scratch.pixels, data, imageBytes);
    if (!s.digest(scratch, scratch.hash) || !s.write(i,scratch) || !s.read(i,scratch) ||
        !verify(s) || !scratch.key.same(k) || memcmp(data,scratch.pixels,imageBytes)) return false;
    target = {k, Saved, true};
    ++count;
    return true;
  }
};

// Premultiplied RGB565 and an 8-bit alpha plane, interleaved by pixel.
// Use one 34 px source at all text sizes, including the small quote.
template<class Plot>
void paint(const uint8_t* src, int px, uint16_t background, Plot plot) {
  if (!src || px < 1 || px > int(side)) return;
  for (int y = 0; y < px; ++y) for (int x = 0; x < px; ++x) {
    const int u = (2*x+1)*int(side)*128/px-128;
    const int v = (2*y+1)*int(side)*128/px-128;
    int r = 0, g = 0, b = 0, a = 0;
    for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
      const int weight = (i ? u%256 : 256-u%256) * (j ? v%256 : 256-v%256);
      if (!weight) continue;
      const auto* p = src + ((v/256+j)*side + u/256+i)*3;
      const int c = p[0] | (p[1]<<8);
      r += (c>>11) * weight;
      g += ((c>>5)&63) * weight;
      b += (c&31) * weight;
      a += p[2] * weight;
    }
    const int inv = 65536 - (a+127)/255;
    r = std::min(31, (r + (background>>11)*inv + 32768)>>16);
    g = std::min(63, (g + ((background>>5)&63)*inv + 32768)>>16);
    b = std::min(31, (b + (background&31)*inv + 32768)>>16);
    plot(x,y,uint16_t((r<<11) | (g<<5) | b));
  }
}
} // namespace emoji
