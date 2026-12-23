#pragma once
#include <atomic>
#include <stdint.h>

namespace charm {
// The UI owns the request. Only the feedback worker touches the motor.
class Vibration {
  std::atomic<bool> wanted{false};
  enum class Phase { Idle, First, Gap, Second, Stopping };
  Phase phase = Phase::Idle;
  int64_t nextAt = 0;

 public:
  // Return true when the sleeping worker needs to wake up.
  bool request(bool on) {
    return wanted.exchange(on) != on;
  }

  // Microseconds to the next edge. Zero lets the worker sleep indefinitely.
  template<class Power>
  uint32_t step(int64_t now, Power& power) {
    constexpr uint32_t buzzUs = 180000, gapUs = 150000;
    const bool active = wanted.load();
    if (active && now < nextAt) return nextAt - now;

    if (phase == Phase::Idle || phase == Phase::Gap) {
      if (!active) {
        phase = Phase::Idle;
        nextAt = 0;
        return 0;
      }
      if (power.setVibration(224)) {
        phase = phase == Phase::Idle ? Phase::First : Phase::Second;
        nextAt = now + buzzUs;
        return buzzUs;
      }
    }
    // A failed I2C write can leave the motor on. Retry only the stop.
    nextAt = 0;
    if (!power.setVibration(0)) {
      wanted.store(false);
      phase = Phase::Stopping;
      return 50000;
    }
    if (active && phase == Phase::First) {
      phase = Phase::Gap;
      nextAt = now + gapUs;
      return gapUs;
    }
    phase = Phase::Idle;
    wanted.store(false);
    return 0;
  }
};
}  // namespace charm
