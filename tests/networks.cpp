#include "networks.h"
#include <cassert>
#include <cstdio>

using namespace charm;

namespace {
struct Storage {
  unsigned char bytes[972] = {};
  size_t length = 0;
  int writes = 0;
  bool full = false;

  size_t putBytes(const char* key, const void* value, size_t size) {
    assert(!strcmp(key, "network") && size == sizeof(bytes));
    ++writes;
    if (full) return 0;
    memcpy(bytes, value, size);
    length = size;
    return size;
  }
};

Network example(int id) {
  Network n;
  snprintf(n.ssid, sizeof(n.ssid), "test-%d", id);
  snprintf(n.password, sizeof(n.password), "sample-%d", id);
  return n;
}

void migration() {
  // Independent fixture for the original NVS layout, including field offsets.
  Storage storage;
  memcpy(storage.bytes, "test-0", 6);
  memcpy(storage.bytes + 33, "sample-0", 8);
  storage.length = 97;
  NetworkHistory history;
  assert(history.restore(storage.bytes, storage.length));
  assert(history.count() == 1 && history.find("test-0") == 0);
  assert(history.connected(storage, example(0)));
  assert(storage.writes == 0);
  storage.full = true;
  assert(!history.connected(storage, example(1)));
  assert(storage.length == 97 && history.count() == 1);
  storage.full = false;
  for (int i = 1; i < 10; ++i) assert(history.connected(storage, example(i)));
  assert(history.connected(storage, example(3)));

  // Simulate an application replacement with an untouched settings partition.
  NetworkHistory updated;
  assert(updated.restore(storage.bytes, storage.length));
  assert(updated.count() == 10);
  int order[] = {3, 9, 8, 7, 6, 5, 4, 2, 1, 0};
  for (int i = 0; i < 10; ++i) {
    Network expected = example(order[i]);
    assert(!memcmp(&expected, &updated[i], sizeof(expected)));
  }
  int writes = storage.writes;
  assert(updated.connected(storage, example(3)) && storage.writes == writes);

  Network replacement = example(1);
  strcpy(replacement.password, "changed-1");
  storage.full = true;
  Storage before = storage;
  assert(!updated.connected(storage, replacement));
  assert(!updated.connected(storage, example(10)));
  assert(!updated.forget(storage, "test-3"));
  assert(!memcmp(storage.bytes, before.bytes, storage.length));
  assert(updated.find("test-1") == 8 && updated.find("test-0") == 9);
  assert(!strcmp(updated[8].password, "sample-1"));
  storage.full = false;
  assert(updated.connected(storage, replacement));
  assert(updated.count() == 10 && !strcmp(updated[0].password, "changed-1"));
  assert(updated.connected(storage, example(10)));
  assert(updated.count() == 10 && updated.find("test-0") < 0);
  assert(updated.find("test-10") == 0 && updated.find("test-1") == 1);
  assert(updated.forget(storage, "test-3") && !updated.forget(storage, "test-3"));
  assert(history.restore(storage.bytes, storage.length));
  assert(history.count() == 9 && history.find("test-3") < 0);
  assert(history.find("test-9") == 2 && !strcmp(history[1].password, "changed-1"));
  for (size_t i = 2 + 9 * 97; i < storage.length; ++i) assert(storage.bytes[i] == 0);
  while (history.count()) assert(history.forget(storage, history[0].ssid));
  assert(updated.restore(storage.bytes, storage.length) && updated.count() == 0);
}

void invalidStorage() {
  Storage storage;
  NetworkHistory history;
  assert(!history.ready());
  assert(!history.restore(storage.bytes, 0));
  assert(!history.restore(storage.bytes, 97));
  assert(!history.restore(storage.bytes, 971));
  assert(!history.restore(nullptr, 97));
  NetworkList list;
  list.version = 2;
  assert(!history.restore(&list, sizeof(list)));
  list.version = 1;
  list.count = 11;
  assert(!history.restore(&list, sizeof(list)));
  list.count = 2;
  list.entries[0] = list.entries[1] = example(1);
  assert(!history.restore(&list, sizeof(list)));
  list.entries[1] = example(2);
  list.entries[1].password[63] = 'x';
  assert(!history.restore(&list, sizeof(list)));
  assert(!history.ready() && !history.connected(storage, example(4)));
  assert(!history.forget(storage, "test-1") && storage.writes == 0);
}

void boundaries() {
  Storage storage;
  NetworkHistory history;
  Network longest;
  memset(longest.ssid, 'n', 32);
  memset(longest.password, 'p', 63);
  assert(history.restore(&longest, 97));
  Network open = example(0);
  memset(open.password, 0, sizeof(open.password));
  assert(history.connected(storage, open));
  // Pin the on-flash version, count, field offsets and ordering independently.
  assert(storage.bytes[0] == 1 && storage.bytes[1] == 2);
  assert(!memcmp(storage.bytes + 2, &open, 97));
  assert(!memcmp(storage.bytes + 99, &longest, 97));
  assert(history.restore(storage.bytes, storage.length));
  NetworkScan scan;
  scan.start(history);
  scan.add(open.ssid, false, true);
  scan.add(longest.ssid, true, true);
  scan.finish();
  assert(scan.next(history) == -1);
  scan.start(history);
  scan.add(longest.ssid, false, true);
  scan.add(open.ssid, true, true);
  scan.finish();
  assert(scan.next(history) == 0 && scan.next(history) == 1);
  assert(history.restore(&longest, 97));
  assert(history.forget(storage, longest.ssid));
  assert(history.restore(storage.bytes, storage.length) && history.count() == 0);
}

void scanTiming() {
  int reads = 0;
  auto available = [&] { ++reads; return 13; };
  assert(scanCount(scanPending, 4404, available) == scanPending);
  assert(scanCount(scanPending, 5194, available) == scanPending);
  assert(scanCount(scanPending, 10000, available) == scanFailed);
  assert(scanCount(scanFailed, 3100, available) == scanFailed);
  assert(reads == 0);
  assert(scanCount(13, 5195, available) == 13 && reads == 1);
  assert(scanCount(0, 3515, [] { return 0; }) == 0);
  assert(scanCount(13, 3515, [] { return 0; }) == scanFailed);
  assert(scanCount(13, 3515, [] { return -1; }) == scanFailed);

  // A timed-out scan can lose its final event when Wi-Fi powers down.
  // A manual retry and the background reconnect must both recover.
  const uint32_t stoppedAt = 10000;
  assert(!canStartScan(scanPending, 10001, stoppedAt));
  assert(canStartScan(0, 10001, stoppedAt));
  assert(canStartScan(scanFailed, 10001, stoppedAt));
  assert(canStartScan(scanPending, 11000, stoppedAt));
  assert(canStartScan(scanPending, 60000, stoppedAt));
  assert(!canStartScan(scanPending, 0, UINT32_MAX - 500));
  assert(canStartScan(scanPending, 500, UINT32_MAX - 500));
}

void selection() {
  NetworkHistory history;
  Storage storage;
  assert(history.restore(nullptr, 0));
  for (int i = 0; i < 10; ++i) assert(history.connected(storage, example(i)));
  NetworkScan scan;
  scan.start(history);
  for (int i = 10; i < 60; ++i) scan.add(example(i).ssid, false, true);
  scan.add("test-1", false, true);
  scan.add("test-8", true, true);  // Open AP with a protected profile's name.
  scan.add("test-7", false, false);
  scan.add("test-5", false, true);
  scan.add("test-5", false, true);
  scan.add("test-3", true, true);
  scan.add("test-3", false, true);
  scan.finish();
  assert(scan.count == 46 && !strcmp(scan.rows[0].name, "test-8"));
  assert(!strcmp(scan.rows[5].name, "test-10"));
  assert(!scan.rows[41].visible && !strcmp(scan.rows[41].name, "test-9"));
  int writes = storage.writes;
  assert(scan.next(history) == 4);  // test-5, independent of scan order
  assert(scan.next(history) == 6);  // failed attempt, try test-3
  assert(scan.next(history) == 8);
  assert(scan.next(history) == -1);
  assert(storage.writes == writes && history.find("test-9") == 0);
  assert(history.connected(storage, history[6]));
  assert(history.find("test-3") == 0);
  scan.start(history);
  scan.finish();
  assert(scan.next(history) == -1 && scan.count == 10);
}
}  // namespace

int main() {
  migration();
  invalidStorage();
  boundaries();
  scanTiming();
  selection();
}
