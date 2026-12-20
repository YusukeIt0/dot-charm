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
  int layout = 0;
  int length = 0;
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
  void clear() {
    clearBytes(text, sizeof(text));
    length = layout = 0;
    visible = false;
  }
  static bool eye(int x, int y) {
    return x >= 333 && x <= 405 && y >= 77 && y <= 126;
  }
  static int keyX(int index) { return 233 + (index % 7 - 3) * 52; }
  static int keyY(int index) { return 153 + index / 7 * 52; }
  bool tap(int x, int y) {
    if (x >= 51 && x < 415 && y >= 127 && y < 335) {
      int index = (y - 127) / 52 * 7 + (x - 51) / 52;
      if (index == 27) {
        if (length) text[--length] = 0;
      } else if (length < 63 && index < int(strlen(keys()))) {
        text[length++] = keys()[index];
      }
    } else if (y >= 340 && y <= 393 && x >= 93 && x <= 373) {
      if (x < 185) layout ^= 1;
      else if (x < 280) layout = layout < 2 ? 2 : 0;
      else return length >= 8;
    }
    return false;
  }
};

inline int pageCount(int count) { return count ? (count + 2) / 3 : 1; }
inline int pageStep(int current, int count, int delta) {
  const int pages = pageCount(count);
  return (current + pages + delta) % pages;
}
}  // namespace charm
