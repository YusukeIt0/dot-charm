#include "voice_codec.h"
#include <cassert>
#include <vector>

int main() {
  using namespace voice;
  std::vector<int16_t> pcm(samples);
  std::vector<uint8_t> output(samples * 2, 0xaa);
  VoiceChunk frame;
  assert(!frame.encode(pcm.data(), 0));
  assert(!frame.encode(pcm.data(), batch + chunk));
  assert(!frame.encode(pcm.data(), chunk - 1));
  assert(frame.encode(pcm.data(), batch) == 12);
  assert(!memcmp(frame.bytes, "005\r\n\x11\x11\x11\x11\x11\r\n", 12));
  assert(frame.encode(pcm.data(), chunk) == 8);
  assert(!memcmp(frame.bytes, "001\r\n\x11\r\n", 8));
  assert(!frame.commit(batch) && !frame.commit(samples+chunk) && !frame.commit(samples-1));
  const char end[] = "0\r\nX-Charm-Send: 10\r\n\r\n";
  assert(frame.commit(batch*2) == sizeof(end)-1 && !memcmp(frame.bytes, end, sizeof(end)-1));
  assert(!packVoice(pcm.data(), rate/5 - 1, output.data(), output.size()));
  assert(!packVoice(pcm.data(), samples + chunk, output.data(), output.size()));
  assert(!packVoice(pcm.data(), samples, nullptr, 0));
  assert(packVoice(pcm.data(), samples, output.data(), output.size()) == 1502);
  assert(output[0] == 220 && output[1] == 5 && output[1501] == 17);
  // Shared with the Go decoder. First block of ones, then nine silent blocks.
  for (size_t i = 0; i < chunk; ++i) pcm[i] = 1;
  assert(packVoice(pcm.data(), rate/5, output.data(), 6400) == 53);
  assert(output[0] == 10 && !output[1] && !output[2] && output[3] == 0xfc);
  for (int i = 4; i < 43; ++i) assert(output[i] == 255);
  assert(output[43] == 3);
  for (int i = 44; i < 53; ++i) assert(output[i] == 17);
  for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = i % 2 ? -32768 : 32767;
  auto original = pcm;
  assert(frame.encode(pcm.data(), batch) == sizeof(frame.bytes));
  assert(!memcmp(frame.bytes, "c85\r\n", 5));
  for (size_t i = 0; i < 5; ++i) {
    assert(frame.bytes[5 + i*641] == 16);
    assert(!memcmp(frame.bytes + 6 + i*641, pcm.data()+i*chunk, 640));
  }
  assert(!packVoice(pcm.data(), samples, output.data(), output.size()));
  assert(output[2] == 16 && pcm == original);
  // A long unary code close to the end must fall back without truncation.
  pcm[chunk-1] = 0;
  assert(packBlock(pcm.data(), output.data()) == 641);
  assert(!memcmp(pcm.data(), output.data()+1, 640));
}
