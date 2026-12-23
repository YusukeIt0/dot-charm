#include "interface.h"
#include "standby.h"
#include "controls.h"
#include "zone.h"
#include <cassert>
#include <initializer_list>
using namespace charm;

static void paging() {
  PanelTouch finger;
  Interface ui;
  ui.screen = Screen::Settings;
  auto drag = [&](int x, int y) {
    finger.begin(ui.screen, 233, 159);
    return finger.release(ui.screen, x, y);
  };
  assert(drag(228, 164) == PanelTouch::Tap);
  assert(drag(200, 158) == PanelTouch::None);
  assert(drag(160, 235) == PanelTouch::None);
  assert(drag(232, 305) == PanelTouch::None);
  assert(drag(177, 151) == PanelTouch::Next);
  assert(drag(300, 175) == PanelTouch::Previous);
  finger.begin(ui.screen, 348, 293);
  finger.move(143, 293);
  assert(finger.release(ui.screen, 348, 293) == PanelTouch::None);
  finger.begin(ui.screen, 233, 159);
  assert(finger.release(Screen::Language, 233, 159) == PanelTouch::None);
  ui.turnPage(-1);
  assert(ui.settingsPage == 0);
  ui.turnPage(1);
  ui.turnPage(1);
  assert(ui.settingsPage == 1);
  ui.screen = Screen::Language;
  for (int i = 0; i < 4; ++i) ui.turnPage(1);
  assert(ui.page == 2 && ui.language == 0);
  for (int i = 0; i < 4; ++i) ui.turnPage(-1);
  assert(ui.page == 0 && ui.language == 0);
  for (Screen screen : {Screen::WiFi, Screen::Region, Screen::Cities}) {
    ui.screen = screen;
    assert(!ui.navigateOnPress(233, 395));
    for (int count : {-2, -1, 0, 1, 3}) {
      ui.turnPage(1, count);
      assert(ui.listPage == 0 && pageCount(count) == 1);
    }
    ui.turnPage(-1, 7);
    assert(ui.listPage == 2);
    ui.turnPage(1, 7);
    assert(ui.listPage == 0);
  }
  for (Screen screen : {Screen::Conversation, Screen::Password, Screen::Clock, Screen::Size,
                        Screen::Display, Screen::AutoOff}) {
    ui.screen = screen;
    ui.turnPage(1, 7);
    assert(ui.listPage == 0 && ui.page == 0 && ui.settingsPage == 1);
  }
}

static void displayMenu() {
  Interface ui;
  assert(ui.autoOff == 1);
  ui.screen = Screen::Settings;
  ui.tap(233, 226);
  assert(ui.screen == Screen::Display);
  for (int y : {133, 175, 233, 248, 306, 383}) {
    ui.tap(233, y);
    assert(ui.screen == Screen::Display);
  }
  for (int option = 0; option < 4; ++option) {
    ui.tap(233, 277);
    assert(ui.screen == Screen::AutoOff);
    const int y = 149 + option * 65;
    assert(!ui.navigateOnPress(233, y));
    ui.tap(233, y + 31);
    ui.tap(63, y);
    ui.tap(402, y);
    assert(ui.screen == Screen::AutoOff && ui.autoOff == (option ? option - 1 : 1));
    ui.tap(233, y);
    assert(ui.screen == Screen::Display && ui.autoOff == option);
    ui.tap(233, 277);
    ui.tap(233, 409);
    assert(ui.screen == Screen::Display && ui.autoOff == option);
    assert(ui.size == 1 && ui.language == 0 && ui.vibration);
  }
  ui.tap(233, 409);
  assert(ui.screen == Screen::Settings && ui.settingsPage == 0);
}

int main() {
  paging();
  displayMenu();
  assert(!validClock(-1, -1, -1));
  assert(!validClock(2000, 0, 0));
  assert(!validClock(2026, -1, 0));
  assert(!validClock(2026, 24, 0));
  assert(!validClock(2026, 12, 60));
  assert(validClock(2026, 0, 0));
  assert(validClock(2026, 23, 59));
  Interface ui;
  assert(ui.size == 1 && ui.screen == Screen::Home);
  assert(ui.vibration && ui.settingsPage == 0);
  assert(batteryWidth(-1) == -1 && batteryWidth(101) == -1);
  assert(batteryWidth(0) == 0 && batteryWidth(1) == 1);
  assert(batteryWidth(50) == 12 && batteryWidth(100) == 24);
  ui.pressButton(10);
  ui.tick(359);
  assert(ui.screen == Screen::Home);
  ui.releaseButton(359);
  assert(ui.screen == Screen::Conversation);
  ui.buttons(500, false, true);
  ui.buttons(600, false, false);
  assert(ui.screen == Screen::Home);
  auto chord = [&](bool yellowFirst, uint32_t delta) {
    uint32_t now = 0xfffffff0;
    ui.buttons(now, yellowFirst, !yellowFirst);
    ui.buttons(now + delta, true, true);
    assert(ui.screen == Screen::Settings && ui.settingsPage == 0 && !ui.buttonHeld);
    ui.buttons(now + 500, true, true);
    ui.buttons(now + 800, !yellowFirst, yellowFirst);
    ui.buttons(now + 900, false, false);
    assert(ui.screen == Screen::Settings && !ui.buttonHeld);
  };
  for (bool yellow : {true, false}) {
    for (unsigned lag : {0u, 70u, 150u}) {
      ui.screen = Screen::Conversation;
      chord(yellow, lag);
    }
    ui.buttons(100, yellow, !yellow);
    ui.buttons(251, true, true);
    ui.buttons(420, false, false);
    assert(ui.screen == Screen::Home && !ui.buttonHeld);
  }
  ui.buttons(1, true, true);
  ui.buttons(2, false, false);
  assert(ui.screen == Screen::Settings);
  ui.buttons(3, true, false);
  ui.buttons(4, false, false);
  assert(ui.screen == Screen::Home);
  ui.buttons(30, false, true);
  ui.buttons(380, false, true);
  assert(ui.screen == Screen::Level);
  ui.buttons(400, true, true);
  ui.buttons(450, false, false);
  assert(ui.screen == Screen::Home);
  for (Screen screen : {Screen::Home, Screen::Conversation}) {
    ui.screen = screen;
    // The old microphone target must not arm the meter.
    ui.tap(233, 394);
    ui.tick(1000);
    assert(!ui.buttonHeld && ui.screen == screen);
    ui.pressButton(0xfffffff0u);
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
  chord(true, 100);
  assert(ui.screen == Screen::Settings);
  // A USB-only installation has no Update target in the third slot.
  assert(SettingsMenu::count(0) == 2 && SettingsMenu::count(1) == 3);
  const Screen targets[][3] = {{Screen::WiFi, Screen::Display, Screen::Settings},
                               {Screen::Clock, Screen::Language, Screen::Settings}};
  for (int page = 0; page < 2; ++page) {
    assert(ui.settingsPage == page);
    for (int row = 0; row < 3; ++row) {
      int y = 159 + row * 67;
      assert(SettingsMenu::rowY(row) == y);
      for (int x : {60, 61, 95, 120, 233, 348, 381, 404, 405}) {
        Interface touch = ui;
        const bool inside = x >= 61 && x <= 404;
        const auto target = inside ? targets[page][row] : Screen::Settings;
        assert(!touch.navigateOnPress(x, y));
        touch.tap(x, y);
        assert(touch.screen == target && touch.settingsPage == page);
        assert(touch.vibration == !(inside && page == 1 && row == 2));
      }
      // The outermost corner of a round end must fit inside the display.
      assert(144 * 144 + (y - 233) * (y - 233) <= (233 - 28) * (233 - 28));
    }
    for (int y : {102, 192, 259, 327, 405, 428}) {
      assert(!ui.navigateOnPress(233, y));
      ui.tap(233, y);
      assert(ui.screen == Screen::Settings && ui.settingsPage == page && ui.vibration);
    }
    for (int x : {233, page ? 306 : 160}) {
      assert(!ui.navigateOnPress(x, 354));
      ui.tap(x, 354);
      assert(ui.settingsPage == page);
    }
    const int arrow = page ? 160 : 306;
    assert(!ui.navigateOnPress(arrow, 354));
    ui.tap(arrow, 354);
    assert(ui.screen == Screen::Settings && ui.settingsPage == 1-page);
  }
  ui.tap(306, 354);
  assert(!ui.navigateOnPress(348, 293) && ui.vibration);
  ui.tap(348, 293);
  assert(!ui.vibration && ui.settingsPage == 1);
  ui.tap(120, 293);
  assert(ui.vibration && ui.settingsPage == 1);
  // Browsing languages and going back must leave both settings untouched.
  for (int page = 0; page < 3; ++page) {
    ui.tap(233, 226);
    assert(ui.screen == Screen::Language && ui.page == 0);
    for (int step = 0; step < page; ++step) ui.tap(306, 352);
    ui.tap(233, 352);
    assert(ui.screen == Screen::Language && ui.page == page);
    ui.tap(233, 405);
    assert(ui.screen == Screen::Settings && ui.settingsPage == 1 && ui.language == 0 && ui.size == 1);
  }
  for (int locale = 0; locale < 9; ++locale) {
    ui.tap(220, 226);
    assert(ui.screen == Screen::Language);
    for (int repeat=0; repeat<3; ++repeat) ui.tap(155, 370);
    for (int step=0; step<locale/3; ++step) ui.tap(300, 370);
    ui.tap(220, 155 + (locale % 3) * 66);
    assert(ui.language == locale && ui.screen == Screen::Settings && ui.settingsPage == 1);
  }
  ui.tap(160, 354);
  assert(ui.settingsPage == 0 && ui.page == 2);
  ui.tap(233, 226);
  assert(ui.screen == Screen::Display);
  for (int size=0; size<3; ++size) {
    ui.tap(220, 204);
    ui.tap(220, 180 + size * 78);
    assert(ui.size == size && ui.screen == Screen::Display && ui.settingsPage == 0);
    ui.tap(233, 204);
    ui.tap(233, 375);  // Gap between Large and Back.
    assert(ui.screen == Screen::Size && ui.size == size);
    ui.tap(233, 405);
    assert(ui.screen == Screen::Display && ui.language == 8 && ui.size == size && ui.autoOff == 1);
  }
  ui.tap(233, 409);
  assert(ui.screen == Screen::Settings && ui.settingsPage == 0);
  ui.tap(210, 159);
  assert(ui.screen == Screen::WiFi);
  ui.tap(230, 386);
  assert(ui.screen == Screen::Settings && ui.settingsPage == 0);
  ui.tap(306, 354);
  ui.tap(233, 293);
  assert(!ui.vibration && ui.settingsPage == 1);
  ui.home();
  assert(ui.language == 8 && ui.size == 2 && !ui.vibration);
  chord(true, 100);
  assert(ui.settingsPage == 0 && !ui.vibration);
  ui.tap(306, 354);
  ui.tap(233, 159);
  assert(ui.screen == Screen::Clock);
  chord(false, 20);
  ui.tap(306, 354);
  chord(false, 20);
  assert(ui.settingsPage == 0 && !ui.vibration);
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
