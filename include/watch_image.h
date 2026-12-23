#pragma once
#include <cstring>
#include <stdint.h>

namespace watchimage {
struct Token {
  char value[33] = {};
  bool seen = false;

  // Duplicate or malformed headers must not attach an image to the text.
  void header(const char* text) {
    if (!seen && strlen(text) == 32 && strspn(text, "0123456789abcdef") == 32)
      memcpy(value, text, sizeof(value));
    else value[0] = 0;
    seen = true;
  }
};

unsigned begin();
// Call on the display loop immediately after committing a new history row.
void attach(const Token& token);
bool pending(uint32_t sequence);
bool poll(uint32_t now, bool online, bool pause);
const uint16_t* lookup(uint32_t sequence, int& width, int& height);
}
