#include <Arduino.h>
#include <algorithm>
#include <img_converters.h>
#include "picture_codec.h"

namespace watchimage {
namespace {
struct Output {
  uint8_t* bytes;
  size_t limit, used;
  bool overflow;
};

size_t writeJpeg(void* arg, size_t index, const void* data, size_t n) {
  auto& out = *static_cast<Output*>(arg);
  if (!n) return 0;
  // The encoder can keep calling even when the previous write failed.
  if (out.overflow || !data || index != out.used || n > out.limit - out.used) {
    out.overflow = true;
    return 0;
  }
  memcpy(out.bytes + index, data, n);
  out.used += n;
  return n;
}

struct Input {
  const uint8_t* bytes;
  size_t length;
  Frame& frame;
  size_t written;
};

size_t readJpeg(void* arg, size_t index, uint8_t* buf, size_t n) {
  auto& in = *static_cast<Input*>(arg);
  if (index > in.length || n > in.length - index) return 0;
  if (buf) memcpy(buf, in.bytes + index, n); // A null buffer requests a skip.
  return n;
}

bool writePixels(void* arg, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t* rgb) {
  auto& in = *static_cast<Input*>(arg);
  Frame& frame = in.frame;
  if (!rgb) {
    if (x || y) return true; // End of image.
    if (!w || !h || w > side || h > side) return false;
    frame.width = w;
    frame.height = h;
    return true;
  }
  if (!w || !h || x + w > frame.width || y + h > frame.height) return false;
  for (int row = y; row < y + h; ++row) {
    uint16_t* dst = frame.pixels + row * frame.width + x;
    for (int col = 0; col < w; ++col, rgb += 3)
      dst[col] = ((rgb[0] & 0xf8) << 8) | ((rgb[1] & 0xfc) << 3) | (rgb[2] >> 3);
  }
  in.written += w * h;
  return true;
}
} // namespace

size_t compressPicture(const Frame& frame, uint8_t* out, size_t limit) {
  const int w = frame.width, h = frame.height;
  if (!out || !limit || w <= 0 || h <= 0 || w > int(side) || h > int(side)) return 0;
  auto* pixels = static_cast<uint16_t*>(ps_malloc(2 * w * h));
  if (!pixels) return 0;
  struct Step { int edge, quality; };
  constexpr Step steps[] = {{320, 80}, {240, 65}, {176, 52}, {128, 40}, {96, 32}};
  const int longest = w > h ? w : h;
  size_t length = 0;
  for (const auto& step : steps) {
    const int edge = longest < step.edge ? longest : step.edge;
    const int width = std::max(1, (w * edge + longest / 2) / longest);
    const int height = std::max(1, (h * edge + longest / 2) / longest);
    // Sample the original each time. The camera encoder expects high byte first.
    for (int y = 0; y < height; ++y) {
      const int row = (2 * y + 1) * h / (2 * height) * w;
      for (int x = 0; x < width; ++x) {
        const int col = (2 * x + 1) * w / (2 * width);
        pixels[y * width + x] = __builtin_bswap16(frame.pixels[row + col]);
      }
    }
    Output dest{out, limit, 0, false};
    if (fmt2jpg_cb(reinterpret_cast<uint8_t*>(pixels), 2 * width * height, width, height,
                   PIXFORMAT_RGB565, step.quality, writeJpeg, &dest) && !dest.overflow &&
        dest.used >= 4 && out[dest.used - 2] == 0xff && out[dest.used - 1] == 0xd9) {
      length = dest.used;
      break;
    }
  }
  charm::clearBytes(pixels, 2 * w * h);
  free(pixels);
  return length;
}

Picture expandPicture(const uint8_t* data, size_t length) {
  if (!data || length < 4 || data[0] != 0xff || data[1] != 0xd8 ||
      data[length - 2] != 0xff || data[length - 1] != 0xd9) return {};
  auto* memory = ps_malloc(sizeof(Frame));
  if (!memory) return {};
  Picture picture(new (memory) Frame);
  picture->width = picture->height = 0;
  Input src{data, length, *picture, 0};
  if (esp_jpg_decode(length, JPG_SCALE_NONE, readJpeg, writePixels, &src) != ESP_OK ||
      !src.written || src.written != size_t(picture->width * picture->height)) return {};
  return picture;
}
} // namespace watchimage
