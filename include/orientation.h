#pragma once
#include <stdint.h>
#include "controls.h"
#include "interface.h"

namespace charm {
struct Orientation {
  bool inverted = false;
  static constexpr uint32_t settleMs = 280;
  uint32_t elapsed(uint32_t now) const { return now - since; }

  // Keep both touch calibration and the panel driver in physical coordinates.
  // Only the drawing canvas rotates. Its 180-degree transform is its own inverse.
  int coordinate(int value, int extent) const {
    return inverted ? extent - 1 - value : value;
  }
  struct Point { int x, y; };
  Point touch(const Alignment& alignment, int x, int y, int width, int height) const {
    return {coordinate(alignment.x(x), width), coordinate(alignment.y(y), height)};
  }
  Point target(int step, int width, int height) const {
    return {coordinate(Alignment::targetX(step), width), coordinate(Alignment::targetY(step), height)};
  }

  // Check interlocks on every loop, including taps shorter than one sample.
  bool due(uint32_t now, Screen screen, bool contact, bool button) {
    if (contact || button || screen == Screen::Level || screen == Screen::Calibrate) {
      pending = false;
      return false;
    }
    if (now - sampledAt < 50) return false;
    if (now - sampledAt > 180) pending = false;
    sampledAt = now;
    return true;
  }

  // On the C152, M5Unified reports about +1 g on X with the strap hole
  // at the top, and -1 g upright. Y runs across the screen.
  bool sample(float x, float y, float z) {
    const float length2 = x*x + y*y + z*z;
    const float opposite = inverted ? -x : x;
    // About 25 degrees off a flat surface is enough. Keep the previous
    // orientation near horizontal or when the watch is turned sideways.
    if (!(length2 >= 0.8f*0.8f && length2 <= 1.2f*1.2f &&
          opposite > 0 && x*x >= 0.18f * length2 && x*x > 1.44f * y*y)) {
      pending = false;
      return false;
    }
    float dx = x - baseX, dy = y - baseY, dz = z - baseZ;
    if (!pending || dx*dx + dy*dy + dz*dz > 0.18f*0.18f) {
      pending = true;
      readings = 1;
      since = sampledAt;
      baseX = x;
      baseY = y;
      baseZ = z;
      return false;
    }
    if (++readings < 4 || elapsed(sampledAt) < settleMs) return false;
    pending = false;
    inverted = !inverted;
    return true;
  }

 private:
  bool pending = false;
  uint8_t readings = 0;
  uint32_t sampledAt = 0, since = 0;
  float baseX = 0, baseY = 0, baseZ = 0;
};
}  // namespace charm
