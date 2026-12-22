#include "display_startup.h"
#include <cassert>

namespace {
void check(uint32_t start, uint32_t readyAt, uint32_t readMs, bool expected,
           uint32_t elapsed, unsigned probes) {
  uint32_t time = start;
  unsigned attempts = 0;
  const bool ready = charm::waitForDisplayExpander(
    [&] { return time; },
    [&] {
      assert(time - start < 2000);
      ++attempts;
      time += readMs;
      return time - start >= readyAt;
    },
    [&](uint32_t ms) {
      assert(ms > 0 && ms <= 5);
      time += ms;
    });
  assert(ready == expected);
  assert(time - start == elapsed);
  assert(attempts == probes);
}
}  // namespace

int main() {
  check(0, 0, 0, true, 0, 1);                    // Warm restart
  check(0, 680, 0, true, 680, 137);              // Late cold start
  check(0xffffff00u, 680, 0, true, 680, 137);    // Clock wrap
  check(0xffffff00u, 3000, 0, false, 2000, 400); // No response
  check(0, 3000, 2, false, 2000, 286);           // Short final sleep
  check(0, 3000, 2001, false, 2001, 1);          // No retry after a slow read
}
