#include "clock_editor.h"
#include <cassert>
#include <cstring>

using namespace charm;

static tm local(int year, int month, int day, int h, int m, int sec = 0) {
  tm t = {};
  t.tm_year = year - 1900;
  t.tm_mon = month - 1;
  t.tm_mday = day;
  t.tm_hour = h;
  t.tm_min = m;
  t.tm_sec = sec;
  return t;
}

int main() {
  int bkk = zoneFromName("Asia/Bangkok"), tokyo = zoneFromName("Asia/Tokyo");
  int singapore = zoneFromName("Asia/Singapore"), london = zoneFromName("Europe/London");
  assert(quickCity(0, bkk) == bkk && quickCity(1, bkk) == tokyo);
  assert(quickCity(0, tokyo) == bkk && quickCity(2, tokyo) == singapore);
  assert(quickCity(0, london) == london && quickCity(0, -1) == bkk);
  assert(!strcmp(cityNames[0][bkk], "バンコク") && !strcmp(cityNames[0][tokyo], "東京"));
  assert(!strcmp(cityNames[0][singapore], "シンガポール"));

  tm now = local(2028, 1, 31, 23, 59, 32);
  ClockEditor edit;
  edit.start(true, now);
  assert(!edit.adjust(178, 136) && !edit.adjust(108, 204));
  assert(!edit.adjust(108, 338) && !edit.adjust(357, 405));
  assert(edit.adjust(243, 136) && edit.value.tm_mon == 1 && edit.value.tm_mday == 29);
  assert(edit.adjust(108, 136) && edit.value.tm_mday == 28);
  assert(edit.adjust(357, 136) && edit.value.tm_mday == 1);
  assert(edit.adjust(357, 272) && edit.value.tm_mday == 28);
  tm changed = edit.apply(local(2028, 2, 1, 0, 1, 9));
  assert(changed.tm_year == 129 && changed.tm_mon == 1 && changed.tm_mday == 28);
  assert(changed.tm_hour == 0 && changed.tm_min == 1 && changed.tm_sec == 9);
  assert(now.tm_mday == 31 && now.tm_mon == 0); // No writes until confirmation.
  edit.start(false, now);
  assert(edit.adjust(163, 136) && edit.adjust(303, 136));
  assert(edit.value.tm_hour == 0 && edit.value.tm_min == 0);
  assert(!edit.adjust(233, 136) && !edit.adjust(303, 304));
  assert(edit.adjust(163, 272) && edit.adjust(303, 272));
  changed = edit.apply(local(2028, 2, 1, 0, 1, 9));
  assert(changed.tm_hour == 23 && changed.tm_min == 59 && changed.tm_sec == 0);
  assert(changed.tm_mday == 1 && changed.tm_mon == 1);

  time_t utc;
  assert(wallToUtc(local(2026, 12, 21, 14, 30), bkk, 0, utc));
  time_t inTokyo;
  assert(wallToUtc(local(2026, 12, 21, 16, 30), tokyo, utc, inTokyo) && utc == inTokyo);
  assert(!wallToUtc(local(2026, 2, 29, 0, 0), bkk, utc, inTokyo));
  assert(!wallToUtc(local(2026, 3, 29, 1, 30), london, utc, inTokyo));
  assert(wallToUtc(local(2026, 10, 25, 1, 30), london, 1792889999, utc));
  assert(utc == 1792888200);
  assert(wallToUtc(local(2026, 10, 25, 1, 30), london, 1792890000, utc));
  assert(utc == 1792891800);
  assert(!wallToUtc(now, -1, 0, utc));
  assert(!wallToUtc(local(2038, 1, 1, 0, 0), 0, 0, utc));

  // Round trips include unusual offsets and both sides of each transition.
  for (int id = 0; id < zoneCount; ++id) {
    auto z = zones[id];
    for (int i = z.start; i < z.start + z.count; ++i) {
      for (int delta : {-1, 0, 86400}) {
        time_t t = int64_t(changes[i].utc) + delta;
        if (t < 1735776000 || t >= 2145830400) continue;
        time_t wall = t + offsetMinutes(id, t) * 60;
        tm value;
        assert(gmtime_r(&wall, &value));
        assert(wallToUtc(value, id, t, utc) && utc == t);
      }
    }
  }
}
