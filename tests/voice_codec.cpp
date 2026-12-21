#include "voice_codec.h"
#include <cassert>
#include <vector>

int main() {
  using namespace voice;
  std::vector<int16_t> pcm(samples);
  std::vector<uint8_t> output(samples * 2, 0xaa);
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
  assert(!packVoice(pcm.data(), samples, output.data(), output.size()));
  assert(output[2] == 16 && pcm == original);
  // A long unary code close to the end must fall back without truncation.
  pcm[chunk-1] = 0;
  assert(packBlock(pcm.data(), output.data()) == 641);
  assert(!memcmp(pcm.data(), output.data()+1, 640));
}
