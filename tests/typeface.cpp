#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>
#include <zlib.h>
#include "typeface.h"
#include "settings_summary.h"
#include "standby.h"
#include "charm_assets.h"
#include "zone.h"

using namespace charm;
static size_t decode(uint8_t *out, size_t capacity, const uint8_t *data, size_t size) {
  uLongf n = capacity;
  return uncompress(out, &n, data, size) == Z_OK ? n : 0;
}

int main() {
  std::ifstream file(".runtime/font.bin", std::ios::binary);
  std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
  std::vector<uint8_t> cache(Typeface::cacheBytes);
  Typeface font;
  assert(bytes.size() == fontBytes);
  assert(!font.begin(bytes.data(), fontBytes - 1, cache.data(), decode));
  bytes[0] ^= 1;
  assert(!font.begin(bytes.data(), fontBytes, cache.data(), decode));
  bytes[0] ^= 1;
  assert(font.begin(bytes.data(), fontBytes, cache.data(), decode));
  Glyph g;
  for (unsigned gid = 0; gid < glyphCount; ++gid) assert(font.load(gid, g));
  assert(!font.load(glyphCount, g));
  for (unsigned c = 32; c < 127; ++c) assert(font.lookup(c, 0));
  for (unsigned c : {0x30, 0x41, 0x8a2d, 0x20bb7, 0xd55c, 0x25a1}) {
    unsigned id = font.lookup(c, 0);
    assert(id && font.load(id, g) && g.width && g.height);
  }
  assert(font.lookup(0x9aa8, 0) != font.lookup(0x9aa8, 4));
  assert(font.lookup(0x9aa8, 3) != font.lookup(0x9aa8, 4));
  assert(font.lookup(0x20bb7, 0) && !font.lookup(0x10ffff, 0));
  assert(font.lookup(0x4fae, 0, selector(0xfe00)) != font.lookup(0x4fae, 0));
  assert(selector(0xe0100) == 17 && selector(0xe01ef) == 256);
  const char *bad = "\xf0\x9f" "A\xe0\x80\x80\xed\xa0\x80\xf4\x90\x80\x80";
  assert(nextChar(bad) == 0xfffd && nextChar(bad) == 'A');
  for (int i = 0; i < 3; ++i) assert(nextChar(bad) == 0xfffd);
  assert(!*bad);
  const char *truncated = "\xe3";
  assert(nextChar(truncated) == 0xfffd && !*truncated);
  auto check = [&](const char *text, int locale, int px, int limit) {
    Line line = font.measure(text, locale, px, limit);
    if (line.width > limit) fprintf(stderr, "overflow %s %d/%d\n", text, line.width, limit);
    assert(line.width <= limit && line.height > 0);
    unsigned count = 0;
    font.paint(text, locale, line, line.width / 2, line.height / 2, [&](int x, int y, int w) {
      assert(x >= 0 && x < line.width && y >= 0 && y < line.height);
      assert(w > 0 && w <= 15);
      ++count;
    });
    assert(count);
    return line;
  };
  static_assert(sizeof(displayCopy) / sizeof(displayCopy[0]) == 9, "display locales");
  for (int locale = 0; locale < 9; ++locale) {
    const auto& copy = labels[locale];
    auto row = [&](const char* title, const char* value) {
      SettingsText fit(font, locale, title, value);
      assert(fit.titleSize >= 16 && fit.valueSize >= 16);
      assert(fit.titleWidth + fit.valueWidth <= SettingsText::available);
      assert(fit.titleWidth && fit.valueWidth);
      assert(check(title, locale, fit.titleSize, fit.titleWidth + 1).size == fit.titleSize);
      assert(check(value, locale, fit.valueSize, fit.valueWidth + 1).size == fit.valueSize);
      for (const char* p = value; *p;) assert(font.lookup(nextChar(p), locale));
    };
    const char* vibration = vibrationTitle[locale];
    for (const char* p = vibration; *p;) assert(font.lookup(nextChar(p), locale));
    auto knob = check(vibration, locale, SettingsText::titlePx, SettingsText::switchLabelWidth);
    assert(knob.size >= 20 && knob.height < 40);
    const auto& display = displayCopy[locale];
    for (const char* label : {display.title, display.autoOff}) {
      for (const char* p = label; *p;) assert(font.lookup(nextChar(p), locale));
      assert(check(label, locale, 30, 280).size == 30);
    }
    assert(check(display.title, locale, SettingsText::titlePx, SettingsText::available).size ==
           SettingsText::titlePx);
    for (const char* choice : display.choices) {
      row(display.autoOff, choice);
      assert(check(choice, locale, 27, 240).size == 27);
    }
    row(copy[2].text, copy[0].text);
    for (int size = 0; size < 3; ++size) row(copy[3].text, copy[4 + size].text);
    for (bool automatic : {false, true}) row(copy[22].text, clockMode(locale, automatic));
    row("Wi-Fi", copy[24].text);
    row("Wi-Fi", copy[29].text);
    char name[36];
    networkSummary(name, "\r\n", font, locale);
    assert(!*name);
    networkSummary(name, "Home 100%\n", font, locale);
    assert(!strcmp(name, "Home 100% "));
    for (const char* ssid : {"ABCDEFGHIJKLMNOPQRSTUVWXYZ012345", "東京駅前公衆無線接続", "𠮷𠮷𠮷𠮷𠮷𠮷𠮷𠮷"}) {
      networkSummary(name, ssid, font, locale);
      const char* end = strstr(name, "…");
      assert(end && end > name && !strcmp(end, "…") && !strncmp(name, ssid, end - name));
      const char* p = name;
      while (*p) assert(nextChar(p) != 0xfffd);
      assert(SettingsText(font, locale, "Wi-Fi", name).valueSize == SettingsText::valuePx);
      row("Wi-Fi", name);
    }
    tm local = {};
    local.tm_mon = 11;
    local.tm_mday = 21;
    for (int day = 0; day < 7; ++day) {
      local.tm_wday = day;
      char date[40];
      standbyDate(date, local, locale);
      if (locale == 0 && day == 1) assert(strcmp(date, "12月21日（月）") == 0);
      if (locale == 0 && day == 0) assert(strcmp(date, "12月21日（日）") == 0);
      const char* p = date;
      while (*p) assert(font.lookup(nextChar(p), locale));
      auto line = check(date, locale, 28, 280);
      assert(line.size == 28 && line.height <= 36);
    }
    for (auto name : cityNames[locale]) {
      assert(*name);
      while (*name) assert(font.lookup(nextChar(name), locale));
    }
    for (auto &label : labels[locale]) {
      const char *p = label.text;
      while (*p) assert(font.lookup(nextChar(p), locale));
      auto line = check(label.text, locale, label.size, label.limit);
      assert(line.height <= 42);
    }
    for (int i : {8, 9, 18, 19, 20, 21}) {
      const auto &l = labels[locale][i];
      assert(font.measure(l.text, locale, l.size, l.limit).size == l.size);
    }
  }
  for (int px : {26, 30, 34}) {
    check("髙﨑𠮷鷗鬱", 0, px, 300);
    check("A\xf4\x8f\xbf\xbf" "B", 0, px, 300);
    auto missing = check("\xf4\x8f\xbf\xbf", 0, px, 300);
    auto square = check("□", 0, px, 300);
    assert(missing.width == square.width && missing.height == square.height);
  }
  for (int c = 33; c < 127; ++c) {
    char key[] = {char(c), 0};
    Line line = check(key, 0, 30, 44);
    int y = Typeface::keyCenterY(line, 0) - line.height / 2;
    assert(y >= -23 && y + line.height <= 23);
  }
  for (const char* t : {"00:00", "10:08", "11:11", "23:59"}) {
    auto clock = check(t, 0, 80, 340);
    assert(clock.size == 80 && clock.height <= 72);
  }
  check("Wi-Fi  2.4 GHz", 0, 30, 262);
  for (const char *key : {"ABC", "abc", "123", "#+="}) check(key, 0, 26, 86);
  // Corruption is bounded even if the stored ID matches.
  bytes[fontIndex + 4] = bytes[fontIndex + 5] = bytes[fontIndex + 6] = bytes[fontIndex + 7] = 255;
  assert(font.begin(bytes.data(), fontBytes, cache.data(), decode));
  assert(!font.load(0, g));
  puts("OK: complete font, localized labels, sizes, UTF-8, bounds and corrupt input");
  return 0;
}
