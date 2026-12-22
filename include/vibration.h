#pragma once
#include <atomic>
#include <stdint.h>

namespace charm {
// The UI owns the request. Only the feedback worker touches the motor.
class Vibration {
  std::atomic<bool> wanted{false};
  int64_t stopAt = 0;

 public:
  // Return true when the sleeping worker needs to wake up.
  bool request(bool on) {
    return wanted.exchange(on) != on;
  }

  // Microseconds to the next edge. Zero lets the worker sleep indefinitely.
  template<class Power>
  uint32_t step(int64_t now, Power& power) {
    if (!stopAt) {
      if (!wanted.load()) return 0;
      stopAt = now + 100000;
      if (!power.setVibration(192)) wanted.store(false);
    }
    if (wanted.load() && now < stopAt) return stopAt - now;
    // A failed I2C write can leave the motor on. Retry only the stop.
    wanted.store(false);
    if (!power.setVibration(0)) {
      stopAt = -1;
      return 50000;
    }
    stopAt = 0;
    return 0;
  }
};
}  // namespace charm
