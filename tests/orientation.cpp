#include "orientation.h"
#include "conversation.h"
#include <cassert>
#include <initializer_list>

using namespace charm;

void motion() {
  Orientation o;
  uint32_t now = 0xffffff00u - 1500;
  auto sample = [&](float x, float y, float z) {
    now += 100;
    assert(o.due(now, Screen::Home, false, false));
    return o.sample(x, y, z);
  };
  // C152 measurements in sensor coordinates. Do not treat Y as screen up.
  for (int i = 0; i < 15; ++i) assert(!sample(0, -1, 0));
  for (int i = 0; i < 3; ++i) assert(!sample(1.01f, -.12f, -.09f));
  assert(!o.inverted && sample(1.02f, -.12f, -.01f) && o.inverted);  // millis wrap
  for (int i = 0; i < 30; ++i) assert(!sample(0, 0.10f, 0.99f));  // flat
  for (int i = 0; i < 30; ++i) assert(!sample(0, 1, 0));          // on edge
  for (int i = 0; i < 15; ++i) assert(!sample(-.32f, 0, .95f));    // nearly flat
  for (int i = 0; i < 15; ++i) assert(!sample(-.58f, .72f, .38f)); // sideways
  for (int i = 0; i < 30; ++i) assert(!sample(-1.5f, 0, 0));       // jolts
  for (int i = 0; i < 30; ++i) assert(!sample(-.95f, i % 2 ? .3f : -.3f, 0));
  assert(o.inverted && !sample(0, 0, 0));

  for (int lock = 0; lock < 4; ++lock) {
    for (int i = 0; i < 3; ++i) assert(!sample(-1, 0, 0));
    Screen s = lock == 2 ? Screen::Level : lock == 3 ? Screen::Calibrate : Screen::Home;
    assert(!o.due(now + 5, s, lock == 0, lock == 1));
  }
  assert(!sample(-1, 0, 0));
  now += 1100;
  assert(!sample(-1, 0, 0)); // a missing second cannot complete a turn
  assert(!sample(0, 0, 0));
  for (int i = 0; i < 3; ++i) assert(!sample(-.81f, -.03f, .55f));
  assert(o.inverted && sample(-.83f, -.01f, .53f) && !o.inverted);
  // A slight lift in either direction works without standing it on edge.
  for (float x : {.45f, -.45f}) {
    for (int i = 0; i < 3; ++i) assert(!sample(x, .05f, .89f));
    assert(sample(x, .05f, .89f) && o.elapsed(now) == 300);
  }
  assert(!o.inverted);
  for (int i = 0; i < 3; ++i) {
    now += 155;
    assert(o.due(now, Screen::Settings, false, false));
    assert(!o.sample(1, 0, 0));  // elapsed time alone is insufficient
  }
}

void touch(int extent, bool flipped, int scale) {
  Orientation o;
  o.inverted = flipped;
  auto panel = [&](int logical) { return flipped ? extent - 1 - logical : logical; };
  // Model an offset digitizer. The stored correction must stay in the same
  // physical coordinate system whether calibrated upright or upside down.
  int xs[4], ys[4];
  for (int i = 0; i < 4; ++i) {
    const auto dot = o.target(i, extent, extent);
    xs[i] = panel(dot.x) * scale + 13;
    ys[i] = panel(dot.y) * scale + 9;
  }
  Alignment a;
  assert(a.fit(xs, ys));
  assert(a.left == 100*scale + 13 && a.right == 366*scale + 13);
  assert(a.top == 108*scale + 9 && a.bottom == 358*scale + 9);
  auto tap = [&](int x, int y) {
    return o.touch(a, panel(x)*scale + 13, panel(y)*scale + 9, extent, extent);
  };
  Keyboard keyboard;
  for (int y = 0; y < extent; ++y) {
    for (int x = 0; x < extent; ++x) {
      auto p = tap(x, y);
      assert(p.x == x && p.y == y);
      assert(keyboard.hit(p.x, p.y) == keyboard.hit(x, y));
    }
  }
  auto check = [&](int x, int y, int key) {
    auto p = tap(x, y);
    assert(keyboard.hit(p.x, p.y) == key);
  };
  for (int layout = 0; layout < 4; ++layout) {
    keyboard.layout = layout;
    for (int i = 0; keyboard.keys()[i]; ++i)
      for (int dx : {-23, 0, 23}) for (int dy : {-23, 0, 23})
        check(Keyboard::keyX(i) + dx, Keyboard::keyY(i) + dy, i);
  }
  for (int i = Keyboard::First; i <= Keyboard::Erase; ++i)
    for (int dx : {-48, 0, 48}) for (int dy : {-30, 0, 30})
      check(Keyboard::controlX(i) + dx, Keyboard::controlsY + dy, i);
  check(103, 74, Keyboard::Back);
  check(361, 74, Keyboard::Eye);
  check(233, 415, Keyboard::Join);
  Interface ui;
  ui.screen = Screen::Settings;
  PanelTouch gesture;
  for (int page = 0; page < 2; ++page) {
    auto from = tap(page ? 115 : 335, 293);
    auto to = tap(page ? 335 : 115, 288);
    gesture.begin(ui.screen, from.x, from.y);
    auto action = gesture.release(ui.screen, to.x, to.y);
    assert(action == (page ? PanelTouch::Previous : PanelTouch::Next));
    ui.turnPage(action == PanelTouch::Next ? 1 : -1);
    assert(ui.settingsPage == 1 - page && ui.screen == Screen::Settings && ui.vibration);
    assert(gesture.release(ui.screen, to.x, to.y) == PanelTouch::None);
  }
  for (int page = 0; page < 2; ++page) {
    for (int row = 0; row < SettingsMenu::count(page); ++row) {
      auto p = tap(233, SettingsMenu::rowY(row));
      const bool toggle = page == 1 && row == 2;
      assert(!ui.navigateOnPress(p.x, p.y));
      ui.tap(p.x, p.y);
      assert(ui.screen == SettingsMenu::target(page, row) && ui.vibration == !toggle);
      if (ui.screen == Screen::Display) {
        p = tap(233, 277);
        ui.tap(p.x, p.y);
        assert(ui.screen == Screen::AutoOff);
        p = tap(233, 344);
        assert(!ui.navigateOnPress(p.x, p.y));
        ui.tap(p.x, p.y);
        assert(ui.autoOff == 3 && ui.screen == Screen::Display);
      }
      if (ui.screen == Screen::Language || ui.screen == Screen::Display) {
        p = tap(233, ui.screen == Screen::Display ? SettingsMenu::displayBackY : Interface::settingsBackY);
        assert(ui.navigateOnPress(p.x, p.y) == (ui.screen == Screen::Display));
        assert(!ui.navigateOnPress(233, 172));
        ui.tap(p.x, p.y);
        assert(ui.screen == Screen::Settings && ui.settingsPage == page);
      }
      ui.screen = Screen::Settings;
    }
    auto arrow = tap(page ? 160 : 306, SettingsMenu::pagerY);
    assert(!ui.navigateOnPress(arrow.x, arrow.y));
    ui.tap(arrow.x, arrow.y);
    assert(ui.settingsPage == 1 - page);
  }
  for (Screen s : {Screen::Clock, Screen::Forget, Screen::WiFi, Screen::Connection,
                   Screen::EditDate, Screen::EditTime, Screen::CityMenu}) {
    ui.screen = s;
    assert(ui.navigateOnPress(233, 405) == (s != Screen::WiFi));
    for (int y : {125, 180, 288, 338}) assert(!ui.navigateOnPress(233, y));
  }
  ui.screen = Screen::Password;
  assert(!ui.navigateOnPress(233, 415));
  Scroll scroll;
  scroll.layout(900, true);
  scroll.press(tap(200, 130).y, 20);
  scroll.move(tap(200, 220).y, 60);
  assert(scroll.position == scroll.end() - 90);
}

int main() {
  motion();
  for (int extent : {466, 468})
    for (bool flipped : {false, true})
      for (int scale : {1, 2}) touch(extent, flipped, scale);
}
