#pragma once
#include <stdint.h>

namespace charm {

// The C152 does not route a PM1 IRQ output. BTN_STATUS is independent
// of those transient IRQs. Bit 0 is the level, bit 7 remembers a press
// shorter than a sample interval (including a display transfer).
struct RedButton {
  uint32_t sampled = 0, started = 0, released = 0;
  bool armed = false, down = false;

  template<class PM>
  bool poll(PM& pm, uint32_t now) {
    if (now - sampled < 24) return false;
    sampled = now;
    uint8_t status = 0;
    if (!pm.readRegister(0x48, &status, 1)) return false;
    const bool pressed = status & 1;
    if (!armed) {
      // Ignore the boot press, including a button still held at startup.
      armed = !pressed;
      released = now;
      return false;
    }
    if (pressed) {
      if (!down) started = now;
      down = true;
      return false;
    }
    if (!down && !(status & 0x80)) return false;
    const bool click = (!down || now - started < 800) && now - released >= 100;
    down = false;
    released = now;
    return click;
  }
};

// Two normal clock frames. The small lift also works with a static face.
struct WakeGreeting {
  static constexpr uint32_t step = 210;
  uint32_t started = 0;
  bool active = false;

  void update(uint32_t now, bool woke, bool eligible) {
    if (woke) started = now;
    active = eligible && (woke || active) && now - started < 2 * step;
  }
  int pose(int idle) const { return active ? 12 : idle; }
  int lift(uint32_t now) const { return active && now - started < step ? 6 : 0; }
};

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
