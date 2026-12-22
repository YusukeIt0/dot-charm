#pragma once
#include "voice_light.h"

namespace feedback {
void begin();
void setLight(voice::Light mode);
void vibration(bool on);
}
