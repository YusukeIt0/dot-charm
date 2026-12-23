#pragma once
#include "image_cache.h"

namespace watchimage {
// Only the saved copy is lossy. Keep the received frame for the display.
size_t compressPicture(const Frame& frame, uint8_t* out, size_t limit);
Picture expandPicture(const uint8_t* data, size_t length);
} // namespace watchimage
