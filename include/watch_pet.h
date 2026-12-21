#pragma once
#include <stdint.h>

namespace watchpet {
void begin();
void poll(uint32_t now, bool online);
const uint16_t* pixels();
bool paired();
unsigned status();
}
