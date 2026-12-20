#include <Arduino.h>
#include <M5Unified.h>
#include <Preferences.h>
#include "connectivity.h"
#include "zone.h"
#include "interface.h"
#include "charm_assets.h"
#include "typeface.h"
#include <esp_partition.h>
#include <esp32s3/rom/miniz.h>

using charm::Screen;
using charm::Source;

namespace {
charm::Interface ui;
M5Canvas frame(&M5.Display);
Preferences prefs;
bool persistent = false;
bool clockSet = false;
constexpr uint16_t mint = 0x7f79, pale = 0xe73c, ink = 0x0944, gray = 0x2945;
constexpr int center = 233;
enum Copy {
  Native, Settings, Language, TextSize, Small, Medium, Large, Example, Question, Answer,
  MicTest, LocalOnly, MicError, Searching, Empty, ScanOnly, Back, TimeNotSet,
  Question30, Answer30, Question34, Answer34, DateTime, Join, Joining, Connected, JoinFailed,
  Password, Forget, SyncNow, Zone, Auto, Syncing, Synced, SyncFailed, Offline, Rescan,
  ForgetPrompt, AutoTime, PickRegion, Unsupported, ZoneUnset, Reconnect, SaveFailed, Saved
};

uint16_t mix565(uint16_t fg, uint16_t bg, int weight) {
  const int inverse = 15 - weight;
  return ((((fg >> 11) * weight + (bg >> 11) * inverse) / 15) << 11) |
         (((((fg >> 5) & 63) * weight + ((bg >> 5) & 63) * inverse) / 15) << 5) |
         (((fg & 31) * weight + (bg & 31) * inverse) / 15);
}

charm::Typeface typeface;

size_t inflateBlock(uint8_t *dest, size_t capacity, const uint8_t *src, size_t size) {
  static tinfl_decompressor state;
  tinfl_init(&state);
  const auto status = tinfl_decompress(&state, src, &size, dest, dest, &capacity,
      TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  return status == TINFL_STATUS_DONE ? capacity : 0;
}

bool startTypeface() {
  const auto *partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
      ESP_PARTITION_SUBTYPE_ANY, "typeface");
  const void *data = nullptr;
  static spi_flash_mmap_handle_t handle;
  if (!partition || esp_partition_mmap(partition, 0, charm::fontBytes,
      SPI_FLASH_MMAP_DATA, &data, &handle) != ESP_OK) return false;
  auto *cache = static_cast<uint8_t *>(ps_malloc(charm::Typeface::cacheBytes));
  if (!typeface.begin(static_cast<const uint8_t *>(data), charm::fontBytes, cache, inflateBlock))
    return false;
  for (uint32_t cp : {0x30, 0x41, 0x8a2d, 0x20bb7, 0xd55c, 0x25a1}) {
    auto id = typeface.lookup(cp, 0);
    charm::Glyph g;
    if (!id || !typeface.load(id, g) || !g.width || !g.height) return false;
  }
  return true;
}

enum class Alignment { Center, Right, Key };
void textLine(const char *text, int x, int y, int pixels = 30, uint16_t fg = TFT_WHITE,
              uint16_t bg = TFT_BLACK, int limit = 340, int locale = -1, Alignment align = Alignment::Center) {
  if (locale < 0) locale = ui.language;
  auto line = typeface.measure(text, locale, pixels, limit);
  uint16_t shades[16];
  for (int i = 1; i < 16; ++i) shades[i] = mix565(fg, bg, i);
  if (align == Alignment::Key) y = charm::Typeface::keyCenterY(line, y);
  const bool right = align == Alignment::Right;
  int left = right ? x - limit : x - limit / 2;
  if (right) x -= (line.width + 1) / 2;
  typeface.paint(text, locale, line, x, y, [&](int col, int row, int level) {
    if (col >= left && col < left + limit) frame.drawPixel(col, row, shades[level]);
  });
}

void label(int index, int x, int y, uint16_t fg = TFT_WHITE, uint16_t bg = TFT_BLACK,
           int locale = -1) {
  if (locale < 0) locale = ui.language;
  const auto &run = labels[locale][index];
  textLine(run.text, x, y, run.size, fg, bg, run.limit, locale);
}

void companion(int y, int width, int pose) {
  if (!hasPet) {
    int radius = width / 4;
    frame.fillCircle(center, y, radius, mint);
    for (int side : {-1, 1}) frame.fillCircle(center + side * radius / 3, y, radius / 10, ink);
    return;
  }
  const auto *pixels = reinterpret_cast<const uint16_t *>(charm_atlas)
                       + pose * 192 * 208;
  // The atlas stores native RGB565. An untyped uint16_t row defaults to wire byte order.
  lgfx::rgb565_t line[340];
  for (int row = 0; row < width * 208 / 192; ++row) {
    int source = row * 192 / width * 192;
    for (int col = 0; col < width; ++col) line[col] = pixels[source + col * 192 / width];
    frame.pushImage(center - width / 2, y + row - width * 65 / 100, width, 1, line);
  }
}

void micIcon() {
  frame.fillRoundRect(224, 368, 19, 34, 9, TFT_WHITE);
  frame.fillRoundRect(227, 371, 13, 28, 7, TFT_BLACK);
  frame.drawArc(center, 394, 17, 14, 0, 180, TFT_WHITE);
  frame.fillRect(232, 410, 3, 9, TFT_WHITE);
  frame.fillRect(225, 418, 17, 3, TFT_WHITE);
}

void item(int y, int index, bool selected = false, int locale = -1) {
  frame.fillRoundRect(64, y - 29, 338, 59, 27, gray);
  if (selected) {
    frame.drawRoundRect(64, y - 29, 338, 59, 27, mint);
    frame.fillCircle(370, y, 6, mint);
  }
  label(index, center, y, selected ? mint : TFT_WHITE, gray, locale);
}

void sample() {
  companion(87, 140, 12);
  label(Example, center, 166, mint);
  for (int side = 0; side < 2; ++side) {
    int index = (ui.size ? 16 + 2 * ui.size : int(Question)) + side;
    const auto &run = labels[ui.language][index];
    int width = typeface.measure(run.text, ui.language, run.size, run.limit).width + 32;
    int x = side ? 48 : 418 - width;
    int y = 228 + 79 * side;
    uint16_t bg = side ? gray : mint;
    frame.fillRoundRect(x, y - 31, width, 62, 28, bg);
    label(index, x + width / 2, y, side ? TFT_WHITE : ink, bg);
  }
  micIcon();
}

bool metering = false;
int16_t samples[160];
int level = 0;
void stopMeter() {
  if (metering) M5.Mic.end();
  metering = false;
  memset(samples, 0, sizeof(samples));
  level = 0;
}
void readLevel() {
  if (!metering || M5.Mic.isRecording()) return;
  int peak = 0;
  for (auto &sample : samples) {
    peak = max(peak, abs(static_cast<int>(sample)));
    sample = 0;
  }
  level = max(level * 3 / 4, min(42, peak / 90));
  if (!M5.Mic.record(samples, 160, 16000)) stopMeter();
}

charm::Keyboard keyboard;
charm::Alignment alignment;
int alignX[4], alignY[4], step = 0;
uint32_t readyAt = 0;
int flashKey = charm::Keyboard::None;
uint32_t flashStart = 0;
bool controlFeedback = false;
String selected;
bool unsecured = false, supported = true;
int listPage = 0, region = 0;
bool redraw = false;

void button(int x, int y, int w, int index, bool active = false) {
  frame.fillRoundRect(x - w / 2, y - 24, w, 49, 22, active ? mint : gray);
  if (index >= 0) label(index, x, y, active ? ink : TFT_WHITE, active ? mint : gray);
}

// Network names are untrusted UTF-8. Do not pass them to a printf-style API.
void networkName(String name, int x, int y, int width, uint16_t bg = TFT_BLACK) {
  for (unsigned i = 0; i < name.length(); ++i)
    if (uint8_t(name[i]) < 32 || name[i] == 127) name[i] = ' ';
  textLine(name.c_str(), x, y, 24, TFT_WHITE, bg, width);
}

void pageBar(int count) {
  const int pages = charm::pageCount(count);
  if (pages > 1) {
    char num[16];
    snprintf(num, sizeof(num), "%d/%d", listPage + 1, pages);
    textLine("<", 124, 339);
    textLine(num, center, 339, 26, pale);
    textLine(">", 342, 339);
  }
  label(Back, center, 395, mint);
}

int linkText() {
  switch (device::link) {
    case device::Link::Joining: return Joining;
    case device::Link::Online: return Connected;
    case device::Link::Failed: return JoinFailed;
    case device::Link::SaveError: return SaveFailed;
    default: return Offline;
  }
}

void drawWifi() {
  textLine("Wi-Fi  2.4 GHz", center, 49);
  if (device::activeName.length()) {
    button(center, 100, 312, -1);
    networkName(device::activeName, 218, 100, 244, gray);
    frame.fillCircle(363, 100, 6, device::link == device::Link::Online ? mint : pale);
  } else label(Rescan, center, 100, mint);
  if (device::found <= 0) label(device::found < 0 ? Searching : Empty, center, 218);
  for (int row = 0; row < 3; ++row) {
    int idx = listPage * 3 + row;
    if (idx >= device::found) break;
    const auto& network = device::nearby[idx];
    int y = 161 + row * 58;
    button(center, y, 350, -1);
    networkName(network.name, 215, y, 284, gray);
    if (!network.open) {
      frame.drawRoundRect(373, y - 11, 12, 15, 6, pale);
      frame.fillRoundRect(370, y - 3, 18, 14, 4, pale);
    }
  }
  pageBar(device::found);
}

void drawPassword() {
  if (!supported || unsecured) {
    networkName(selected, center, 70, 226);
    if (!supported) label(Unsupported, center, 210);
    else button(center, 220, 244, Join, true);
    label(Back, center, 395, mint);
    return;
  }
  using Key = charm::Keyboard;
  const int hit = controlFeedback ? flashKey : keyboard.candidate;
  const char* keys = keyboard.keys();
  if (Key::isLetterKey(hit)) {
    frame.fillRoundRect(180, 17, 106, 91, 29, mint);
    const char enlarged[] = {keys[hit], 0};
    if (keys[hit] == ' ') textLine("[ ]", center, 62, 38, ink, mint);
    else textLine(enlarged, center, 61, 64, ink, mint);
  } else {
    networkName(selected, center, 34, 196);
    if (keyboard.length == 0) label(Password, center, 74, pale);
    else if (keyboard.visible) {
      textLine(keyboard.text, 320, 74, 26, TFT_WHITE, TFT_BLACK, 176, -1, Alignment::Right);
    } else {
      int count = min(12, keyboard.length);
      for (int i = 0; i < count; ++i)
        frame.fillCircle(center - 7 * (count - 1) + i * 14, 74, 4, pale);
    }
  }
  for (int d : {-1, 1}) {
    for (int i = 0; i < 4; ++i) frame.drawLine(97 + i, 74, 110 + i, 74 + d * 13, mint);
  }
  frame.drawEllipse(361, 74, 20, 12, mint);
  frame.fillCircle(361, 74, 6, mint);
  if (!keyboard.visible) frame.drawLine(345, 89, 376, 59, mint);
  for (int i = 0; i < int(strlen(keys)); ++i) {
    int x = Key::keyX(i), y = Key::keyY(i);
    uint16_t fg = hit == i ? ink : TFT_WHITE;
    frame.fillRoundRect(x - 24, y - 24, 48, 48, 12, hit == i ? mint : gray);
    if (keys[i] == ' ') {
      frame.fillRect(x - 14, y + 6, 28, 3, fg);
      for (int s : {-1, 1}) frame.fillRect(x + 13 * s, y - 2, 3, 10, fg);
    } else {
      char value[] = {keys[i], 0};
      textLine(value, x, y, 30, fg, hit == i ? mint : gray, 44, -1, Alignment::Key);
    }
  }
  for (int i = Key::First; i <= Key::Erase; ++i) {
    const int x = Key::controlX(i);
    int y = Key::controlsY;
    frame.fillRoundRect(x - 49, y - 31, 98, 62, 17, hit == i ? mint : gray);
    const uint16_t fg = hit == i ? ink : mint;
    if (i == Key::Erase) {
      frame.drawRoundRect(x - 12, y - 13, 33, 26, 5, fg);
      frame.drawLine(x - 23, y, x - 12, y - 12, fg);
      frame.drawLine(x - 23, y, x - 12, y + 12, fg);
      frame.drawLine(x - 2, y - 6, x + 10, y + 6, fg);
      frame.drawLine(x - 2, y + 6, x + 10, y - 6, fg);
    } else textLine(keyboard.modeLabel(i), x, y, 26, fg, hit == i ? mint : gray);
  }
  button(center, 415, 178, Join, keyboard.length >= 8);
}

void drawConnection() {
  if (ui.screen == Screen::Forget) {
    networkName(device::savedName, center, 105, 320);
    label(ForgetPrompt, center, 183);
    button(center, 275, 268, Forget);
  } else {
    textLine("Wi-Fi", center, 55);
    networkName(device::activeName, center, 115, 324);
    label(linkText(), center, 170, mint);
    if (device::link != device::Link::Joining) {
      button(center, 229, 292, Rescan);
      if (device::savedName.length()) {
        button(center, 294, 298, Forget);
        if (device::link != device::Link::Online) label(Reconnect, center, 349, mint);
        else label(Saved, center, 349, mint);
      }
    }
  }
  label(Back, center, 399, mint);
}

void drawClock() {
  tm local = {};
  if (device::localTime(local)) {
    char value[24];
    strftime(value, sizeof(value), "%H:%M", &local);
    textLine(value, center, 52, 42);
    strftime(value, sizeof(value), "%Y/%m/%d", &local);
    textLine(value, center, 95, 26, pale);
  } else label(TimeNotSet, center, 70);
  button(center, 145, 330, -1);
  label(AutoTime, 199, 145, TFT_WHITE, gray);
  textLine(device::autoTime ? "ON" : "OFF", 351, 145, 24, device::autoTime ? mint : pale, gray, 65);
  frame.fillRoundRect(57, 184, 352, 83, 24, gray);
  label(Zone, 193, 209, TFT_WHITE, gray);
  if (device::autoZone) label(Auto, 339, 209, mint, gray);
  if (device::zone < 0) label(ZoneUnset, center, 243, pale, gray);
  else {
    String name = charm::zones[device::zone].name;
    time_t now = time(nullptr);
    if (charm::validEpoch(now)) {
      int minutes = charm::offsetMinutes(device::zone, now);
      char offset[18];
      snprintf(offset, sizeof(offset), "  UTC%c%d:%02d",
               minutes < 0 ? '-' : '+', abs(minutes) / 60, abs(minutes) % 60);
      name = name.substring(name.lastIndexOf('/') + 1) + offset;
    }
    name.replace('_', ' ');
    textLine(name.c_str(), center, 243, 24, pale, gray, 320);
  }
  button(center, 306, 298, SyncNow);
  int status = Offline;
  if (device::link == device::Link::Online || device::link == device::Link::SaveError) {
    status = device::sync == device::Sync::Busy ? Syncing :
             device::sync == device::Sync::Failed ? SyncFailed :
             device::sync == device::Sync::Done ? Synced : Connected;
  }
  label(status, center, 357, pale);
  label(Back, center, 407, mint);
}

int listCount() {
  if (ui.screen == Screen::WiFi) return device::found;
  if (ui.screen == Screen::Region) return charm::regionCount;
  return charm::regions[region].count;
}
void drawZones() {
  const bool regions = ui.screen == Screen::Region;
  label(regions ? Zone : PickRegion, center, 57);
  if (regions) button(center, 107, 275, Auto, device::autoZone);
  else textLine(charm::regions[region].name, center, 107, 26, mint);
  for (int row = 0; row < 3; ++row) {
    int pos = listPage * 3 + row;
    if (pos >= listCount()) break;
    int y = 168 + row * 58;
    int id = regions ? -1 : charm::cities[charm::regions[region].start + pos];
    String name = regions ? charm::regions[pos].name : charm::zones[id].name;
    if (regions && pos == 0) name = "UTC / Tokyo / Bangkok";
    if (!regions) name = name.substring(name.indexOf('/') + 1);
    name.replace('_', ' ');
    bool current = id >= 0 && id == device::zone;
    button(center, y, 334, -1, current);
    textLine(name.c_str(), center, y, 26, current ? ink : TFT_WHITE, current ? mint : gray, 302);
  }
  pageBar(listCount());
}

void tapPanel(int x, int y) {
  redraw = true;
  if (ui.screen == Screen::Password) {
    if (y >= 360) { ui.screen = Screen::WiFi; return; }
    if (supported && unsecured && y >= 192 && y <= 248 && abs(x - center) < 125) {
      device::connect(selected.c_str(), "");
      ui.screen = Screen::Connection;
    }
    return;
  }
  if (ui.screen == Screen::Clock) {
    if (y >= 381) ui.screen = Screen::Settings;
    else if (y >= 119 && y < 173) device::setAutoTime(!device::autoTime);
    else if (y >= 180 && y < 270) { ui.screen = Screen::Region; listPage = 0; }
    else if (y >= 278 && y <= 333 && device::sync != device::Sync::Busy) device::syncNow();
    return;
  }
  if (ui.screen == Screen::Connection) {
    if (y >= 375) ui.screen = Screen::Settings;
    else if (device::link != device::Link::Joining) {
      if (y >= 202 && y <= 257) ui.screen = Screen::WiFi;
      else if (device::savedName.length()) {
        if (y >= 267 && y <= 321) ui.screen = Screen::Forget;
        else if (y >= 325 && y < 375 && device::link != device::Link::Online) device::reconnect();
      }
    }
    return;
  }
  if (ui.screen == Screen::Forget) {
    if (y >= 375) ui.screen = Screen::Connection;
    else if (y >= 247 && y < 302 && abs(x - center) < 140)
      ui.screen = device::forget() ? Screen::Settings : Screen::Connection;
    return;
  }
  if (ui.screen == Screen::Region || ui.screen == Screen::Cities || ui.screen == Screen::WiFi) {
    if (y >= 370) {
      ui.screen = ui.screen == Screen::WiFi ? Screen::Settings :
                  ui.screen == Screen::Region ? Screen::Clock : Screen::Region;
      listPage = ui.screen == Screen::Region ? region / 3 : 0;
    } else if (y >= 312) {
      if (x < 184 || x > 282) listPage = charm::pageStep(listPage, listCount(), x < center ? -1 : 1);
    } else if (y >= 76 && y < 134 && abs(x - center) <= 159) {
      if (ui.screen == Screen::WiFi) {
        if (device::activeName.length()) ui.screen = Screen::Connection;
        else { device::scan(); listPage = 0; }
      } else if (ui.screen == Screen::Region) {
        device::selectZone(-1);
        ui.screen = Screen::Clock;
      }
    } else if (y >= 134 && abs(x - center) < 178) {
      int pos = listPage * 3 + (y - 134) / 59;
      if (pos >= listCount() || y >= 311) return;
      if (ui.screen == Screen::Region) {
        region = pos;
        ui.screen = Screen::Cities;
        listPage = 0;
      } else if (ui.screen == Screen::Cities) {
        device::selectZone(charm::cities[charm::regions[region].start + pos]);
        ui.screen = Screen::Clock;
      } else {
        const auto& network = device::nearby[pos];
        selected = network.name;
        unsecured = network.open;
        supported = network.supported;
        ui.screen = Screen::Password;
      }
    }
    return;
  }
  ui.tap(x, y);
  if (ui.screen == Screen::WiFi && device::activeName.length()) ui.screen = Screen::Connection;
}

void draw(uint32_t now) {
  frame.fillScreen(TFT_BLACK);
  int pose = (now / 210) % 6;
  switch (ui.screen) {
    case Screen::Home: {
      companion(220, 320, pose);
      tm local = {};
      clockSet = device::localTime(local);
      if (clockSet) {
        char clock[12];
        strftime(clock, sizeof(clock), "%H:%M", &local);
        textLine(clock, center, 54, 34);
      } else {
        label(device::needsZone() ? ZoneUnset : TimeNotSet, center, 54);
      }
      micIcon();
      break;
    }
    case Screen::Sample: sample(); break;
    case Screen::Settings:
      companion(63, 102, pose);
      label(Settings, center, 126);
      button(center, 174, 310, -1);
      textLine("Wi-Fi", center, 174, 28, TFT_WHITE, gray);
      if (device::link == device::Link::Online) frame.fillCircle(356, 174, 5, mint);
      button(center, 238, 310, Language);
      button(center, 302, 310, TextSize);
      button(center, 366, 310, DateTime);
      break;
    case Screen::Language:
      companion(50, 83, pose);
      label(Language, center, 106);
      for (int row = 0; row < 3; ++row) {
        int locale = ui.page * 3 + row;
        item(161 + row * 66, Native, locale == ui.language, locale);
      }
      if (ui.page) textLine("<", 160, 378);
      if (ui.page < 2) textLine(">", 306, 378);
      textLine(ui.page == 0 ? "1/3" : ui.page == 1 ? "2/3" : "3/3", center, 378, 26, pale);
      break;
    case Screen::Size:
      companion(63, 102, pose);
      label(TextSize, center, 126);
      for (int row = 0; row < 3; ++row) item(183 + row * 78, Small + row, row == ui.size);
      break;
    case Screen::WiFi: drawWifi(); break;
    case Screen::Password: drawPassword(); break;
    case Screen::Calibrate: {
      char progress[8];
      snprintf(progress, sizeof(progress), "%d / 4", step + 1);
      textLine(progress, center, center, 40);
      const int x = charm::Alignment::targetX(step), y = charm::Alignment::targetY(step);
      frame.drawCircle(x, y, 28, mint);
      frame.fillCircle(x, y, 8, mint);
      break;
    }
    case Screen::Forget:
    case Screen::Connection: drawConnection(); break;
    case Screen::Clock: drawClock(); break;
    case Screen::Region:
    case Screen::Cities: drawZones(); break;
    case Screen::Level:
      frame.drawCircle(center, center, 224, mint);
      frame.drawCircle(center, center, 225, mint);
      companion(203, 256, 6 + pose);
      label(metering ? MicTest : MicError, center, 62);
      for (int column = -6; column <= 6; ++column) {
        int height = 4 + level * (9 - abs(column)) / 10;
        frame.fillRoundRect(230 + column * 12, 342 - height / 2, 7, height, 3, mint);
      }
      label(LocalOnly, center, 395, pale);
      break;
  }
  // Transfer the driver's full aligned surface, including the panel margin.
  frame.pushSprite(0, 0);
}

int startX = 0, startY = 0;
bool touching = false;
void handleInput(uint32_t now) {
  if (M5.BtnA.isPressed()) {
    ui.home();
    touching = false;
    return;
  }
  if (M5.BtnB.wasPressed()) ui.press(Source::Button, now);
  if (M5.BtnB.wasReleased()) ui.release(Source::Button, now);
  auto detail = M5.Touch.getDetail();
  if (ui.screen == Screen::Calibrate) {
    if (detail.wasPressed() && int32_t(now - readyAt) >= 0) {
      alignX[step] = detail.x;
      alignY[step] = detail.y;
      readyAt = now + 250;
      redraw = true;
      if (++step == 4) {
        bool ok = alignment.fit(alignX, alignY);
        if (ok && persistent) prefs.putBytes("alignment", &alignment, sizeof(alignment));
        Serial.printf("charm: calibration=%s\n", ok ? "ok" : "retry");
        step = 0;
        if (ok) ui.home();
      }
    }
    return;
  }
  int x = alignment.x(detail.x);
  int y = alignment.y(detail.y);
  if (ui.screen == Screen::Settings && detail.isPressed() && detail.distanceX() > -25 &&
      detail.distanceX() < 25 && detail.distanceY() > -25 && detail.distanceY() < 25 &&
      y < 140 && abs(x - center) < 105 && now - detail.base_msec >= 900) {
    ui.screen = Screen::Calibrate;
    step = 0;
    readyAt = now + 250;
    touching = false;
    return;
  }
  if (ui.screen == Screen::Password && supported && !unsecured) {
    using Key = charm::Keyboard;
    const int old = keyboard.candidate;
    if (controlFeedback && now - flashStart >= 140) {
      controlFeedback = false;
      redraw = true;
    }
    if (detail.wasPressed()) {
      int touched = keyboard.hit(x, y);
      bool bounce = controlFeedback && touched == flashKey && now - flashStart < 85;
      if (!bounce) {
        keyboard.begin(x, y);
        controlFeedback = Key::isControl(touched);
        if (controlFeedback) {
          flashKey = touched;
          flashStart = now;
        }
      }
    } else if (detail.isPressed()) keyboard.move(x, y);
    if (detail.wasReleased()) {
      int action = keyboard.release();
      if (action == Key::Back) ui.screen = Screen::WiFi;
      if (action == Key::Join) {
        device::connect(selected.c_str(), keyboard.text);
        ui.screen = Screen::Connection;
      }
      redraw = true;
    }
    if (old != keyboard.candidate) redraw = true;
    ui.tick(now);
    return;
  }
  if (detail.wasPressed()) {
    touching = true;
    startX = x;
    startY = y;
    if (y >= 345 && abs(x - center) <= 58) ui.press(Source::Touch, now);
  }
  if (touching && detail.wasReleased()) {
    touching = false;
    if (ui.held == Source::Touch) ui.release(Source::Touch, now);
    else if (y - startY > 60 && abs(x - startX) < y - startY) ui.swipeDown();
    else if (abs(x - startX) < 24 && abs(y - startY) < 24) tapPanel(startX, startY);
  }
  ui.tick(now);
}
}  // namespace

void setup() {
  Serial.begin(115200);
  auto config = M5.config();
  config.internal_spk = false;
  M5.begin(config);
  M5.Mic.end();
  M5.Display.setBrightness(140);
  frame.setPsram(true);
  frame.setColorDepth(16);
  if (!frame.createSprite(M5.Display.width(), M5.Display.height())) {
    while (true) { Serial.println("charm: frame allocation failed"); delay(1500); }
  }
  if (!startTypeface()) {
    while (true) { Serial.println("charm: font initialization failed"); delay(1500); }
  }
  persistent = prefs.begin("charm", false);
  if (persistent) {
    charm::Alignment stored;
    if (prefs.getBytesLength("alignment") == sizeof(stored) &&
        prefs.getBytes("alignment", &stored, sizeof(stored)) == sizeof(stored) && stored.valid())
      alignment = stored;
    ui.language = prefs.getUChar("language", 0) % 9;
    ui.size = prefs.getUChar("size", 1) % 3;
  }
  device::begin(persistent ? &prefs : nullptr);
  draw(millis());
}

void loop() {
  static uint32_t lastDraw = 0, reported = 0;
  M5.update();
  uint32_t now = millis();
  const auto before = ui;
  const int oldCount = device::found;
  const auto oldLink = device::link;
  const auto oldSync = device::sync;
  handleInput(now);
  if (ui.screen != before.screen) {
    if (before.screen == Screen::Level) stopMeter();
    if (before.screen == Screen::WiFi) device::leaveScan();
    if (before.screen == Screen::Password) {
      controlFeedback = false;
      keyboard.clear();
      selected = "";
    }
    if (ui.screen == Screen::WiFi) {
      listPage = 0;
      device::scan();
    }
    if (ui.screen == Screen::Level) metering = M5.Mic.begin();
  }
  if (persistent && ui.language != before.language) prefs.putUChar("language", ui.language);
  if (persistent && ui.size != before.size) prefs.putUChar("size", ui.size);
  device::poll(millis());
  if (ui.screen == Screen::Level) readLevel();
  if (ui.screen != before.screen || ui.page != before.page || redraw || oldCount != device::found ||
      oldLink != device::link || oldSync != device::sync ||
      now - lastDraw >= (ui.screen == Screen::Level ? 78u : 210u)) {
    draw(now);
    redraw = false;
    lastDraw = now;
  }
  if (now - reported >= 2500) {
    if (Serial) Serial.printf("charm: ready board=%d %dx%d touch=%d prefs=%d pet=%d screen=%d clock=%s link=%d sync=%d\n",
      static_cast<int>(M5.getBoard()), M5.Display.width(), M5.Display.height(),
      M5.Touch.isEnabled(), persistent, hasPet,
      static_cast<int>(ui.screen), clockSet ? "set" : "unset", int(device::link), int(device::sync));
    reported = now;
  }
  delay(6);
}
