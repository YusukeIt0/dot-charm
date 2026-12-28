#include "display_idle.h"
#include "interface.h"
#include "voice_light.h"
#include <cassert>
#include <cstring>
#include <initializer_list>

using namespace charm;

struct ButtonChip {
  uint8_t value = 0;
  bool available = true;
  bool readRegister(uint8_t reg, uint8_t* out, size_t size) {
    assert(reg == 0x48 && size == 1);
    if (!available) return false;
    *out = value;
    value &= 1;
    return true;
  }
};

static void redClicks() {
  RedButton button;
  ButtonChip pm;
  pm.value = 0x81;
  assert(!button.poll(pm, 500));
  pm.value = 0;
  assert(!button.poll(pm, 600));  // Release after power-on.
  pm.value = 0x81;
  assert(!button.poll(pm, 900));
  assert(!button.poll(pm, 930));
  pm.value = 0;
  pm.available = false;
  assert(!button.poll(pm, 970) && button.down);
  pm.available = true;
  assert(button.poll(pm, 1000) && !button.down);
  pm.value = 0x80;
  assert(!button.poll(pm, 1030)); // Bounce.
  pm.value = 0x80;
  assert(button.poll(pm, 1200));  // Press and release during a frame.
  assert(!button.poll(pm, 1230));
  pm.value = 1;
  assert(!button.poll(pm, 1900));
  pm.value = 0;
  assert(!button.poll(pm, 2900)); // Long press.
  pm.value = 1;
  assert(!button.poll(pm, 0xfffffff0u));
  pm.value = 0;
  assert(button.poll(pm, 73));
}

struct Preferences {
  int saved = -1, writes = 0;
  bool writable = true;
  uint8_t getUChar(const char* key, uint8_t fallback) {
    assert(!strcmp(key, "autoOff"));
    return saved < 0 ? fallback : saved;
  }
  size_t putUChar(const char* key, uint8_t value) {
    assert(!strcmp(key, "autoOff"));
    ++writes;
    if (!writable) return 0;
    saved = value;
    return 1;
  }
};

static void wakeGreeting() {
  for (uint32_t start : {1000u, UINT32_MAX - 105u}) {
    WakeGreeting g;
    g.update(start, false, true);
    assert(g.pose(3) == 3 && !g.lift(start)); // boot
    g.update(start, true, false); // another screen or busy
    g.update(start + 1, false, true);
    assert(g.pose(4) == 4);
    g.update(start, true, true);
    for (uint32_t elapsed : {0u, 209u, 210u, 419u, 420u, 500u}) {
      g.update(start + elapsed, false, true);
      assert(g.pose(2) == (elapsed < 420 ? 12 : 2));
      assert(g.lift(start + elapsed) == (elapsed < 210 ? 6 : 0));
    }
    g.update(start + 700, true, true);
    assert(g.pose(0) == 12);
    g.update(start + 701, false, false); // off, input or leaving the clock
    g.update(start + 702, false, true);
    assert(g.pose(5) == 5 && !g.lift(start + 702));
  }
}

int main() {
  wakeGreeting();
  redClicks();
  Preferences prefs;
  Interface ui;
  assert(loadTimeout(prefs) == 1 && ui.autoOff == 1 && !prefs.writes);
  for (uint8_t value : {0, 1, 2, 3}) {
    assert(saveTimeout(&prefs, value, loadTimeout(prefs)));
    assert(loadTimeout(prefs) == value);
  }
  assert(prefs.writes == 4);
  prefs.writable = false;
  ui.autoOff = 2;
  assert(!saveTimeout(&prefs, ui.autoOff, 3) && ui.autoOff == 3);
  assert(saveTimeout(&prefs, ui.autoOff, 3) && prefs.writes == 5);
  prefs.saved = 250;
  assert(loadTimeout(prefs) == 1 && prefs.saved == 250);

  for (uint8_t choice : {0, 1, 2}) {
    DisplayIdle d;
    uint32_t now = 0xffffffe0u;
    assert(d.accept(now, choice, false, false, true, false));
    now += choice == 0 ? 30000 : choice == 1 ? 60000 : 180000;
    d.received();
    assert(!d.notified && d.accept(now - 1, choice, false, false, false, false));
    assert(!d.accept(now, choice, false, false, false, false) && d.dark);
    assert(!d.accept(now + 10, choice, false, false, true, false) && d.dark);
  }

  // Yellow, blue, both or red. Holding the wake press cannot open Settings,
  // exit a conversation or start a recording. Only a later press works.
  for (int key : {1, 2, 3, 4}) {
    DisplayIdle d;
    ui.screen = Screen::Conversation;
    ui.vibration = false;
    auto poll = [&](int t, int keys) {
      if (d.accept(t, 3, keys & 4, keys & 3, false, false))
        ui.buttons(t, keys & 1, keys & 2);
    };
    poll(900000, 0);
    assert(!d.dark);
    poll(900100, 4);
    assert(d.dark && !d.notified);
    d.received();
    d.received();
    assert(d.dark && voice::lightFor(voice::Idle, false, d.notified) == voice::Light::Steady);
    poll(901000, key);
    assert(!d.dark && !d.notified);
    poll(902000, key & 3);
    assert(ui.screen == Screen::Conversation && !ui.buttonHeld && !ui.yellowPending);
    poll(903000, 0);
    assert(ui.screen == Screen::Conversation && !ui.vibration);
    poll(904000, 4);
    assert(d.dark && !d.notified);
    poll(905000, 2);
    poll(906000, 0);
    poll(907000, 2);
    poll(907050, 0);
    assert(ui.screen == Screen::Home && !ui.buttonHeld);
  }
  DisplayIdle d;
  assert(d.accept(35000, 0, true, false, false, true) && !d.dark);
  assert(d.accept(64999, 0, false, false, false, false));
  assert(!d.accept(65000, 0, false, false, false, false) && d.dark);
  d.received();
  assert(!d.accept(65001, 0, false, false, false, true));
  assert(!d.dark && !d.notified);
}
