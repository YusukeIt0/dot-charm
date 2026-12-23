#pragma once
#include "voice.h"

namespace voice {

enum class Light { Off, Steady, Pulse };

inline Light lightFor(State state, bool recording, bool newWhileDark = false) {
  if (active(state)) return Light::Pulse;
  return (recording && state == Idle) || newWhileDark ? Light::Steady : Light::Off;
}

struct LightStep {
  bool on;
  uint32_t nextUs;
};

// LED_EN is binary. Use 100 Hz pulses with a three-second brightness
// envelope. Both edges leave time for a 100 kHz I2C read-modify-write.
inline LightStep lightStep(uint64_t elapsedUs) {
  constexpr uint32_t period = 10000, half = 150;
  const uint32_t frame = (elapsedUs / period) % (2 * half);
  const uint32_t position = elapsedUs % period;
  const uint32_t x = frame < half ? half - frame : frame - half;
  // Smoothstep from 12% to 80%. Sample once per frame so its edge is stable.
  const uint32_t width = 1200 + uint64_t(6800) * x * x * (3 * half - 2 * x)
                                      / (half * half * half);
  return position < width ? LightStep{true, width - position}
                          : LightStep{false, period - position};
}

}  // namespace voice
