#pragma once
#include <stdint.h>

namespace charm {
enum class Screen { Home, Sample, Settings, Size, Language, WiFi, Level,
                    Password, Connection, Forget, Clock, Region, Cities, Calibrate,
                    CityMenu, EditDate, EditTime };
enum class Source { None, Button, Touch };

inline bool validClock(int year, int hours, int minutes) {
  return year >= 2025 && year < 2100 && hours >= 0 && hours < 24 && minutes >= 0 && minutes < 60;
}

struct Interface {
  Screen screen = Screen::Home;
  Screen resume = Screen::Home;
  Source held = Source::None;
  uint32_t since = 0;
  uint8_t language = 0;
  uint8_t size = 1;
  uint8_t page = 0;
  static constexpr uint32_t holdMs = 350;
  static constexpr uint32_t limitMs = 30000;

  void home() {
    held = Source::None;
    screen = Screen::Home;
  }

  void press(Source source, uint32_t now) {
    if (held != Source::None) return;
    if (source == Source::Touch && screen != Screen::Home && screen != Screen::Sample) return;
    resume = screen == Screen::Password ? Screen::WiFi : screen;
    since = now;
    held = source;
  }

  void tick(uint32_t now) {
    if (held == Source::None) return;
    uint32_t duration = now - since;
    if (duration >= limitMs) home();
    else if (duration >= holdMs) screen = Screen::Level;
  }

  void release(Source source, uint32_t now) {
    if (source != held || held == Source::None) return;
    const bool shortPress = now - since < holdMs;
    held = Source::None;
    screen = shortPress && source == Source::Button ? Screen::Sample : resume;
  }

  void swipeDown() {
    if (held == Source::None) screen = Screen::Settings;
  }

  void tap(int x, int y) {
    if (held != Source::None) return;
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
      if (x < 78 || x > 388 || y < 142 || y >= 398) return;
      page = language / 3;
      const Screen choices[] = {Screen::WiFi, Screen::Language, Screen::Size, Screen::Clock};
      screen = choices[(y - 142) / 64];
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
