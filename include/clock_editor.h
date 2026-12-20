#pragma once
#include <algorithm>
#include <cstdlib>
#include <ctime>
#include "zone.h"

namespace charm {

inline int monthDays(int year, int month) {
  static const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  return days[month - 1] + (month == 2 && year % 4 == 0);
}

// Resolve an edited wall time against the same transition data used for display.
// Skip nonexistent spring-forward times. Prefer the current offset during a fold.
inline bool wallToUtc(const tm &wall, int id, time_t now, time_t &result) {
  int year = wall.tm_year + 1900, month = wall.tm_mon + 1;
  if (id < 0 || id >= zoneCount || year < 2025 || year > 2037 || month < 1 || month > 12 ||
      wall.tm_mday < 1 || wall.tm_mday > monthDays(year, month) ||
      wall.tm_hour < 0 || wall.tm_hour > 23 || wall.tm_min < 0 || wall.tm_min > 59 ||
      wall.tm_sec < 0 || wall.tm_sec > 59) return false;
  int days = wall.tm_mday - 1;
  for (int y = 2025; y < year; ++y) days += 365 + (y % 4 == 0);
  for (int m = 1; m < month; ++m) days += monthDays(year, m);
  int64_t local = 1735689600LL + days * 86400LL + wall.tm_hour * 3600 + wall.tm_min * 60 + wall.tm_sec;
  const auto &z = zones[id];
  int preferred = offsetMinutes(id, now);
  bool found = false;
  for (int i = z.start; i < z.start + z.count; ++i) {
    const auto &change = changes[i];
    int64_t candidate = local - 60 * change.minutes;
    if (!validEpoch(candidate) || candidate < change.utc ||
        (i + 1 < z.start + z.count && candidate >= changes[i+1].utc)) continue;
    result = static_cast<time_t>(candidate);
    if (change.minutes == preferred) return true;
    found = true;
  }
  return found;
}

inline int quickCity(int row, int zone) {
  // Keep a selected city outside the three shortcuts visible on the first page.
  if (row == 0 && zone >= 0 && zone < zoneCount &&
      zone != cities[1] && zone != cities[2]) return zone;
  return cities[row];
}

struct ClockEditor {
  tm value = {};
  bool date = false;
  void start(bool editDate, const tm &local) {
    date = editDate;
    value = local;
  }
  int x(int col) const {
    const int centers[] = {108, 243, 357};
    return date ? centers[col] : 163 + 140 * col;
  }
  int width(int col) const { return date ? (col == 0 ? 114 : 86) : 108; }
  int count() const { return date ? 3 : 2; }

  bool adjust(int px, int py) {
    int d = abs(py - 136) <= 31 ? 1 : abs(py - 272) <= 31 ? -1 : 0;
    if (!d) return false;
    int i = 0;
    while (i < count() && abs(px - x(i)) > width(i) / 2) ++i;
    if (i == count()) return false;
    if (!date) {
      if (i == 0) value.tm_hour = (value.tm_hour + d + 24) % 24;
      else value.tm_min = (value.tm_min + d + 60) % 60;
    } else {
      if (i == 0) value.tm_year = std::max(125, std::min(137, value.tm_year + d));
      if (i == 1) value.tm_mon = (value.tm_mon + d + 12) % 12;
      int days = monthDays(value.tm_year + 1900, value.tm_mon + 1);
      value.tm_mday = i == 2 ? (value.tm_mday - 1 + d + days) % days + 1 :
                              std::min(value.tm_mday, days);
    }
    return true;
  }

  tm apply(tm current) const {
    if (date) {
      current.tm_year = value.tm_year;
      current.tm_mon = value.tm_mon;
      current.tm_mday = value.tm_mday;
    } else {
      current.tm_hour = value.tm_hour;
      current.tm_min = value.tm_min;
      current.tm_sec = 0;
    }
    return current;
  }
};
}  // namespace charm
