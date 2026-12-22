#pragma once
#include <atomic>
#include <cstdint>

namespace watchnet {
// The Mac closes idle connections after 40 seconds. Never keep a socket
// alive with background traffic. A Wi-Fi change invalidates it immediately.
struct IdleWindow {
  uint32_t network = 0;
  uint32_t since = 0;
  bool valid(uint32_t now, uint32_t current) const {
    return network == current && now - since < 30000u;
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
