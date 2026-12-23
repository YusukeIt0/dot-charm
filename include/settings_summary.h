#pragma once
#include "typeface.h"

namespace charm {
constexpr const char* vibrationTitle[] = {
  "新着時の振動", "Vibration", "새 메시지 진동", "新訊息震動", "新消息振动",
  "Vibreur", "Vibration", "Vibrazione", "Vibración"
};

struct DisplayCopy {
  const char *title, *autoOff, *choices[4];
};
constexpr DisplayCopy displayCopy[] = {
  {"画面", "自動消灯", {"30秒", "1分", "3分", "消灯しない"}},
  {"Display", "Auto-off", {"30 sec", "1 min", "3 min", "Never"}},
  {"화면", "자동 꺼짐", {"30초", "1분", "3분", "안 함"}},
  {"螢幕", "自動關閉", {"30 秒", "1 分鐘", "3 分鐘", "永不"}},
  {"屏幕", "自动息屏", {"30 秒", "1 分钟", "3 分钟", "永不"}},
  {"Écran", "Veille auto", {"30 s", "1 min", "3 min", "Jamais"}},
  {"Display", "Display aus", {"30 Sek.", "1 Min.", "3 Min.", "Nie"}},
  {"Schermo", "Spegnimento", {"30 s", "1 min", "3 min", "Mai"}},
  {"Pantalla", "Apagado auto.", {"30 s", "1 min", "3 min", "Nunca"}}
};

// Compact values for the date and time row, in tools/prepare.py locale order.
inline const char* clockMode(unsigned locale, bool automatic) {
  static const char* const modes[][2] = {
    {"手動", "自動"}, {"Manual", "Auto"}, {"수동", "자동"},
    {"手動", "自動"}, {"手动", "自动"}, {"Manuel", "Auto"},
    {"Manuell", "Auto"}, {"Manuale", "Auto"}, {"Manual", "Auto"}
  };
  return modes[locale][automatic];
}

struct SettingsText {
  static constexpr int left = 120, right = 358, gap = 12;
  static constexpr int switchX = 348, switchLabelWidth = switchX - 36 - gap - left;
  static constexpr int available = right - left - gap;
  static constexpr int titlePx = 26, valuePx = 24;
  int titleSize = titlePx, valueSize = valuePx, titleWidth, valueWidth;

  // Keep both strings readable when a translation needs more room.
  SettingsText(Typeface& font, unsigned locale, const char* title, const char* value) {
    for (;;) {
      titleWidth = font.measure(title, locale, titleSize, 0).width;
      valueWidth = font.measure(value, locale, valueSize, 0).width;
      if (titleWidth + valueWidth <= available || titleSize == 16) break;
      --titleSize;
      if (valueSize > 16) --valueSize;
    }
  }
};

// An SSID has at most 32 bytes. Only shorten the display copy, at a UTF-8
// boundary, leaving room for the ellipsis at the normal value size.
inline void networkSummary(char (&out)[36], const char* name, Typeface& font, unsigned locale) {
  size_t n = 0;
  while (n < 32 && name[n]) {
    unsigned char c = name[n];
    out[n++] = c < 32 || c == 127 ? ' ' : c;
  }
  out[n] = 0;
  const int width = SettingsText::available - font.measure("Wi-Fi", locale, SettingsText::titlePx, 0).width;
  while (n) {
    const int measured = font.measure(out, locale, SettingsText::valuePx, 0).width;
    if (!measured) out[0] = 0;
    if (measured <= width) break;
    do { --n; } while (n && (out[n] & 0xc0) == 0x80);
    memcpy(out + n, "…", sizeof("…"));
  }
}
}  // namespace charm
