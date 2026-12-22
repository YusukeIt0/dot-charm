#pragma once
#include "emoji_table.h"
#include <stddef.h>

// Longest recognized UTF-8 sequence. Never read beyond the supplied slice
// or the first NUL. Variation selector 15 explicitly requests plain text.
static inline size_t charmEmojiLength(const char *text, size_t available) {
  unsigned state = CHARM_EMOJI_ROOT;
  size_t length = 0;
  for (size_t i = 0; i < available && i <= CHARM_EMOJI_BYTES; ++i) {
    const uint8_t b = (uint8_t)text[i];
    if (!b) break;
    if (i == length && b == 0xef && available - i >= 3 &&
        (uint8_t)text[i+1] == 0xb8 && (uint8_t)text[i+2] == 0x8e) return 0;
    if (!state || i == CHARM_EMOJI_BYTES) break;
    unsigned lo = charmEmojiBounds[state], hi = charmEmojiBounds[state+1];
    const unsigned end = hi;
    while (lo < hi) {
      const unsigned mid = (lo + hi) / 2;
      if ((uint8_t)charmEmojiEdges[mid] < b) lo = mid + 1;
      else hi = mid;
    }
    if (lo == end || (uint8_t)charmEmojiEdges[lo] != b) break;
    const uint32_t edge = charmEmojiEdges[lo];
    if (edge & 256) length = i + 1;
    state = edge >> 9;
  }
  return length;
}
