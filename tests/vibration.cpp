#include "interface.h"
#include "vibration.h"
#include <cassert>
#include <cstring>
#include <vector>

struct Motor {
  std::vector<uint8_t> levels;
  bool failStart = false, failStop = false;
  bool setVibration(uint8_t level) {
    levels.push_back(level);
    return !(level ? failStart : failStop);
  }
};

struct Preferences {
  bool saved = false, value = false, full = false;
  bool getBool(const char* name, bool fallback) {
    assert(!strcmp(name, "vibration"));
    return saved ? value : fallback;
  }
  bool putBool(const char* name, bool on) {
    assert(!strcmp(name, "vibration"));
    if (full) return false;
    saved = true;
    value = on;
    return true;
  }
};

int main() {
  Preferences prefs;
  charm::Interface ui;
  ui.loadVibration(prefs);
  assert(ui.vibration && !prefs.saved);
  ui.screen = charm::Screen::Settings;
  ui.tap(306, 354);
  ui.tap(348, 293);
  assert(!ui.vibration && ui.saveVibration(&prefs, true));
  charm::Interface reboot;
  reboot.loadVibration(prefs);
  assert(!reboot.vibration);
  prefs.full = true;
  ui.tap(120, 293);
  assert(!ui.saveVibration(&prefs, false) && !ui.vibration);
  prefs.full = false;
  ui.tap(120, 293);
  assert(ui.saveVibration(&prefs, false) && ui.vibration);
  reboot.loadVibration(prefs);
  assert(reboot.vibration);

  charm::Vibration pulse;
  Motor motor;
  assert(!pulse.request(false));
  assert(pulse.step(0, motor) == 0 && motor.levels.empty());
  assert(pulse.request(true));
  assert(pulse.step(1, motor) == 100000);
  assert(!pulse.request(true));
  assert(pulse.step(100000, motor) == 1 && motor.levels.size() == 1);
  assert(pulse.step(100001, motor) == 0);
  assert(pulse.step(200000, motor) == 0);
  assert((motor.levels == std::vector<uint8_t>{192, 0}));

  // Pressing blue or switching off cancels even a pending start.
  assert(pulse.request(true) && pulse.request(false));
  assert(!pulse.step(300000, motor) && motor.levels.size() == 2);
  assert(pulse.request(true));
  assert(pulse.step(400000, motor) == 100000);
  assert(pulse.request(false));
  assert(!pulse.step(410000, motor) && motor.levels.back() == 0);

  // Lost I2C acknowledgements must never cause another start.
  motor.levels.clear();
  motor.failStart = motor.failStop = true;
  assert(pulse.request(true));
  assert(pulse.step(500000, motor) == 50000);
  assert(pulse.step(550000, motor) == 50000);
  motor.failStop = false;
  assert(!pulse.step(600000, motor));
  assert((motor.levels == std::vector<uint8_t>{192, 0, 0, 0}));
}
