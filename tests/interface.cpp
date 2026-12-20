#include "interface.h"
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
    ui.tap(220, 340);
    ui.tap(220, 180 + size * 78);
    assert(ui.size == size && ui.screen == Screen::Settings);
  }
  ui.tap(210, 175);
  assert(ui.screen == Screen::WiFi);
  ui.tap(230, 386);
  assert(ui.screen == Screen::Settings);
  ui.home();
  assert(ui.language == 8 && ui.size == 2);
}
