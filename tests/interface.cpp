#include "interface.h"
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
  ui.press(Source::Button, 10);
  ui.tick(359);
  assert(ui.screen == Screen::Home);
  ui.release(Source::Button, 359);
  assert(ui.screen == Screen::Sample);
  for (Source input : {Source::Button, Source::Touch}) {
    ui.home();
    ui.press(input, 0xfffffff0u);
    ui.tick(334);
    assert(ui.screen == Screen::Level);
    ui.release(input, 335);
    assert(ui.screen == Screen::Home);
    ui.press(input, 0);
    ui.tick(350);
    ui.home();
    ui.release(input, 500);
    assert(ui.screen == Screen::Home);
    ui.press(input, 1);
    ui.tick(30001);
    assert(ui.held == Source::None && ui.screen == Screen::Home);
  }
  ui.press(Source::Touch, 50);
  ui.release(Source::Touch, 75);
  assert(ui.screen == Screen::Home);
  ui.swipeDown();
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
  ui.press(Source::Button, 0);
  ui.tick(350);
  ui.release(Source::Button, 400);
  assert(ui.screen == Screen::WiFi);

  Keyboard board;
  bool coverage[128] = {};
  for (int mode = 0; mode < 4; ++mode) {
    board.clear();
    board.layout = mode;
    for (int index = 0; index < int(strlen(board.keys())); ++index) {
      board.tap(board.keyX(index), board.keyY(index));
      assert(board.text[index] == board.keys()[index]);
      coverage[uint8_t(board.text[index])] = true;
    }
    board.tap(board.keyX(27), board.keyY(27));
    assert(board.length == int(strlen(board.keys())) - 1);
    assert(board.text[board.length] == 0);
  }
  for (int i = 32; i <= 126; ++i) assert(coverage[i]);
  board.clear();
  assert(!board.visible && board.eye(365, 98) && !board.eye(365, 153));
  board.tap(139, 366);
  assert(board.layout == 1);
  board.tap(233, 366);
  assert(board.layout == 2);
  board.tap(139, 366);
  assert(board.layout == 3);
  board.tap(233, 366);
  assert(board.layout == 0);
  for (int i = 0; i < 7; ++i) board.tap(77, 153);
  assert(!board.tap(327, 366));
  board.tap(77, 153);
  assert(board.tap(327, 366));
  for (int i = 0; i < 70; ++i) board.tap(77, 153);
  assert(board.length == 63 && board.text[63] == 0);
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
