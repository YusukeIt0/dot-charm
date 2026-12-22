#pragma once
#include "voice.h"
#include <cstdio>

namespace voice {
// Lossless mono PCM. Two little-endian bytes count complete 20 ms blocks.
// A block starts with its Rice parameter (0..14), 16 for raw or 17 for silence.
// The predictor resets at each block. Bits are packed least significant first.
inline uint32_t residual(int sample, int previous) {
  int delta = sample - previous;
  return delta < 0 ? uint32_t(-2 * delta - 1) : uint32_t(2 * delta);
}

inline size_t packBlock(const int16_t* pcm, uint8_t* out) {
  uint32_t sum = 0;
  int previous = 0;
  for (size_t i = 0; i < chunk; ++i) {
    sum += residual(pcm[i], previous);
    previous = pcm[i];
  }
  if (!sum) { out[0] = 17; return 1; }
  unsigned k = 0;
  while (k < 15 && (sum >> k) >= 2 * chunk) ++k;
  size_t bits = 0;
  if (k < 15) {
    memset(out + 1, 0, chunk * 2);
    previous = 0;
    for (size_t i = 0; i < chunk; ++i) {
      const uint32_t v = residual(pcm[i], previous);
      previous = pcm[i];
      bits += v >> k;
      if (bits + k + 1 > chunk * 16) { bits = chunk * 16; break; }
      uint32_t word = (1u | ((v & ((1u << k) - 1)) << 1)) << (bits % 8);
      uint8_t* dst = out + 1 + bits / 8;
      while (word) { *dst++ |= uint8_t(word); word >>= 8; }
      bits += 1 + k;
    }
    if (bits + 7 < chunk * 16) {
      out[0] = uint8_t(k);
      return 1 + (bits + 7) / 8;
    }
  }
  out[0] = 16;
  memcpy(out + 1, pcm, chunk * 2);
  return 1 + chunk * 2;
}

// One HTTP chunk per 100 ms, with up to five complete Rice or raw blocks.
constexpr size_t batch = 5 * chunk;
struct VoiceChunk {
  uint8_t bytes[5 + 5 * (1 + 2 * chunk) + 2];
  size_t encode(const int16_t* pcm, size_t count) {
    if (!count || count > batch || count % chunk) return 0;
    size_t n = 0;
    for (size_t i = 0; i < count; i += chunk) n += packBlock(pcm + i, bytes + 5 + n);
    // Three hex digits fit even the largest possible raw batch.
    snprintf(reinterpret_cast<char*>(bytes), 4, "%03x", unsigned(n));
    bytes[3] = bytes[5 + n] = '\r';
    bytes[4] = bytes[6 + n] = '\n';
    return n + 7;
  }
  size_t commit(size_t count) {
    if (count < rate / 5 || count > samples || count % chunk) return 0;
    return snprintf(reinterpret_cast<char*>(bytes), sizeof(bytes),
                    "0\r\nX-Charm-Send: %u\r\n\r\n", unsigned(count / chunk));
  }
};

// Keep the original recording untouched until the complete packet is smaller.
inline size_t packVoice(const int16_t* pcm, size_t count, uint8_t* out, size_t capacity) {
  if (!pcm || !out || count < rate / 5 || count > samples || count % chunk || capacity < 2) return 0;
  out[0] = uint8_t(count / chunk);
  out[1] = uint8_t((count / chunk) >> 8);
  size_t n = 2;
  for (size_t off = 0; off < count; off += chunk) {
    if (capacity - n < 1 + chunk * 2) return 0;
    n += packBlock(pcm + off, out + n);
  }
  return n < count * 2 ? n : 0;
}
}
