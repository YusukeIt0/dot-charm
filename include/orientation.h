#pragma once
#include <stdint.h>
#include "controls.h"
#include "interface.h"

namespace charm {
struct Orientation {
  bool inverted = false;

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
    if (now - sampledAt < 80) return false;
    if (now - sampledAt > 250) pending = false;
    sampledAt = now;
    return true;
  }

  // Acceleration in g, with positive Y upright. Require a near-vertical
  // direction and a quiet second, not just two opposite readings a second apart.
  bool sample(float x, float y, float z) {
    const float length2 = x*x + y*y + z*z;
    const float opposite = inverted ? y : -y;
    if (!(length2 >= 0.8f*0.8f && length2 <= 1.2f*1.2f &&
          opposite > 0 && y*y >= 0.60f * length2)) {
      pending = false;
      return false;
    }
    float dx = x - baseX, dy = y - baseY, dz = z - baseZ;
    if (!pending || dx*dx + dy*dy + dz*dz > 0.18f*0.18f) {
      pending = true;
      since = sampledAt;
      baseX = x;
      baseY = y;
      baseZ = z;
      return false;
    }
    if (sampledAt - since < 1000) return false;
    pending = false;
    inverted = !inverted;
    return true;
  }

 private:
  bool pending = false;
  uint32_t sampledAt = 0, since = 0;
  float baseX = 0, baseY = 0, baseZ = 0;
};
}  // namespace charm
