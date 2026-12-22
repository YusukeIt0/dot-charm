#pragma once
#include <algorithm>
#include <stdint.h>

namespace charm {
// A 320 px square, including its corners, fits inside the 466 px circle.
// Use the same pixels for both sizes. Never crop a portrait or panorama.
struct ImageRect {
  int x, y, w, h;

  static ImageRect fit(int width, int height, int side, int cx, int cy) {
    const int longest = std::max(width, height);
    const int w = std::max(1, width * side / longest);
    const int h = std::max(1, height * side / longest);
    return {cx - w / 2, cy - h / 2, w, h};
  }

  template<class Pixel, class Draw>
  void paint(const uint16_t* pixels, int width, int height, Draw draw) const {
    Pixel line[320];
    for (int row = 0; row < h; ++row) {
      const auto* source = pixels + (row * height / h) * width;
      for (int col = 0; col < w; ++col) line[col] = source[col * width / w];
      draw(x, y + row, w, line);
    }
  }
};

// A drag that ends back where it started is still a drag. A new message
// arriving under a held finger must not turn that touch into an open action.
struct ImageTap {
  uint32_t target = 0;
  int x = 0, y = 0;
  void begin(uint32_t id, int px, int py) { target = id; x = px; y = py; }
  void move(int px, int py) {
    if (px < x-10 || px > x+10 || py < y-10 || py > y+10) target = 0;
  }
  bool end(uint32_t id, int px, int py) {
    move(px, py);
    bool tapped = target && id == target;
    target = 0;
    return tapped;
  }
};
}  // namespace charm
