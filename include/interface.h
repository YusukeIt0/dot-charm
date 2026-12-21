#pragma once
#include <stdint.h>

namespace charm {
enum class Screen { Home, Conversation, Settings, Size, Language, WiFi, Level,
                    Password, Connection, Forget, Clock, Region, Cities, Calibrate,
                    CityMenu, EditDate, EditTime, ClearHistory };

inline bool validClock(int year, int hours, int minutes) {
  return year >= 2025 && year < 2100 && hours >= 0 && hours < 24 && minutes >= 0 && minutes < 60;
}

struct Interface {
  Screen screen = Screen::Home;
  Screen resume = Screen::Home;
  bool buttonHeld = false;
  bool yellowPending = false, waitForRelease = false;
  uint32_t since = 0;
  uint8_t language = 0;
  uint8_t size = 1;
  uint8_t page = 0;
  static constexpr uint32_t holdMs = 350;
  static constexpr uint32_t chordMs = 150;
  static constexpr uint32_t limitMs = 30000;

  void home() {
    buttonHeld = false;
    screen = Screen::Home;
  }

  void pressButton(uint32_t now) {
    if (buttonHeld) return;
    resume = screen == Screen::Password ? Screen::WiFi : screen;
    since = now;
    buttonHeld = true;
  }

  void tick(uint32_t now) {
    if (!buttonHeld) return;
    uint32_t duration = now - since;
    if (duration >= limitMs) home();
    else if (duration >= holdMs) screen = Screen::Level;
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

  void tap(int x, int y) {
    if (buttonHeld) return;
    if (screen == Screen::Language && y >= 340 && y <= 416) {
      if (x >= 120 && x <= 200 && page > 0) --page;
      if (x >= 266 && x <= 346 && page < 2) ++page;
      return;
    }
    if (screen == Screen::WiFi && y >= 360) {
      screen = Screen::Settings;
      return;
    }
    if (screen == Screen::Settings) {
      if (x < 92 || x > 374 || y < 115 || y >= 415) return;
      page = language / 3;
      const Screen choices[] = {Screen::WiFi, Screen::Language, Screen::Size, Screen::Clock,
                                Screen::ClearHistory};
      screen = choices[(y - 115) / 60];
      return;
    }
    const int start = screen == Screen::Language ? 132 : 150;
    const int pitch = screen == Screen::Language ? 66 : 78;
    if (x < 62 || x > 404 || y < start || y >= start + pitch * 3) return;
    const int index = (y - start) / pitch;
    if (screen == Screen::Language) {
      language = page * 3 + index;
      screen = Screen::Settings;
    } else if (screen == Screen::Size) {
      size = index;
      screen = Screen::Settings;
    }
  }
};
}  // namespace charm
