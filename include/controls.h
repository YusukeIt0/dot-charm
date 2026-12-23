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
  enum Action { None = -1, First = 28, Second, Erase, Back, Eye, Join };
  static constexpr int pitch = 52, controlsY = 350;
  int layout = 0;
  int length = 0;
  int down = None, candidate = None;
  char text[64] = {};
  bool visible = false;
  const char* keys() const {
    switch (layout) {
      case 0: return "abcdefghijklmnopqrstuvwxyz";
      case 1: return "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
      case 2: return "1234567890-_.@!?#$%&*+=/:,";
      default: return "\\|\"'`~^()[]{};<> ";
    }
  }
  const char* modeLabel(int index) const {
    if (index == Second) return layout < 2 ? "123" : "abc";
    const char* next[] = {"ABC", "abc", "#+=", "123"};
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
  static int keyX(int i) { return 233 + (i % 7 - 3) * pitch; }
  static int keyY(int i) { return 131 + i / 7 * pitch; }
  static int controlX(int i) { return 127 + (i - First) * 106; }
  static bool isLetterKey(int key) { return key >= 0 && key < First; }
  static bool isControl(int key) { return key >= First && key <= Erase; }
  int hit(int x, int y) const {
    if (x >= 51 && x < 415 && y >= 105 && y < 313) {
      int i = (y - 105) / pitch * 7 + (x - 51) / pitch;
      return i < int(strlen(keys())) ? i : None;
    }
    if (x >= 74 && x < 392 && y >= 313 && y < 389) return First + (x - 74) / 106;
    if (x >= 139 && x < 327 && y >= 390 && y < 449) return Join;
    if (y >= 43 && y < 104) {
      if (x >= 66 && x < 142) return Back;
      if (x >= 325 && x < 401) return Eye;
    }
    return None;
  }
  void begin(int x, int y) {
    candidate = down = hit(x, y);
    visible = down == Eye;
    // Controls fire once at contact. A loose lift or drag cannot undo the action.
    if (down == First) layout ^= 1;
    if (down == Second) layout = layout < 2 ? 2 : 0;
    if (down == Erase && length) text[--length] = 0;
  }
  void move(int x, int y) {
    if (isControl(down)) return;
    int next = hit(x, y);
    if (isLetterKey(down)) {
      if (isLetterKey(candidate) && isLetterKey(next) &&
          x >= keyX(candidate) - 33 && x <= keyX(candidate) + 33 &&
          y >= keyY(candidate) - 33 && y <= keyY(candidate) + 33) return;
      candidate = isLetterKey(next) ? next : None;
    } else {
      candidate = next == down ? down : None;
    }
    visible = candidate == Eye;
  }
  int release() {
    const int action = candidate;
    cancel();
    if (isLetterKey(action)) {
      if (length < 63) text[length++] = keys()[action];
    } else if (action == Back || (action == Join && length >= 8)) return action;
    return None;
  }
};

struct Alignment {
  int left = 100, right = 366, top = 108, bottom = 358;
  static int targetX(int step) { return step == 0 || step == 3 ? 100 : 366; }
  static int targetY(int step) { return step < 2 ? 108 : 358; }
  int x(int value) const { return 100 + (value - left) * 266 / (right - left); }
  int y(int value) const { return 108 + (value - top) * 250 / (bottom - top); }
  bool valid() const {
    return left >= 15 && left <= 235 && top >= 15 && top <= 255 &&
           right > left + 105 && right < 820 && bottom > top + 100 && bottom < 820;
  }
  bool fit(const int* xs, const int* ys) {
    Alignment trial;
    trial.left = (xs[0] + xs[3]) / 2;
    trial.right = (xs[1] + xs[2]) / 2;
    trial.top = (ys[0] + ys[1]) / 2;
    trial.bottom = (ys[2] + ys[3]) / 2;
    if (!trial.valid()) return false;
    for (int i = 0; i < 4; i++) {
      int dx = trial.x(xs[i]) - targetX(i), dy = trial.y(ys[i]) - targetY(i);
      if (dx * dx + dy * dy > 24 * 24) return false;
    }
    *this = trial;
    return true;
  }
};

inline int pageCount(int count) { return count > 0 ? (count + 2) / 3 : 1; }
inline int pageStep(int current, int count, int delta) {
  const int pages = pageCount(count);
  return (current + pages + delta) % pages;
}
}  // namespace charm
