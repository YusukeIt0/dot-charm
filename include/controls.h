#pragma once
#include <stdint.h>
#include <cstring>

namespace charm {
inline void clearBytes(void* buf, size_t count) {
  volatile unsigned char* bytes = static_cast<volatile unsigned char*>(buf);
  while (count--) *bytes++ = 0;
}

struct Network {
  char ssid[33] = {};
  char password[64] = {};
  bool valid() const {
    return ssid[0] && !ssid[32] && !password[63] &&
           (!password[0] || strlen(password) >= 8);
  }
  void clear() { clearBytes(this, sizeof(*this)); }
};

struct Keyboard {
  enum Action { None = -1, First = 15, Second, Third, Erase, Back, Eye, Join };
  static constexpr int pitchX = 76, pitchY = 68;
  int layout = 0;
  int length = 0;
  int down = None, candidate = None;
  char text[64] = {};
  bool visible = false;
  const char* keys() const {
    switch (layout) {
      case 0: return "abcdefghijklmno";
      case 1: return "pqrstuvwxyz-_.@";
      case 2: return "ABCDEFGHIJKLMNO";
      case 3: return "PQRSTUVWXYZ-_.@";
      case 4: return "1234567890-_.@!";
      case 5: return "?#$%&*+=/:,\\|\"'";
      default: return "`~^()[]{};<> ";
    }
  }
  const char* modeLabel(int index) const {
    if (index == Third) return layout < 4 ? "123" : "abc";
    if (index == First) {
      if (layout < 4) return layout < 2 ? "ABC" : "abc";
      return layout == 4 ? "#+=" : "123";
    }
    const char* next[] = {"p-z", "a-o", "P-Z", "A-O", "[]", "[]", "#+="};
    return next[layout];
  }
  void cancel() {
    down = candidate = None;
    visible = false;
  }
  void clear() {
    clearBytes(text, sizeof(text));
    length = layout = 0;
    cancel();
  }
  static int keyX(int i) { return 233 + (i % 5 - 2) * pitchX; }
  static int keyY(int i) { return 152 + i / 5 * pitchY; }
  static int controlX(int i) { return 119 + (i - First) * pitchX; }
  static bool isLetterKey(int key) { return key >= 0 && key < First; }
  int hit(int x, int y) const {
    if (x >= 43 && x < 423 && y >= 118 && y < 322) {
      int i = (y - 118) / pitchY * 5 + (x - 43) / pitchX;
      return i < int(strlen(keys())) ? i : None;
    }
    if (x >= 81 && x < 385 && y >= 325 && y < 383) return First + (x - 81) / pitchX;
    if (x >= 139 && x < 327 && y >= 390 && y < 449) return Join;
    if (y >= 54 && y < 113) {
      if (x >= 66 && x < 142) return Back;
      if (x >= 325 && x < 401) return Eye;
    }
    return None;
  }
  void begin(int x, int y) {
    candidate = down = hit(x, y);
    visible = down == Eye;
  }
  void move(int x, int y) {
    int next = hit(x, y);
    if (isLetterKey(down)) {
      // Keep the highlighted key on small shifts during lift-off.
      if (isLetterKey(candidate) && isLetterKey(next) &&
          x >= keyX(candidate) - 45 && x <= keyX(candidate) + 45 &&
          y >= keyY(candidate) - 41 && y <= keyY(candidate) + 41) return;
      candidate = isLetterKey(next) ? next : None;
    } else {
      // Sliding from a character into a control cannot submit or delete.
      candidate = next == down ? down : None;
    }
    visible = candidate == Eye;
  }
  int release() {
    const int action = candidate;
    cancel();
    if (isLetterKey(action)) {
      if (length < 63) text[length++] = keys()[action];
    } else if (action == Erase) {
      if (length) text[--length] = 0;
    } else if (action == First) {
      layout = layout < 4 ? (layout ^ 2) : (layout == 4 ? 5 : 4);
    } else if (action == Second) {
      layout = layout < 4 ? (layout ^ 1) : (layout == 6 ? 5 : 6);
    } else if (action == Third) {
      layout = layout < 4 ? 4 : 0;
    } else if (action == Back || (action == Join && length >= 8)) return action;
    return None;
  }
};

inline int pageCount(int count) { return count ? (count + 2) / 3 : 1; }
inline int pageStep(int current, int count, int delta) {
  const int pages = pageCount(count);
  return (current + pages + delta) % pages;
}
}  // namespace charm
