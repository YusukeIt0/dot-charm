#pragma once
#include "charm_zones.h"
#include <cstring>

namespace charm {
constexpr int zoneCount = sizeof(zones) / sizeof(zones[0]);
constexpr int regionCount = sizeof(regions) / sizeof(regions[0]);

inline int zoneFromName(const char* name) {
  if (!name) return -1;
  for (int i = 0; i < zoneCount; ++i) {
    if (strcmp(name, zones[i].name) == 0) return i;
  }
  return -1;
}

inline int offsetMinutes(int index, uint32_t utc) {
  if (index < 0 || index >= zoneCount) return 0;
  const Zone& zone = zones[index];
  int pos = zone.start;
  const int end = pos + zone.count;
  while (pos + 1 < end && changes[pos + 1].utc <= utc) ++pos;
  return changes[pos].minutes;
}

inline bool validEpoch(int64_t seconds) {
  return seconds >= 1735689600 && seconds <= INT32_MAX - 86400;
}
}  // namespace charm
