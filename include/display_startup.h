#pragma once
#include <stdint.h>

namespace charm {

// A cold C152 can take longer to answer than M5GFX's 500 ms probe.
// Leave display power and reset sequencing to M5.begin() in all cases.
template <class Clock, class Probe, class Sleep>
bool waitForDisplayExpander(Clock now, Probe ready, Sleep sleep) {
  constexpr uint32_t timeout = 2000, interval = 5;
  const uint32_t start = now();
  while (uint32_t(now() - start) < timeout) {
    if (ready()) return true;
    const uint32_t elapsed = now() - start;
    if (elapsed >= timeout) break;
    const uint32_t left = timeout - elapsed;
    sleep(left < interval ? left : interval);
  }
  return false;
}

}  // namespace charm
