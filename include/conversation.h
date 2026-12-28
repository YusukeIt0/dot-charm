#pragma once
#include "history.h"
#include "history_copy.h"
#include "typeface.h"

namespace charm {
// A rectangular reading area inside the round screen. Keep the header fixed.
constexpr int chatTop = 76, chatBottom = 392, chatHeight = chatBottom - chatTop;

struct Scroll {
  int height = 0, position = 0, lastY = 0;
  float velocity = 0, fraction = 0;
  uint32_t last = 0;
  bool dragging = false;

  int end() const { return std::max(0, height - chatHeight); }
  void layout(int pixels, bool reopen = false, int removed = 0, bool readingImage = false) {
    bool follow = reopen || (!readingImage && position == end());
    height = pixels;
    position = follow ? end() : std::max(0, std::min(position - removed, end()));
    if (reopen) stop();
  }
  void stop() { velocity = fraction = 0; dragging = false; }
  void press(int y, uint32_t now) {
    stop();
    dragging = true;
    lastY = y;
    last = now;
  }
  void move(int y, uint32_t now) {
    if (!dragging || y == lastY) return;
    int dy = lastY - y;
    uint32_t dt = std::max(8u, now - last);
    position = std::max(0, std::min(position + dy, end()));
    velocity = std::max(-2.5f, std::min(2.5f, velocity * 0.35f + 0.65f * dy / dt));
    lastY = y;
    last = now;
  }
  void release(uint32_t now) {
    dragging = false;
    if (now - last > 90) velocity = 0;
    last = now;
  }
  bool tick(uint32_t now) {
    if (dragging || !velocity || now == last) return false;
    auto dt = std::min(64u, now - last);
    last = now;
    fraction += velocity * dt;
    int dy = int(fraction);
    fraction -= dy;
    position = std::max(0, std::min(position + dy, end()));
    velocity *= 1.f / (1.f + dt * 0.006f);
    if ((velocity > -0.025f && velocity < 0.025f) ||
        (position == 0 && velocity < 0) || (position == end() && velocity > 0)) stop();
    return true;
  }
};

struct Bubble {
  const char *text;
  int top, height, width, first, lines;
  bool fromDot, image;
  const char* quote;
  uint32_t sequence;
  bool waiting() const { return text == nullptr; }
};

// Only the brightness changes. Keep the bubble and the scroll layout fixed.
struct ReplyDots {
  static constexpr int width = 96;
  template<class Draw>
  static void paint(uint32_t elapsed, int cx, int cy, Draw draw) {
    constexpr uint8_t shades[] = {250, 160, 105, 105, 146};
    const int phase = (elapsed / 210) % 5;
    for (int i = 0; i < 3; ++i)
      draw(cx + (i - 1) * 20, cy, shades[(phase + 5 - i) % 5]);
  }
};

// Store line offsets in PSRAM. Scrolling only paints the visible lines.
struct Conversation {
  static constexpr int lineBytes = 192, textWidth = 248;
  static constexpr int replyGap = 20;
  Bubble bubbles[2 * (historyBytes / 128)];
  uint16_t offsets[historyBytes];
  int count = 0, rows = 0, pixels = 0, pitch = 0, height = 0;

  bool build(const History& history, Typeface& font, int locale, int size,
             const char* question = nullptr, const char* reply = nullptr,
             uint32_t pendingAfter = UINT32_MAX) {
    count = rows = height = 0;
    pixels = 26 + size * 4;
    pitch = pixels + 6;
    for (size_t i = 0; i < history.bytes();) {
      Turn t = history.at(i);
      // Keep the pending question and dots above subsequently received rows,
      // even if the transcript alone fills the screen.
      if (question && !reply && t.header.sequence > pendingAfter) {
        if (!add(question, font, locale, false) || !add(nullptr, font, locale, true)) return false;
        question = nullptr;
      }
      // Demo records are never user messages. Leave their flash bytes alone.
      if (t.header.example == inboxTag) {
        const char* context = t.question + prefixBytes;
        if (!add(t.answer, font, locale, true, t.header.sequence, *context ? context : nullptr))
          return false;
      } else if (!t.header.example &&
                 (!add(t.question, font, locale, false, t.header.sequence) ||
                  !add(t.answer, font, locale, true, t.header.sequence))) return false;
      i += t.bytes();
    }
    if (question && !add(question, font, locale, false)) return false;
    if ((question || reply) && !add(reply, font, locale, true)) return false;
    return true;
  }

  static constexpr int thumb = 180;
  static constexpr int imageHeight = thumb + 9;
  static constexpr int answerX = 70;

  // Attach by saved sequence, never by caption or by order of arrival.
  template<class Available>
  void placeImages(Available available) {
    int extra = 0;
    for (int i = 0; i < count; ++i) {
      auto& b = bubbles[i];
      b.top += extra;
      if (!b.fromDot || !b.sequence || !available(b.sequence)) continue;
      b.image = true;
      b.width = std::max(b.width, thumb + 42);
      b.height += imageHeight;
      extra += imageHeight;
    }
    height += extra;
  }

  int origin(const Scroll& s) const {
    return chatTop + std::max(0, chatHeight - height) - s.position;
  }

  // Only a new voice answer can move the reader to its start. The question
  // and answer share a sequence, while later inbox messages stand alone.
  void layoutReply(Scroll& s, int removed, bool readingImage) const {
    const bool follow = !readingImage && !s.dragging && s.position == s.end();
    s.layout(height, false, removed, readingImage || s.dragging);
    if (!follow) return;
    s.stop();
    for (int i = count - 1; i > 0; --i) {
      const auto& b = bubbles[i];
      const auto& question = bubbles[i - 1];
      if (!b.fromDot || question.fromDot || b.sequence != question.sequence) continue;
      if (!b.waiting() && b.height + replyGap > chatHeight) s.position = b.top;
      return;
    }
  }

  uint32_t imageAt(const Scroll& s, int x, int y) const {
    if (y < chatTop || y >= chatBottom) return 0;
    const int local = y - origin(s);
    for (int i = 0; i < count; ++i) {
      const Bubble& b = bubbles[i];
      if (b.top > local) break;
      if (b.image && local >= b.top + b.height - imageHeight && local < b.top + b.height &&
          x >= answerX && x < answerX + b.width) return b.sequence;
    }
    return 0;
  }

  void line(const Bubble& b, int i, char (&out)[lineBytes + 1]) const {
    const char* p = b.text + offsets[b.first + i];
    size_t n = i + 1 < b.lines ? size_t(offsets[b.first+i+1] - offsets[b.first+i]) : strlen(p);
    while (n && (p[n-1] == ' ' || p[n-1] == '\n' || p[n-1] == '\r')) --n;
    memcpy(out, p, n);
    out[n] = 0;
  }

 private:
  bool add(const char* text, Typeface& font, int locale, bool fromDot,
           uint32_t sequence = 0, const char* quote = nullptr) {
    if (count >= int(sizeof(bubbles) / sizeof(Bubble))) return false;
    Bubble& b = bubbles[count++];
    // A pending reply has no text or line offsets and never enters history.
    if (!text) {
      b = {nullptr, height, pitch + 20, ReplyDots::width, rows, 0, true, false, nullptr, 0};
      height += b.height + replyGap;
      return true;
    }
    b = {text, height, 0, quote ? 286 : 60, rows, 0, fromDot, false, quote, sequence};
    const char* start = text;
    do {
      if (rows == int(historyBytes)) return false;
      offsets[rows++] = uint16_t(start - text);
      const char *p = start, *space = nullptr;
      int advance = 0;
      while (*p) {
        const char* end = p;
        const size_t emoji = Typeface::emojiBytes(p);
        uint32_t cp = 0;
        int step = em;
        if (emoji) {
          end += emoji;
          // Some inputs attach VS16 even to an emoji-default character.
          // Keep that selector in the original line but out of the image key.
          const char* after = end;
          if (*after && nextChar(after) == 0xfe0f) end = after;
        } else {
          cp = nextChar(end);
          if (cp == '\n') { p = end; break; }
          if (selector(cp)) {
            if (end - start > lineBytes) break;
            p = end;
            continue;
          }
          const char* after = end;
          unsigned variant = *after ? selector(nextChar(after)) : 0;
          if (variant) end = after;
          unsigned id = font.lookup(cp, locale, variant);
          Glyph glyph;
          if (!font.load(id ? id : font.lookup(0x25a1, locale), glyph)) return false;
          step = glyph.advance;
        }
        if (end - start > lineBytes || (advance + step) * pixels > textWidth * int(em)) {
          if (space && !emoji && cp < 128) p = space;
          break;
        }
        advance += step;
        p = end;
        if (cp == ' ') space = p;
      }
      if (*start && start == p) return false;
      b.width = std::max(b.width, (advance * pixels + int(em) - 1) / int(em) + 38);
      ++b.lines;
      start = p;
    } while (*start);
    b.height = b.lines * pitch + 20 + (quote ? 32 : 0);
    height += b.height + (fromDot ? replyGap : 10);
    return true;
  }
};
}  // namespace charm
