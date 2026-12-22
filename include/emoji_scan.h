#pragma once
#include "emoji_cache.h"
#include "history.h"
#include "typeface.h"

namespace emoji {
// Retain offsets only. The journal can compact or evict a partially scanned
// turn between batches, so never hold a pointer across a call to resume().
struct Scan {
  uint32_t complete, active;
  size_t offset;
  bool answer;

  template<class Accept>
  bool consume(const char* text, Accept accept) {
    const char* p = text + offset;
    while (*p) {
      size_t bytes = charm::Typeface::emojiBytes(p);
      if (!bytes) { charm::nextChar(p); continue; }
      Key key = {};
      key.length = bytes;
      memcpy(key.text, p, bytes);
      if (!accept(key)) {
        offset = size_t(p-text);
        return false;
      }
      p += bytes;
    }
    offset = 0;
    return true;
  }

  template<class Accept>
  void resume(const charm::History& h, Accept accept) {
    if (complete == h.latestSequence()) return;
    for (size_t off=0; off<h.bytes();) {
      auto t = h.at(off);
      off += t.bytes();
      if (t.header.sequence <= complete) continue;
      if (active != t.header.sequence) {
        active = t.header.sequence;
        offset = 0;
        answer = false;
      }
      if (!t.header.example || t.header.example == charm::inboxTag) {
        const char* question = t.question + (t.header.example ? charm::prefixBytes : 0);
        if (!answer && !consume(question, accept)) return;
        answer = true;
        if (!consume(t.answer, accept)) return;
      }
      complete = active;
    }
  }
};
} // namespace emoji
