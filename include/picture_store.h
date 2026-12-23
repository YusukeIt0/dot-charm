#pragma once
#include "history.h"
#include "image_cache.h"
#include <cstddef>

namespace watchimage {
// Four visible pictures plus spare space for safe replacement and wear rotation.
// Keep this region independent of both application slots and the NVS journal.
constexpr size_t pictureStart = 0x842000, pictureSlots = 7, pictureBytes = 8192;
constexpr uint8_t pictureTag[] = {'D','C','P','I','C','0','1',0};

struct PictureRecord {
  uint8_t magic[8];
  uint32_t sequence, length;
  uint8_t owner[32], row[32], content[32], header[32];
  uint8_t pixels[pictureBytes - 144];
};
static_assert(sizeof(PictureRecord) == pictureBytes && pictureSlots > capacity, "picture slots");

// One scratch buffer in PSRAM. Never write on open, on a failed download,
// or when the journal or the pairing is unavailable.
class PictureStore {
  enum Kind { Unknown, Empty, Spare, Saved };
  struct Slot { Kind kind; uint32_t id; };
  Slot slots[pictureSlots] = {};
  uint8_t owner[32];
  PictureRecord record;
  size_t cursor = 0, limit = 0;
  bool ready = false;

  bool blank() const {
    const auto* bytes = reinterpret_cast<const uint8_t*>(&record);
    for (size_t i = 0; i < sizeof(record); ++i) if (bytes[i] != 0xff) return false;
    return true;
  }
  template<class Flash>
  bool owned(Flash& f) const {
    uint8_t sum[32];
    return !memcmp(record.magic, pictureTag, sizeof(pictureTag)) &&
        !memcmp(record.owner, owner, sizeof(owner)) && record.sequence &&
        record.length && record.length <= sizeof(record.pixels) &&
        f.digest(&record, offsetof(PictureRecord, header), sum) && !memcmp(record.header, sum, 32);
  }
  template<class Flash>
  bool complete(Flash& f) const {
    uint8_t sum[32];
    return f.digest(record.pixels, record.length, sum) && !memcmp(record.content, sum, 32);
  }
  template<class Flash>
  bool matches(Flash& f, const charm::History& h) const {
    size_t n;
    const auto* bytes = h.record(record.sequence, n);
    uint8_t sum[32];
    return bytes && f.digest(bytes, n, sum) && !memcmp(record.row, sum, 32);
  }
  // A power loss after the new write can leave an extra valid record.
  // Select by journal order, never by download or physical slot order.
  size_t trim() {
    size_t count = 0, oldest = pictureSlots;
    for (size_t i = 0; i < pictureSlots; ++i) {
      if (slots[i].kind != Saved) continue;
      if (oldest == pictureSlots || slots[i].id < slots[oldest].id) oldest = i;
      ++count;
    }
    if (count <= limit) return pictureSlots;
    slots[oldest].kind = Spare;
    return oldest;
  }

  // Never erase an unrecognized slot or a different pairing's data.
  template<class Flash>
  bool clearSpare(Flash& f, size_t i) {
    const Slot old = slots[i];
    if (old.kind != Spare) return false;
    slots[i] = {Unknown, 0};
    if (!f.read(i, record) || !owned(f) || record.sequence != old.id ||
        !f.erase(i) || !f.read(i, record) || !blank()) return false;
    slots[i] = {Empty, 0};
    return true;
  }

public:
  template<class Flash, class Decode>
  bool open(Flash& f, const uint8_t* identity, const charm::History& h, Cache& cache, Decode decode) {
    ready = false;
    if (!identity || !h.available()) return false;
    memcpy(owner, identity, sizeof(owner));
    size_t usable = 0;
    uint32_t newest = 0;
    for (size_t i = 0; i < pictureSlots; ++i) {
      if (!f.read(i, record)) return false;
      slots[i] = {Unknown, 0};
      if (blank()) slots[i].kind = Empty;
      else if (owned(f)) {
        slots[i] = {Spare, record.sequence};
        if (complete(f) && matches(f, h)) {
          slots[i].kind = Saved;
          if (record.sequence > newest) {
            newest = record.sequence;
            cursor = (i + 1) % pictureSlots;
          }
        }
      }
      if (slots[i].kind != Unknown) ++usable;
    }
    // Even with occupied sectors, reserve a slot for the next replacement.
    limit = std::min<size_t>(capacity, usable > 1 ? usable - 1 : usable);
    while (trim() < pictureSlots) {}
    for (size_t i = 0; i < pictureSlots; ++i) {
      if (slots[i].kind != Saved) continue;
      if (!f.read(i, record)) return false;
      if (owned(f) && record.sequence == slots[i].id && complete(f) && matches(f, h))
        cache.keep(record.sequence, decode(record.pixels, record.length));
    }
    ready = true;
    return true;
  }

  template<class Flash>
  bool save(Flash& f, const charm::History& h, uint32_t id, const uint8_t* pixels, size_t length) {
    if (!ready || !id || !pixels || !length || length > sizeof(record.pixels)) return false;
    size_t n, newer = 0, target = pictureSlots;
    const uint8_t* bytes = h.record(id, n);
    if (!bytes) return false;
    for (size_t j = 0; j < pictureSlots; ++j) {
      const size_t i = (cursor + j) % pictureSlots;
      const auto& slot = slots[i];
      if (slot.kind == Saved && slot.id == id) return false;
      if (slot.kind == Saved && slot.id > id) ++newer;
      if (target == pictureSlots && (slot.kind == Empty || slot.kind == Spare)) target = i;
    }
    if (newer >= capacity || target == pictureSlots) return false;
    cursor = (target + 1) % pictureSlots;
    if (slots[target].kind == Spare && !clearSpare(f, target)) return false;
    slots[target] = {Unknown, 0};
    if (!f.read(target, record) || !blank()) return false;
    memcpy(record.magic, pictureTag, sizeof(pictureTag));
    memcpy(record.owner, owner, sizeof(owner));
    record.sequence = id;
    record.length = length;
    memcpy(record.pixels, pixels, length);
    if (!f.digest(bytes, n, record.row) ||
        !f.digest(pixels, length, record.content) ||
        !f.digest(&record, offsetof(PictureRecord, header), record.header)) return false;
    uint8_t expected[32];
    memcpy(expected, record.header, sizeof(expected));
    if (!f.write(target, record) || !f.read(target, record) ||
        memcmp(expected, record.header, sizeof(expected)) || !owned(f) || !complete(f)) return false;
    slots[target] = {Saved, id};
    // Only retire an old picture once its replacement has passed read-back.
    const size_t retired = trim();
    if (retired < pictureSlots) clearSpare(f, retired);
    return true;
  }
};
} // namespace watchimage
