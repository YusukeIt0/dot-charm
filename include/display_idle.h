#pragma once
#include <stdint.h>

namespace charm {

// Independent of the current screen. In particular, blanking never closes
// a conversation or moves its scroll position.
struct DisplayIdle {
  uint32_t lastInput = 0;
  bool dark = false, notified = false, waitRelease = false;

  static uint32_t timeout(uint8_t choice) {
    constexpr uint32_t durations[] = {30000, 60000, 180000, 0};
    return durations[choice < 4 ? choice : 1];
  }

  void wake(uint32_t now) {
    dark = notified = false;
    waitRelease = true;
    lastInput = now;
  }

  // Returns true only for input that the active screen should handle.
  bool accept(uint32_t now, uint8_t choice, bool red, bool button, bool touch, bool busy) {
    if (dark) {
      if (red || button || busy) wake(now);
      return false;
    }
    if (button || touch || busy || waitRelease) lastInput = now;
    if (waitRelease) {
      waitRelease = button || touch;
      return false;
    }
    const uint32_t limit = timeout(choice);
    if (!busy && !button && (red || (limit && now - lastInput >= limit))) {
      dark = true;
      return false;
    }
    return true;
  }

  void received() { if (dark) notified = true; }
};

template<class Store>
uint8_t loadTimeout(Store& prefs) {
  uint8_t value = prefs.getUChar("autoOff", 1);
  return value < 4 ? value : 1;
}

template<class Store>
bool saveTimeout(Store* prefs, uint8_t& value, uint8_t previous) {
  if (value == previous || (prefs && prefs->putUChar("autoOff", value))) return true;
  value = previous;
  return false;
}

}  // namespace charm
