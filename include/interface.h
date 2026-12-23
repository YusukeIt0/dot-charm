#pragma once
#include <stdint.h>
#include <stdlib.h>
#include "controls.h"

namespace charm {
enum class Screen { Home, Conversation, Settings, Size, Language, WiFi, Level,
                    Password, Connection, Forget, Clock, Region, Cities, Calibrate,
                    CityMenu, EditDate, EditTime, Update, Display, AutoOff };

// Decide once on release, even when a swipe starts on a switch or Back.
struct PanelTouch {
  Screen origin = Screen::Home;
  int x = 0, y = 0;
  bool active = false, moved = false;

  void begin(Screen screen, int left, int top) {
    origin = screen;
    x = left;
    y = top;
    active = true;
    moved = false;
  }
  void move(int left, int top) {
    if (abs(left - x) >= 24 || abs(top - y) >= 24) moved = true;
  }
  enum Action { None, Tap, Previous, Next };
  Action release(Screen screen, int left, int top) {
    if (!active) return None;
    active = false;
    if (origin != screen) return None;
    move(left, top);
    if (!moved) return Tap;
    const int dx = left - x, dy = top - y;
    if (abs(dx) < 56 || 2 * abs(dx) < 3 * abs(dy)) return None;
    return dx < 0 ? Next : Previous;
  }
};

struct SettingsMenu {
  static constexpr int left = 61, width = 344, top = 126, pitch = 67, pagerY = 354;
#ifdef CHARM_WIRELESS
  static constexpr int count(uint8_t) { return 3; }
#else
  static constexpr int count(uint8_t page) { return page ? 3 : 2; }
#endif
  static constexpr int rowY(int row) { return top + pitch / 2 + row * pitch; }
  static constexpr int displayRowY(int row) { return 204 + row * 73; }
  static constexpr int autoOffRowY(int row) { return 149 + row * 65; }
  static constexpr int displayBackY = 409;
  static Screen target(uint8_t page, int row) {
    constexpr Screen screens[][3] = {{Screen::WiFi, Screen::Display, Screen::Update},
                                     {Screen::Clock, Screen::Language, Screen::Settings}};
    return screens[page][row];
  }
  static int rowAt(uint8_t page, int x, int y) {
    if (x < left || x >= left + width) return -1;
    for (int row = 0; row < count(page); ++row)
      if (y >= rowY(row) - 29 && y < rowY(row) + 29) return row;
    return -1;
  }
  static bool arrowAt(uint8_t page, int x, int y) {
    const int center = page ? 160 : 306;
    return x >= center - 40 && x <= center + 40 && y >= pagerY - 22 && y <= pagerY + 22;
  }
};

inline bool validClock(int year, int hours, int minutes) {
  return year >= 2025 && year < 2100 && hours >= 0 && hours < 24 && minutes >= 0 && minutes < 60;
}

struct Interface {
  Screen screen = Screen::Home;
  Screen resume = Screen::Home;
  bool buttonHeld = false;
  bool yellowPending = false, waitForRelease = false;
  uint32_t since = 0;
  uint32_t recordingSince = 0;
  uint8_t language = 0;
  uint8_t size = 1;
  uint8_t autoOff = 1;
  uint8_t page = 0;
  uint8_t settingsPage = 0;
  int listPage = 0;
  bool vibration = true;

  template<class Store>
  void loadVibration(Store& prefs) {
    vibration = prefs.getBool("vibration", true);
  }

  template<class Store>
  bool saveVibration(Store* prefs, bool previous) {
    if (previous == vibration || (prefs && prefs->putBool("vibration", vibration))) return true;
    vibration = previous;
    return false;
  }

  static constexpr uint32_t holdMs = 350;
  static constexpr uint32_t chordMs = 150;
  static constexpr uint32_t limitMs = 30000;
  static constexpr int languagePagerY = 352;
  static constexpr int settingsBackY = 405;

  void home() {
    buttonHeld = false;
    screen = Screen::Home;
  }

  void pressButton(uint32_t now) {
    if (buttonHeld) return;
    resume = screen == Screen::Password ? Screen::WiFi : screen;
    recordingSince = since = now;
    buttonHeld = true;
  }

  void tick(uint32_t now) {
    if (!buttonHeld) return;
    uint32_t duration = now - since;
    if (now - recordingSince >= limitMs) home();
    else if (duration >= holdMs) screen = Screen::Level;
  }

  float recordingArc(uint32_t now, bool listening, uint32_t limit = limitMs) const {
    if (!listening || screen != Screen::Level || !buttonHeld) return 0;
    const uint32_t elapsed = now - recordingSince;
    return elapsed < limit ? 360.0f * (limit - elapsed) / limit : 0;
  }

  void releaseButton(uint32_t now) {
    if (!buttonHeld) return;
    const bool shortPress = now - since < holdMs;
    buttonHeld = false;
    screen = !shortPress ? resume :
             resume == Screen::Conversation ? Screen::Home : Screen::Conversation;
  }

  // Accept either leading button. Consume both releases after a chord so
  // neither Home nor the microphone can fire on the way out.
  bool buttons(uint32_t now, bool yellow, bool blue) {
    if (waitForRelease) {
      waitForRelease = yellow || blue;
      return true;
    }
    if (!buttonHeld && !yellowPending) {
      if (!yellow && !blue) return false;
      if (yellow) {
        yellowPending = true;
        since = now;
      } else pressButton(now);
    }
    if (yellow && blue && now - since <= chordMs) {
      buttonHeld = yellowPending = false;
      waitForRelease = true;
      settingsPage = 0;
      screen = Screen::Settings;
    } else if (yellowPending || yellow) {
      if (!yellow || buttonHeld || now - since > chordMs) {
        home();
        yellowPending = false;
        waitForRelease = yellow || blue;
      }
    } else if (blue) {
      tick(now);
      if (!buttonHeld) waitForRelease = true;
    } else releaseButton(now);
    return true;
  }

  bool settingsBack(int x, int y) const {
    const int back = screen == Screen::Display || screen == Screen::AutoOff
                   ? SettingsMenu::displayBackY : settingsBackY;
    return abs(y - back) <= 25 && x >= 143 && x <= 323;
  }

  // Paged screens must wait for release, including their navigation rows.
  bool navigateOnPress(int x, int y) const {
    switch (screen) {
      case Screen::Display:
      case Screen::AutoOff:
      case Screen::Size: return settingsBack(x, y);
      case Screen::Connection:
      case Screen::Forget:
      case Screen::Clock:
      case Screen::CityMenu:
      case Screen::EditDate:
      case Screen::EditTime: return y >= 375;
      default: return false;
    }
  }

  void turnPage(int delta, int count = 0) {
    if (screen == Screen::Settings) {
      if (settingsPage + delta >= 0 && settingsPage + delta < 2) settingsPage += delta;
    } else if (screen == Screen::Language) {
      if (page + delta >= 0 && page + delta < 3) page += delta;
    } else if (screen == Screen::WiFi || screen == Screen::Region || screen == Screen::Cities) {
      if (count > 3) listPage = pageStep(listPage, count, delta);
    }
  }

  void tap(int x, int y) {
    using Menu = SettingsMenu;
    if (buttonHeld) return;
    if (screen == Screen::WiFi && y >= 360) {
      screen = Screen::Settings;
      return;
    }
    if (screen == Screen::Settings) {
      if (Menu::arrowAt(settingsPage, x, y)) {
        turnPage(settingsPage ? -1 : 1);
        return;
      }
      const int row = Menu::rowAt(settingsPage, x, y);
      if (row < 0) return;
      screen = Menu::target(settingsPage, row);
      if (screen == Screen::Language) page = language / 3;
      if (screen == Screen::Settings) vibration = !vibration;
      return;
    }
    if (screen != Screen::Language && screen != Screen::Size &&
        screen != Screen::Display && screen != Screen::AutoOff) return;
    if (settingsBack(x, y)) {
      screen = (screen == Screen::Size || screen == Screen::AutoOff) ? Screen::Display : Screen::Settings;
      return;
    }
    if (screen == Screen::Display) {
      if (x < Menu::left || x >= Menu::left + Menu::width) return;
      if (abs(y - Menu::displayRowY(0)) <= 28) screen = Screen::Size;
      if (abs(y - Menu::displayRowY(1)) <= 28) screen = Screen::AutoOff;
      return;
    }
    if (screen == Screen::AutoOff) {
      if (x < 64 || x >= 402) return;
      for (int row = 0; row < 4; ++row) {
        if (abs(y - Menu::autoOffRowY(row)) > 29) continue;
        autoOff = row;
        screen = Screen::Display;
        return;
      }
      return;
    }
    if (screen == Screen::Language && y >= languagePagerY - 22 && y <= languagePagerY + 22) {
      if (x >= 120 && x <= 200) turnPage(-1);
      if (x >= 266 && x <= 346) turnPage(1);
      return;
    }
    const int start = screen == Screen::Language ? 132 : 150;
    const int pitch = screen == Screen::Language ? 66 : 78;
    const int bottom = screen == Screen::Language ? 322 : 368;
    if (x < 62 || x > 404 || y < start || y > bottom) return;
    const int index = (y - start) / pitch;
    if (screen == Screen::Language) {
      language = page * 3 + index;
      screen = Screen::Settings;
    } else {
      size = index;
      screen = Screen::Display;
    }
  }
};
}  // namespace charm
