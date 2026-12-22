#pragma once
#include "controls.h"

namespace charm {
constexpr int networkLimit = 10;
constexpr char networkKey[] = "network";

// The old value was one Network. Keep the same key so a removed entry cannot
// reappear on restart. Order is most recently connected first.
struct NetworkList {
  uint8_t version = 1, count = 0;
  Network entries[networkLimit];

  int find(const char* name) const {
    for (int i = 0; i < count; ++i)
      if (!strcmp(entries[i].ssid, name)) return i;
    return -1;
  }

  bool valid() const {
    if (version != 1 || count > networkLimit) return false;
    for (int i = 0; i < count; ++i)
      if (!entries[i].valid() || find(entries[i].ssid) != i) return false;
    return true;
  }
};
static_assert(sizeof(Network) == 97 && sizeof(NetworkList) == 972, "Review Wi-Fi migration");

class NetworkHistory {
  NetworkList list;
  bool loaded = false;

  template<class Store>
  bool commit(Store& store, NetworkList& next) {
    bool ok = store.putBytes(networkKey, &next, sizeof(next)) == sizeof(next);
    if (ok) list = next;
    clearBytes(&next, sizeof(next));
    return ok;
  }

 public:
  // Only a confirmed missing key may start an empty history. A legacy read
  // needs no flash write until a successful change or an explicit removal.
  bool restore(const void* bytes, size_t length) {
    NetworkList next;
    if (bytes && length == sizeof(Network)) {
      memcpy(&next.entries[0], bytes, length);
      next.count = 1;
    } else if (bytes && length == sizeof(next)) {
      memcpy(&next, bytes, length);
    } else if (bytes || length) {
      loaded = false;
      return false;
    }
    loaded = next.valid();
    if (loaded) list = next;
    clearBytes(&next, sizeof(next));
    return loaded;
  }

  bool ready() const { return loaded; }
  int count() const { return loaded ? list.count : 0; }
  int find(const char* name) const { return loaded ? list.find(name) : -1; }
  const Network& operator[](int i) const { return list.entries[i]; }

  template<class Store>
  bool connected(Store& store, const Network& network) {
    if (!loaded || !network.valid()) return false;
    int index = find(network.ssid);
    if (index == 0 && !strcmp(list.entries[0].password, network.password)) return true;
    NetworkList next = list;
    if (index < 0) {
      if (next.count < networkLimit) ++next.count;
      index = next.count - 1;
    }
    for (int i = index; i > 0; --i) next.entries[i] = next.entries[i - 1];
    next.entries[0] = network;
    return commit(store, next);
  }

  template<class Store>
  bool forget(Store& store, const char* name) {
    int index = find(name);
    if (index < 0) return false;
    NetworkList next = list;
    --next.count;
    for (int i = index; i < next.count; ++i) next.entries[i] = next.entries[i + 1];
    next.entries[next.count].clear();
    return commit(store, next);
  }
};

struct AccessPoint {
  char name[33] = {};
  bool open = false, supported = false, visible = false;
};

// Connected scans can take longer than the Arduino polling timeout. Only
// inspect the cached records after the driver's completion event.
constexpr int scanPending = -1, scanFailed = -2;
// Called only when there is no active scan. Allow a stopped scan's final
// event to drain, but do not require one after the radio has been shut down.
inline bool canStartScan(int reported, uint32_t now, uint32_t stoppedAt) {
  return reported != scanPending || now - stoppedAt >= 1000u;
}

template<class ReadCount>
int scanCount(int reported, uint32_t elapsed, ReadCount read) {
  if (reported == scanPending) return elapsed < 10000 ? scanPending : scanFailed;
  if (reported < 0) return scanFailed;
  int count = read();
  return count == reported ? count : scanFailed;
}

// Keep a slot for every known SSID even in a crowded scan. The menu has no
// credentials. Resolve selections by name, never by a changing history index.
struct NetworkScan {
  static constexpr int otherLimit = 36;
  AccessPoint rows[networkLimit + otherLimit];
  int count = 0, known = 0, cursor = 0;
  bool failed = false;

  void start(const NetworkHistory& history) {
    failed = false;
    cursor = 0;
    count = known = history.count();
    for (int i = 0; i < known; ++i) {
      rows[i] = AccessPoint{};
      strcpy(rows[i].name, history[i].ssid);
      rows[i].open = !history[i].password[0];
    }
  }

  void add(const char* name, bool open, bool supported) {
    if (!name[0] || strlen(name) > 32) return;
    int i = 0;
    while (i < count && strcmp(rows[i].name, name)) ++i;
    if (i == count) {
      if (count == known + otherLimit) return;
      ++count;
      rows[i] = AccessPoint{};
      strcpy(rows[i].name, name);
      rows[i].open = open;
    }
    auto& row = rows[i];
    row.visible = true;
    // A matching name on an open AP must not replace a protected profile.
    if (i < known && open != row.open) return;
    if (!row.supported) {
      row.open = open;
      row.supported = supported;
    }
  }

  void finish() {
    // Stable partition: in-range profiles, other results, then offline profiles.
    int pos = 0;
    for (int i = 0; i < count; ++i) {
      if (!rows[i].visible) continue;
      AccessPoint row = rows[i];
      for (int j = i; j > pos; --j) rows[j] = rows[j - 1];
      rows[pos++] = row;
    }
  }

  int next(const NetworkHistory& history) {
    while (cursor < count) {
      const auto& row = rows[cursor++];
      if (!row.visible || !row.supported) continue;
      int index = history.find(row.name);
      if (index >= 0 && row.open == !history[index].password[0]) return index;
    }
    return -1;
  }
};
}  // namespace charm
