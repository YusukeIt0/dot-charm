#include <Arduino.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <WiFi.h>
#include "interface.h"
#include "charm_assets.h"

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
  MicTest, LocalOnly, MicError, Searching, Empty, ScanOnly, Back, TimeNotSet
};

uint16_t mix565(uint16_t fg, uint16_t bg, int weight) {
  const int inverse = 15 - weight;
  return ((((fg >> 11) * weight + (bg >> 11) * inverse) / 15) << 11) |
         (((((fg >> 5) & 63) * weight + ((bg >> 5) & 63) * inverse) / 15) << 5) |
         (((fg & 31) * weight + (bg & 31) * inverse) / 15);
}

void label(int index, int x, int y, uint16_t fg = TFT_WHITE, uint16_t bg = TFT_BLACK,
           int locale = -1) {
  const auto &run = labels[locale < 0 ? ui.language : locale][index];
  const uint8_t *data = charm_atlas + run.offset;
  uint16_t shades[16];
  for (int level = 0; level < 16; ++level) shades[level] = mix565(fg, bg, level);
  int pixel = 0;
  for (int row = 0; row < run.height; ++row) {
    for (int col = 0; col < run.width; ++col, ++pixel) {
      int level = (data[pixel / 2] >> ((pixel & 1) * 4)) & 15;
      if (level) frame.drawPixel(x + col - run.width / 2, y + row - run.height / 2, shades[level]);
    }
  }
}

void ascii(const char *text, int x, int y, int scale = 2, uint16_t color = TFT_WHITE) {
  frame.setTextDatum(middle_center);
  frame.setFont(&fonts::Font2);
  frame.setTextSize(scale);
  frame.setTextColor(color);
  frame.drawString(text, x, y);
}

void companion(int y, int width, int pose) {
  if (!hasPet) {
    int radius = width / 4;
    frame.fillCircle(center, y, radius, mint);
    for (int side : {-1, 1}) frame.fillCircle(center + side * radius / 3, y, radius / 10, ink);
    return;
  }
  const auto *pixels = reinterpret_cast<const uint16_t *>(charm_atlas + petOffset)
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
  if (index < 0) ascii("Wi-Fi", center, y);
  else label(index, center, y, selected ? mint : TFT_WHITE, gray, locale);
}

void sample() {
  companion(87, 140, 12);
  label(Example, center, 166, mint);
  for (int side = 0; side < 2; ++side) {
    int index = (ui.size ? 16 + 2 * ui.size : int(Question)) + side;
    int width = labels[ui.language][index].width + 32;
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

int found = -1;
String nearby[3];
void scan() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  found = WiFi.scanNetworks(true, false, true, 240) == WIFI_SCAN_RUNNING ? -1 : 0;
  if (found == 0) WiFi.mode(WIFI_OFF);
}
void radioOff() {
  WiFi.scanDelete();
  WiFi.mode(WIFI_OFF);
}
void pollScan() {
  if (found != -1) return;
  int count = WiFi.scanComplete();
  if (count == WIFI_SCAN_RUNNING) return;
  found = 0;
  for (int index = 0; index < count && found < 3; ++index) {
    String name = WiFi.SSID(index);
    if (name.isEmpty()) continue;
    bool duplicate = false;
    for (int previous = 0; previous < found; ++previous) duplicate |= name == nearby[previous];
    if (!duplicate) nearby[found++] = name;
  }
  radioOff();
}

void draw(uint32_t now) {
  frame.fillScreen(TFT_BLACK);
  int pose = (now / 210) % 6;
  switch (ui.screen) {
    case Screen::Home: {
      companion(220, 320, pose);
      const auto date = M5.Rtc.getDateTime();
      clockSet = charm::validClock(date.date.year, date.time.hours, date.time.minutes);
      if (clockSet) {
        char clock[12];
        snprintf(clock, sizeof(clock), "%02d:%02d", date.time.hours, date.time.minutes);
        ascii(clock, center, 54);
      } else {
        label(TimeNotSet, center, 54);
      }
      micIcon();
      break;
    }
    case Screen::Sample: sample(); break;
    case Screen::Settings:
      companion(63, 102, pose);
      label(Settings, center, 126);
      item(183, -1);
      item(261, Language);
      item(339, TextSize);
      break;
    case Screen::Language:
      companion(50, 83, pose);
      label(Language, center, 106);
      for (int row = 0; row < 3; ++row) {
        int locale = ui.page * 3 + row;
        item(161 + row * 66, Native, locale == ui.language, locale);
      }
      if (ui.page) ascii("<", 160, 378);
      if (ui.page < 2) ascii(">", 306, 378);
      ascii(ui.page == 0 ? "1/3" : ui.page == 1 ? "2/3" : "3/3", center, 378, 2, pale);
      break;
    case Screen::Size:
      companion(63, 102, pose);
      label(TextSize, center, 126);
      for (int row = 0; row < 3; ++row) item(183 + row * 78, Small + row, row == ui.size);
      break;
    case Screen::WiFi:
      ascii("Wi-Fi  2.4 GHz", center, 76);
      label(ScanOnly, center, 118, mint);
      if (found <= 0) label(found < 0 ? Searching : Empty, center, 229);
      for (int row = 0; row < found; ++row) {
        frame.fillRoundRect(64, 149 + row * 65, 338, 54, 25, gray);
        String line = nearby[row];
        line.replace("\n", " ");
        line.replace("\r", " ");
        frame.setClipRect(75, 149 + row * 65, 316, 54);
        ascii(line.c_str(), center, 176 + row * 65, line.length() > 14 ? 1 : 2);
        frame.clearClipRect();
      }
      label(Back, center, 389, mint);
      break;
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
  int x = detail.x;
  int y = detail.y;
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
    else if (abs(x - startX) < 24 && abs(y - startY) < 24) ui.tap(startX, startY);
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
  persistent = prefs.begin("charm", false);
  if (persistent) {
    ui.language = prefs.getUChar("language", 0) % 9;
    ui.size = prefs.getUChar("size", 1) % 3;
  }
  draw(millis());
}

void loop() {
  static uint32_t lastDraw = 0, reported = 0;
  M5.update();
  uint32_t now = millis();
  const auto before = ui;
  const int oldCount = found;
  handleInput(now);
  if (ui.screen != before.screen) {
    if (before.screen == Screen::Level) stopMeter();
    if (before.screen == Screen::WiFi) {
      if (found < 0) radioOff();
      for (auto &name : nearby) name = "";
    }
    if (ui.screen == Screen::WiFi) scan();
    if (ui.screen == Screen::Level) metering = M5.Mic.begin();
  }
  if (persistent && ui.language != before.language) prefs.putUChar("language", ui.language);
  if (persistent && ui.size != before.size) prefs.putUChar("size", ui.size);
  if (ui.screen == Screen::WiFi) pollScan();
  if (ui.screen == Screen::Level) readLevel();
  if (ui.screen != before.screen || ui.page != before.page || oldCount != found ||
      now - lastDraw >= (ui.screen == Screen::Level ? 78u : 210u)) {
    draw(now);
    lastDraw = now;
  }
  if (now - reported >= 2500) {
    if (Serial) Serial.printf("charm: ready board=%d %dx%d touch=%d prefs=%d pet=%d screen=%d clock=%s\n",
      static_cast<int>(M5.getBoard()), M5.Display.width(), M5.Display.height(),
      M5.Touch.isEnabled(), persistent, hasPet,
      static_cast<int>(ui.screen), clockSet ? "set" : "unset");
    reported = now;
  }
  delay(6);
}
