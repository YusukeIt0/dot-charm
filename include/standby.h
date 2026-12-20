#pragma once
#include <stdio.h>
#include <time.h>

namespace charm {
// Same order as LOCALES in prepare.py. tm_wday starts on Sunday.
inline void standbyDate(char (&out)[40], const tm& local, unsigned language) {
  static const char* const days[][7] = {
    {"日", "月", "火", "水", "木", "金", "土"},
    {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"},
    {"일", "월", "화", "수", "목", "금", "토"},
    {"週日", "週一", "週二", "週三", "週四", "週五", "週六"},
    {"周日", "周一", "周二", "周三", "周四", "周五", "周六"},
    {"dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam."},
    {"So.", "Mo.", "Di.", "Mi.", "Do.", "Fr.", "Sa."},
    {"dom", "lun", "mar", "mer", "gio", "ven", "sab"},
    {"dom", "lun", "mar", "mié", "jue", "vie", "sáb"},
  };
  const int month = local.tm_mon + 1, day = local.tm_mday;
  const char* weekday = days[language][local.tm_wday];
  switch (language) {
    case 0: snprintf(out, sizeof(out), "%d月%d日（%s）", month, day, weekday); break;
    case 1: snprintf(out, sizeof(out), "%s, %d/%d", weekday, month, day); break;
    case 2: snprintf(out, sizeof(out), "%d월 %d일 (%s)", month, day, weekday); break;
    case 3:
    case 4: snprintf(out, sizeof(out), "%d月%d日 %s", month, day, weekday); break;
    case 6: snprintf(out, sizeof(out), "%s %d.%d.", weekday, day, month); break;
    default: snprintf(out, sizeof(out), "%s %02d/%02d", weekday, day, month); break;
  }
}

// A negative reading means that the power controller could not report a level.
inline int batteryWidth(int level) {
  if (level < 0 || level > 100) return -1;
  if (!level) return 0;
  int pixels = (level * 24 + 50) / 100;
  return pixels ? pixels : 1;
}
}  // namespace charm
