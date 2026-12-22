#pragma once
#include <algorithm>
#include <stdint.h>
#include <cstring>
#include "charm_font.h"
#include "emoji_sequence.h"

namespace charm {
// Read a scalar without consuming a following valid character on malformed input.
inline uint32_t nextChar(const char *&p) {
  const uint8_t lead = *p++;
  if (lead < 0x80) return lead;
  if (lead < 0xc2 || lead > 0xf4) return 0xfffd;
  const int n = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
  uint32_t cp = lead & (0x3f >> n);
  for (int i = 0; i < n; ++i) {
    if ((*p & 0xc0) != 0x80) return 0xfffd;
    cp = (cp << 6) | (*p++ & 0x3f);
  }
  if ((n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) ||
      cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return 0xfffd;
  return cp;
}

inline unsigned selector(uint32_t cp) {
  if (cp >= 0xfe00 && cp <= 0xfe0f) return cp - 0xfe00 + 1;
  if (cp >= 0xe0100 && cp <= 0xe01ef) return cp - 0xe0100 + 17;
  return 0;
}

struct Glyph {
  uint8_t width, height;
  int8_t left, top;
  uint8_t advance;
};
static_assert(sizeof(Glyph) == 5, "Unexpected glyph metadata size");

struct Line {
  int left = 0, top = 0, width = 0, height = 0, size = 0;
};

class Typeface {
 public:
  // Returns the number of decoded bytes, or zero on invalid data.
  using Inflate = size_t (*)(uint8_t *, size_t, const uint8_t *, size_t);
  static constexpr unsigned slots = 96, cacheBytes = slots * maxBlock;

  bool begin(const uint8_t *data, size_t size, uint8_t *cache, Inflate decode) {
    if (!data || !cache || !decode || size < fontBytes ||
        memcmp(data, fontId, sizeof(fontId))) return false;
    source = data;
    memory = cache;
    inflate = decode;
    for (auto &s : entries) s.stamp = 0;
    return true;
  }

  unsigned lookup(uint32_t cp, unsigned locale, unsigned variation = 0) const {
    if (variation) {
      unsigned id = find(maps[0], cp | (variation << 21));
      if (id) return id;
    }
    unsigned id = locale < sizeof(maps) / sizeof(maps[0]) - 1 ? find(maps[locale + 1], cp) : 0;
    return id ? id : find(maps[0], cp);
  }

  const uint8_t *load(unsigned id, Glyph &info) {
    if (id >= glyphCount) return nullptr;
    unsigned groupId = id / group;
    unsigned slot = 0;
    for (unsigned i = 0; i < slots; ++i) {
      if (entries[i].stamp && entries[i].block == groupId) { slot = i; break; }
      if (entries[i].stamp < entries[slot].stamp) slot = i;
    }
    Entry &entry = entries[slot];
    uint8_t *raw = memory + slot * maxBlock;
    if (!entry.stamp || entry.block != groupId) {
      entry.stamp = 0;
      uint32_t first = read32(source + fontIndex + 4 * groupId);
      uint32_t end = read32(source + fontIndex + 4 * (groupId + 1));
      if (end <= first || end > fontBytes) return nullptr;
      size_t len = inflate(raw, maxBlock, source + first, end - first);
      if (!len || len > maxBlock) return nullptr;
      size_t pos = 0;
      for (unsigned i = 0; i < group && i + groupId * group < glyphCount; ++i) {
        if (pos + sizeof(Glyph) > len) return nullptr;
        entry.offset[i] = pos;
        pos += sizeof(Glyph) + (raw[pos] * raw[pos + 1] + 3) / 4;
      }
      if (pos != len) return nullptr;
      entry.block = groupId;
    }
    entry.stamp = ++counter;
    const uint8_t *ptr = raw + entry.offset[id % group];
    memcpy(&info, ptr, sizeof(info));
    return ptr + sizeof(info);
  }

  // Used by wrapping, measuring and painting. Emoji occupy one em even
  // while offline, so fetching an image cannot move the scroll position.
  static size_t emojiBytes(const char* p) {
    return charmEmojiLength(p, CHARM_EMOJI_BYTES + 3);
  }
  using EmojiPainter = bool (*)(const char*, size_t, int, int, int, uint16_t);

  Line measure(const char *text, unsigned locale, int size, int limit, bool inlineEmoji = false) {
    int left = 0, top = 0, right = 0, bottom = 0;
    bool empty = true, firstText = true;
    visit(text, locale, inlineEmoji, [&](int x, const Glyph &g, const uint8_t *, const char* emoji, size_t) {
      if (!g.width || !g.height) return;
      int l = x + g.left, t = -g.top;
      left = empty ? l : std::min(left, l);
      right = std::max(right, l + g.width);
      if (!emoji) {
        top = firstText ? t : std::min(top, t);
        bottom = firstText ? t + g.height : std::max(bottom, t + g.height);
        firstText = false;
      }
      empty = false;
    });
    Line line;
    if (limit && right - left > 0)
      size = std::min(size, std::max(16, limit * int(em) / (right - left)));
    line.left = left;
    line.top = top;
    line.size = size;
    line.width = scaled(right - left, size);
    line.height = scaled(bottom - top, size);
    return line;
  }

  // Adjacent keycaps need one baseline, even for letters with descenders.
  static int keyCenterY(Line line, int center) {
    return center + scaled(10, line.size) + scaled(line.top, line.size) + line.height / 2;
  }

  // Place an ink-centered line. Use the same advances for measuring and painting.
  template<class Pixel>
  void paint(const char *text, unsigned locale, Line line, int cx, int cy, Pixel pixel,
             EmojiPainter draw = nullptr, uint16_t background = 0) {
    visit(text, locale, draw != nullptr, [&](int x, Glyph g, const uint8_t *alpha,
                                             const char* emoji, size_t bytes) {
      if (emoji) {
        int left = cx - line.width / 2 + scaled(x - line.left, line.size);
        if (draw(emoji, bytes, left, cy - line.size / 2, line.size, background)) return;
        // Preserve readable keycap digits and symbols offline. Even when
        // only a square is available, the complete sequence keeps one cell.
        const char* base = emoji;
        const unsigned id = lookup(nextChar(base), locale);
        alpha = load(id ? id : lookup(0x25a1, locale), g);
        if (!alpha) return;
        g.left = (int(em) - g.width) / 2;
      }
      if (!g.width || !g.height) return;
      const int x0 = x + g.left - line.left, y0 = -g.top - line.top;
      int dx = scaled(x0, line.size), dy = scaled(y0, line.size);
      int w = std::max(1, emoji ? scaled(g.width, line.size) : scaled(x0 + g.width, line.size) - dx);
      int h = std::max(1, emoji ? scaled(g.height, line.size) : scaled(y0 + g.height, line.size) - dy);
      const int startX = cx - line.width / 2 + dx;
      const int startY = emoji ? cy - h / 2 : cy - line.height / 2 + dy;
      // Interpolate the four coverage levels when rendering another size.
      for (int row = 0; row < h; ++row) {
        int v = std::max(0, (2 * row + 1) * g.height * 8 / h - 8);
        int a = (v >> 4) * g.width, b = std::min((v >> 4) + 1, g.height - 1) * g.width;
        for (int col = 0; col < w; ++col) {
          int u = std::max(0, (2 * col + 1) * g.width * 8 / w - 8);
          int l = u >> 4, r = std::min(l + 1, g.width - 1);
          int f = u & 15, t = v & 15;
          int upper = sample(alpha, a + l) * (16 - f) + sample(alpha, a + r) * f;
          int lower = sample(alpha, b + l) * (16 - f) + sample(alpha, b + r) * f;
          int value = ((upper * (16 - t) + lower * t) * 5 + 128) >> 8;
          if (value) pixel(startX + col, startY + row, value);
        }
      }
    });
  }

 private:
  const uint8_t *source = nullptr;
  uint8_t *memory = nullptr;
  Inflate inflate = nullptr;
  struct Entry { uint32_t stamp; uint16_t block, offset[group]; };
  Entry entries[slots];
  uint32_t counter = 0;

  static int sample(const uint8_t *alpha, int index) {
    return (alpha[index / 4] >> (2 * (index % 4))) & 3;
  }
  static int scaled(int n, int size) { return (n * size + (n < 0 ? -1 : 1) * int(em) / 2) / int(em); }
  static uint32_t read32(const uint8_t *ptr) {
    uint32_t value;
    memcpy(&value, ptr, 4);
    return value;
  }
  unsigned find(FontMap table, uint32_t code) const {
    unsigned lo = 0, hi = table.count;
    while (lo < hi) {
      unsigned mid = (lo + hi) / 2;
      const uint8_t *ptr = source + table.offset + mid * 6;
      uint32_t key = read32(ptr);
      if (code == key) return ptr[4] | (ptr[5] << 8);
      if (code < key) hi = mid;
      else lo = mid + 1;
    }
    return 0;
  }
  template<class Visitor>
  void visit(const char *text, unsigned locale, bool inlineEmoji, Visitor fn) {
    int x = 0;
    while (*text) {
      if (inlineEmoji) {
        const size_t bytes = emojiBytes(text);
        if (bytes) {
          fn(x, Glyph{em, em, 0, 0, em}, nullptr, text, bytes);
          x += em;
          text += bytes;
          continue;
        }
      }
      uint32_t cp = nextChar(text);
      if (selector(cp)) continue;
      const char *ahead = text;
      unsigned variant = *ahead ? selector(nextChar(ahead)) : 0;
      if (variant) text = ahead;
      unsigned id = lookup(cp, locale, variant);
      if (!id) id = lookup(0x25a1, locale);
      Glyph g;
      const uint8_t *alpha = load(id, g);
      if (!alpha) continue;
      fn(x, g, alpha, nullptr, 0);
      x += g.advance;
    }
  }
};
}  // namespace charm
