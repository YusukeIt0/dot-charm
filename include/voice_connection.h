#pragma once
#include <atomic>
#include <cstdint>

namespace watchnet {
// Give the scheduled Pet task time to replace the shared connection before
// background expiry can claim its slot. The Mac waits another five seconds.
constexpr uint32_t petIntervalMs = 5u * 60u * 1000u;
constexpr uint32_t idleLimitMs = petIntervalMs + 5000u;
struct IdleWindow {
  uint32_t network = 0;
  uint32_t since = 0;
  bool valid(uint32_t now, uint32_t current) const {
    return network == current && now - since < idleLimitMs;
  }
};

inline bool retryProbe(bool reused, int status, bool stopped) {
  return reused && status == 0 && !stopped;
}

// Only the task that claimed the shared slot may read or modify its handle
// and callback storage. A concurrent request can use a private connection.
class Slot {
  std::atomic<bool> busy{false};
public:
  bool claim() { return !busy.exchange(true); }
  void release() { busy = false; }
};
}
