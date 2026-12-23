#include "picture_store.h"
#include <cassert>
#include <map>
#include <vector>
#include <zlib.h>

using namespace watchimage;

struct Journal {
  std::map<uint32_t, std::vector<uint8_t>> rows;
  bool list(uint32_t* keys, size_t limit, size_t& count) {
    if (rows.size() > limit) return false;
    for (const auto& row : rows) keys[count++] = row.first;
    return true;
  }
  bool read(uint32_t id, void* out, size_t& size) {
    const auto& row = rows.at(id);
    if (row.size() > size) return false;
    size = row.size();
    memcpy(out, row.data(), size);
    return true;
  }
  bool write(uint32_t id, const uint8_t* data, size_t size) {
    rows[id].assign(data, data + size);
    return true;
  }
  bool erase(uint32_t id) { return rows.erase(id) == 1; }
};

struct Flash {
  PictureRecord slots[pictureSlots];
  bool cut = false, unreadable = false;
  Flash() { memset(slots, 0xff, sizeof(slots)); }
  bool read(size_t i, PictureRecord& r) {
    assert(i < pictureSlots);
    r = slots[i];
    return !unreadable;
  }
  bool erase(size_t i) {
    assert(i < pictureSlots);
    memset(&slots[i], 0xff, pictureBytes);
    return true;
  }
  bool write(size_t i, const PictureRecord& r) {
    assert(i < pictureSlots);
    memcpy(&slots[i], &r, cut ? offsetof(PictureRecord, pixels) + r.length / 2 : pictureBytes);
    return !cut;
  }
  bool digest(const void* data, size_t size, uint8_t* out) {
    // The host needs a checksum to detect damaged records, as in emoji.cpp.
    auto sum = crc32(0, static_cast<const Bytef*>(data), size);
    memset(out, 0, 32);
    memcpy(out, &sum, sizeof(sum));
    return true;
  }
};

static const uint8_t owner[32] = {1}, other[32] = {2};

// Use one RGB565 pixel per message to identify the restored image.
static Picture expand(const uint8_t* data, size_t size) {
  return decode(size, [&](uint8_t* out, size_t n) {
    if (n > size) return false;
    memcpy(out, data, n);
    data += n;
    size -= n;
    return true;
  }, malloc);
}

struct Boot {
  PictureStore store;
  Cache cache;
  bool open(Flash& flash, const charm::History& history, const uint8_t* pair = owner) {
    return store.open(flash, pair, history, cache, expand);
  }
  bool save(Flash& flash, const charm::History& history, uint8_t id) {
    const uint8_t data[] = {0, 1, 0, 1, id, 0};
    return store.save(flash, history, id, data, sizeof(data));
  }
  bool has(uint32_t id) const {
    auto* picture = cache.find(id);
    if (picture) assert(picture->pixels[0] == id);
    return picture != nullptr;
  }
};

int main() {
  Journal journal;
  charm::History history;
  Flash flash;
  assert(!Boot{}.open(flash, history));
  assert(history.restore(journal));
  assert(!Boot{}.open(flash, history, nullptr));
  flash.unreadable = true;
  assert(!Boot{}.open(flash, history));
  flash.unreadable = false;

  Boot initial;
  assert(initial.open(flash, history) && initial.cache.empty());
  assert(!initial.save(flash, history, 1));
  assert(history.append(journal, "show me", "first", 100));
  assert(initial.save(flash, history, 1));
  char followup[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
                    "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbshow me\0another";
  assert(history.receive(journal, followup, sizeof(followup)-1, 101) == charm::Admission::Stored);
  assert(initial.save(flash, history, 2));
  for (int i = 3; i <= 10; ++i) assert(history.append(journal, "q", "a", 100+i));
  assert(initial.save(flash, history, 4) && initial.save(flash, history, 5));

  // A reused sequence, a different delivery ID and a missing row all fail closed.
  Journal changed = journal;
  changed.rows[1][changed.rows[1].size()-2] = 'x';
  changed.rows[2][sizeof(charm::TurnHeader)] = 'c';
  changed.rows.erase(4);
  charm::History restored;
  assert(restored.restore(changed));
  Boot reused;
  assert(reused.open(flash, restored));
  assert(!reused.has(1) && !reused.has(2) && !reused.has(4) && reused.has(5));

  // An intact header permits recycling a damaged payload. Unknown sectors
  // leave only three usable slots, enough to rotate two recent pictures.
  Flash damaged = flash;
  for (auto& slot : damaged.slots) {
    if (slot.sequence == 2) slot.pixels[4] ^= 1;
    if (slot.sequence == 4) slot.row[0] ^= 1;
    if (slot.sequence == UINT32_MAX) slot.pixels[0] = 3; // Unknown nonblank data.
  }
  const Flash before = damaged;
  Boot foreign;
  assert(foreign.open(damaged, history, other) && foreign.cache.empty());
  assert(!foreign.save(damaged, history, 6));
  assert(!memcmp(before.slots, damaged.slots, sizeof(before.slots)));
  Boot recovery;
  assert(recovery.open(damaged, history));
  assert(recovery.has(1) && !recovery.has(2) && !recovery.has(4) && recovery.has(5));
  assert(recovery.save(damaged, history, 6));
  assert(recovery.save(damaged, history, 7));
  Boot reduced;
  assert(reduced.open(damaged, history) && reduced.has(6) && reduced.has(7));
  assert(!reduced.has(1) && !reduced.has(5));
  for (size_t i = 0; i < pictureSlots; ++i) {
    if (before.slots[i].sequence == 4 || before.slots[i].sequence == UINT32_MAX)
      assert(!memcmp(&before.slots[i], &damaged.slots[i], pictureBytes));
  }

  // Power loss halfway through the fifth picture preserves all four previous ones.
  flash.cut = true;
  assert(!initial.save(flash, history, 6));
  flash.cut = false;
  assert(restored.restore(journal));
  Boot reboot;
  assert(reboot.open(flash, restored));
  assert(reboot.has(1) && reboot.has(2) && reboot.has(4) && reboot.has(5) && !reboot.has(6));
  assert(!reboot.save(flash, restored, 2));
  assert(reboot.save(flash, restored, 6));
  Boot fifth;
  assert(fifth.open(flash, restored));
  assert(!fifth.has(1) && fifth.has(2) && fifth.has(4) && fifth.has(5) && fifth.has(6));
  for (const auto& slot : flash.slots) assert(slot.sequence != 1);
  assert(fifth.save(flash, restored, 7));
  assert(!fifth.save(flash, restored, 3)); // Delayed behind four newer images.
  for (int i = 8; i <= 10; ++i) assert(fifth.save(flash, restored, i));
  Boot latest;
  assert(latest.open(flash, restored));
  for (int i = 1; i <= 10; ++i) assert(latest.has(i) == (i >= 7));
}
