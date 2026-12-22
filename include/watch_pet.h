#pragma once
#include <stdint.h>

namespace watchpet {
void begin();
bool fetching();
void poll(uint32_t now, bool online, bool pause, bool home);
const uint16_t* pixels();
bool paired();
const uint8_t* identity();
unsigned status();
}
