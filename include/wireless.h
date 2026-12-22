#pragma once
#include "watch_build.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace wireless {
constexpr uint32_t build = CHARM_WATCH_BUILD;
constexpr size_t slotSize = 0x170000;
constexpr uint32_t first = 0xa10000, second = first + slotSize, profileAt = second + slotSize;
constexpr size_t artSize = 13 * 192 * 208 * 2;
constexpr uint32_t profileSize = 0x100000;
static_assert(profileAt + profileSize == 0xdf0000 && artSize + 4096 <= profileSize, "migration boundary");
struct Credentials {
  char host[256], root[1024], certificate[1024], key[512];
};
struct Profile {
  char magic[8];
  uint32_t language, artLength;
  uint8_t verificationKey[65], reserved[15], artDigest[32];
  Credentials credentials;
  uint8_t unused[1120], checksum[32];
};
static_assert(sizeof(Profile) == 4096 && offsetof(Profile, credentials) == 128, "profile format");
struct Manifest {
  char magic[8];
  uint32_t version, size;
  uint8_t font[16], hash[32];
};
static_assert(sizeof(Manifest) == 64, "signed header");
inline bool compatible(const Manifest& m, const uint8_t* font) {
  return !memcmp(m.magic, "DCC152A1", 8) && !memcmp(m.font, font, 16) &&
         m.version && m.size >= 1024 && m.size <= slotSize;
}
inline bool imageMatches(const uint8_t* image, size_t n, const uint8_t* stamp, uint32_t version) {
  if (n < 32 || image[0] != 0xe9 || image[12] != 9 || image[13] != 0 || version <= build) return false;
  bool found = false;
  for (size_t i = 0; i+20 <= n; ++i) {
    if (image[i] != stamp[0] || memcmp(image+i, stamp, 16)) continue;
    uint32_t value;
    memcpy(&value, image+i+16, 4);
    if (found || value != version) return false;
    found = true;
  }
  return found;
}
inline bool safeSlot(uint32_t active, uint32_t target, uint32_t capacity) {
  return capacity == slotSize && ((active == first && target == second) || (active == second && target == first));
}
inline bool enoughPower(int percent, bool charging) {
  return percent >= 0 && percent <= 100 && (percent >= 35 || (charging && percent >= 15));
}
enum State : uint8_t { Idle, Checking, Available, Current, Charging, Busy, Failed, Installing, Restart, Recovered, Updated };
inline bool retryScreen(State s, bool fromMac, bool onUpdate, bool idle) {
  return fromMac && onUpdate && idle && (s == Failed || s == Charging);
}
enum BootAction { Continue, Confirm, RollBack };
inline BootAction startup(bool pending, bool healthy) {
  return !pending ? Continue : healthy ? Confirm : RollBack;
}

// The bootloader keeps the rejected slot marked invalid across restarts.
// Record one notice per trial without touching any user preference.
template<class Store>
bool firstRecovery(Store& notes) {
  return !notes.getBool("reported", false) && notes.putBool("reported", true);
}

template<class Store>
void newTrial(Store& notes) {
  if (notes.getBool("reported", false)) notes.remove("reported");
}

// Never defer a command until after the wearer finishes using the watch.
struct Request {
  uint32_t version = 0, since = 0, lifetime = 0;
  void receive(uint32_t build, uint32_t now, uint32_t remaining = 60000) {
    version = build;
    since = now;
    lifetime = remaining < 60000 ? remaining : 60000;
  }
  bool pending() const { return version != 0; }
  bool consume(uint32_t offer, uint32_t now, bool idle) {
    const bool start = idle && version && offer == version && now - since < lifetime;
    version = 0;
    return start;
  }
};

// While an offer exists, keep retry delays short enough for another
// delivery attempt. A successful paired request immediately clears backoff.
struct ListenSchedule {
  uint32_t next = 0;
  unsigned errors = 0;
  void reset(uint32_t now) { errors = 0; next = now; }
  void failed(uint32_t now) {
    if (errors < 3) ++errors;
    next = now + (1000u << errors);
  }
  bool due(uint32_t now) const { return int32_t(now - next) >= 0; }
};

struct Announce {
  uint32_t last = 0;
  bool changed(uint32_t version) {
    if (version == last) return false;
    last = version;
    return version != 0;
  }
};

// The only operation that changes the next boot is select(), after read-back.
template<class Slot>
State stage(Slot& slot, uint8_t* data, size_t n) {
  if (!slot.powered()) return Charging;
  if (!n || n > slotSize || !slot.start(n)) return Failed;
  for (size_t off = 0; off < n; off += 4096) {
    const size_t count = n - off > 4096 ? 4096 : n - off;
    if (!slot.powered() || !slot.write(data + off, count)) {
      slot.abort();
      return slot.powered() ? Failed : Charging;
    }
    slot.progress(off + count, n);
  }
  if (!slot.finish() || !slot.verify(data, n)) return Failed;
  if (!slot.powered()) return Charging;
  return slot.select() ? Restart : Failed;
}
#ifdef CHARM_WIRELESS
extern Profile profile;
extern const uint16_t* fallback;
bool begin();
void booted(bool healthy);
State state();
int progress();
bool working();
void check(bool online, bool busy);
void install(bool online, bool busy);
bool canRetry(bool onUpdate, bool idle);
void poll(bool online, bool busy, bool atHome, bool retry);
uint32_t runningBuild();
uint32_t offer();
bool remote(uint32_t version, uint32_t remaining, uint64_t ticket);
const char* contact(bool home);
int message(const char* stage, uint32_t version, uint64_t ticket);
void leave();
#endif
}
