#include "interface.h"
#include "standby.h"
#include "controls.h"
#include "zone.h"
#include <cassert>
#include <initializer_list>
using namespace charm;

int main() {
  assert(!validClock(-1, -1, -1));
  assert(!validClock(2000, 0, 0));
  assert(!validClock(2026, -1, 0));
  assert(!validClock(2026, 24, 0));
  assert(!validClock(2026, 12, 60));
  assert(validClock(2026, 0, 0));
  assert(validClock(2026, 23, 59));
  Interface ui;
  assert(ui.size == 1 && ui.screen == Screen::Home);
  assert(batteryWidth(-1) == -1 && batteryWidth(101) == -1);
  assert(batteryWidth(0) == 0 && batteryWidth(1) == 1);
  assert(batteryWidth(50) == 12 && batteryWidth(100) == 24);
  ui.pressButton(10);
  ui.tick(359);
  assert(ui.screen == Screen::Home);
  ui.releaseButton(359);
  assert(ui.screen == Screen::Sample);
  for (Screen screen : {Screen::Home, Screen::Sample}) {
    ui.screen = screen;
    // The old microphone target must not arm the meter.
    ui.tap(233, 394);
    ui.tick(1000);
    assert(!ui.buttonHeld && ui.screen == screen);
    ui.pressButton(0xfffffff0u);
    ui.swipeDown();
    assert(ui.screen == screen);
    ui.tick(334);
    assert(ui.screen == Screen::Level);
    ui.releaseButton(335);
    assert(ui.screen == screen);
    ui.pressButton(0);
    ui.tick(350);
    ui.home();
    ui.releaseButton(500);
    assert(ui.screen == Screen::Home);
    ui.pressButton(1);
    ui.tick(30001);
    assert(!ui.buttonHeld && ui.screen == Screen::Home);
  }
  ui.swipeDown();
  assert(ui.screen == Screen::Settings);
  for (int locale = 0; locale < 9; ++locale) {
    ui.tap(220, 258);
    assert(ui.screen == Screen::Language);
    for (int repeat=0; repeat<3; ++repeat) ui.tap(155, 370);
    for (int step=0; step<locale/3; ++step) ui.tap(300, 370);
    ui.tap(220, 155 + (locale % 3) * 66);
    assert(ui.language == locale && ui.screen == Screen::Settings);
  }
  for (int size=0; size<3; ++size) {
    ui.tap(220, 302);
    ui.tap(220, 180 + size * 78);
    assert(ui.size == size && ui.screen == Screen::Settings);
  }
  ui.tap(210, 175);
  assert(ui.screen == Screen::WiFi);
  ui.tap(230, 386);
  assert(ui.screen == Screen::Settings);
  ui.home();
  assert(ui.language == 8 && ui.size == 2);
  ui.swipeDown();
  ui.tap(233, 366);
  assert(ui.screen == Screen::Clock);
  ui.screen = Screen::Password;
  ui.pressButton(0);
  ui.tick(350);
  ui.releaseButton(400);
  assert(ui.screen == Screen::WiFi);

  Keyboard board;
  bool coverage[128] = {};
  auto tap = [&](int x, int y) { board.begin(x, y); return board.release(); };
  for (int mode = 0; mode < 4; ++mode) {
    board.clear();
    board.layout = mode;
    for (int index = 0; index < int(strlen(board.keys())); ++index) {
      int x = board.keyX(index), y = board.keyY(index);
      for (int dx : {-24, 24}) for (int dy : {-24, 24}) {
        assert(board.hit(x + dx, y + dy) == index);
        assert((x+dx-233)*(x+dx-233) + (y+dy-233)*(y+dy-233) <= 233*233);
      }
      tap(x, y);
      assert(board.text[index] == board.keys()[index]);
      coverage[uint8_t(board.text[index])] = true;
    }
    tap(347, 354);
    assert(board.length == int(strlen(board.keys())) - 1);
    assert(board.text[board.length] == 0);
  }
  for (int i = 32; i <= 126; ++i) assert(coverage[i]);
  board.clear();
  board.begin(361, 84);
  assert(board.visible);
  board.move(233, 152);
  assert(!board.visible && board.release() == Keyboard::None && !board.length);
  // A control fires at touch-down, even when the finger lifts outside its box.
  board.begin(127, 350);
  assert(board.layout == 1);
  board.move(144, 396);
  board.release();
  assert(board.layout == 1);
  board.begin(233, 350);
  assert(board.layout == 2);
  board.move(233, 304);
  board.release();
  assert(board.layout == 2);
  tap(127, 350);
  assert(board.layout == 3);
  tap(233, 350);
  assert(board.layout == 0);
  board.begin(77, 131);
  board.move(106, 131);
  assert(board.candidate == 0 && board.length == 0);
  board.move(129, 131);
  assert(board.candidate == 1 && board.length == 0);
  board.move(129, 287);
  assert(board.candidate == 22);
  board.release();
  assert(board.text[0] == 'w' && board.length == 1);
  board.begin(77, 131);
  board.move(233, 415);
  assert(board.release() == Keyboard::None && board.length == 1);
  board.begin(77, 131);
  board.move(339, 350);
  board.release();
  assert(board.length == 1 && tap(104, 74) == Keyboard::Back);
  for (int i = 0; i < 6; ++i) tap(77, 131);
  assert(tap(233, 415) == Keyboard::None);
  tap(77, 131);
  assert(tap(233, 415) == Keyboard::Join);
  for (int i = 0; i < 70; ++i) tap(77, 131);
  assert(board.length == 63 && board.text[63] == 0);
  board.begin(339, 350);
  assert(board.length == 62 && board.text[62] == 0);
  board.move(233, 350);
  board.release();
  assert(board.length == 62 && board.layout == 0);
  for (int control = Keyboard::First; control <= Keyboard::Erase; ++control)
    for (int x = -49; x <= 49; ++x)
      for (int y = -31; y <= 31; ++y)
        assert(board.hit(Keyboard::controlX(control) + x, Keyboard::controlsY + y) == control);

  Alignment cal;
  int xs[] = {100, 366, 366, 100}, ys[] = {108, 108, 358, 358};
  assert(cal.fit(xs, ys) && cal.y(350) == 350);
  for (int scale : {1, 2}) {
    for (int i = 0; i < 4; ++i) {
      xs[i] = Alignment::targetX(i) * scale + 4;
      ys[i] = Alignment::targetY(i) * scale + 25;
    }
    assert(cal.fit(xs, ys));
    for (int control = Keyboard::First; control <= Keyboard::Erase; ++control) {
      int x = Keyboard::controlX(control) * scale + 4;
      assert(board.hit(cal.x(x), cal.y(350 * scale + 25)) == control);
    }
  }
  xs[0] = xs[1];
  assert(!cal.fit(xs, ys) && cal.y(725) == 350);
  board.clear();
  for (char c : board.text) assert(!c);
  Network test;
  assert(!test.valid());
  test.ssid[0] = 'x';
  assert(test.valid());
  memset(test.password, 'a', 7);
  assert(!test.valid());
  test.password[7] = 'a';
  assert(test.valid());
  test.clear();
  assert(!test.valid() && !test.password[7]);

  assert(pageStep(0, 4, -1) == 1 && pageStep(1, 4, 1) == 0);
  assert(zoneFromName("Unknown/Zone") == -1 && zoneFromName(nullptr) == -1);
  assert(!validEpoch(0) && !validEpoch(INT32_MAX));
  assert(offsetMinutes(zoneFromName("Asia/Bangkok"), 1767225600) == 420);
  assert(offsetMinutes(zoneFromName("Asia/Tokyo"), 1767225600) == 540);
  assert(offsetMinutes(zoneFromName("Asia/Kathmandu"), 1767225600) == 345);
  int london = zoneFromName("Europe/London");
  assert(offsetMinutes(london, 1774745999) == 0);
  assert(offsetMinutes(london, 1774746000) == 60);
  assert(offsetMinutes(london, 1792890000) == 0);
  for (auto& group : regions) {
    assert(group.count);
    for (int i = 0; i < group.count; ++i) {
      int id = cities[group.start + i];
      assert(id >= 0 && id < zoneCount && zoneFromName(zones[id].name) == id);
    }
  }
}
