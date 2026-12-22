#pragma once
#include <stdint.h>
#include <stddef.h>

namespace emoji {
void begin();
const uint8_t* lookup(const char* text, size_t bytes);
bool poll(uint32_t now, bool online, bool paused);
}
