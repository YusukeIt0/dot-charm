#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace voice {
constexpr size_t chunk = 320, samples = 16000 * 30;
constexpr size_t maxQuestion = 4096, maxAnswer = 16384;
enum State { Idle, Sending, Waiting, Offline, NoSpeech, Unavailable, SaveFailed, Microphone, Limit };
inline bool active(State s) { return s == Sending || s == Waiting; }
inline bool submit(bool recording, bool blue, bool yellow, uint32_t duration, uint32_t limit) {
  return recording && !blue && !yellow && duration < limit;
}
// The server sends UTF-8 question, zero separator, UTF-8 answer. The caller
// reserves the extra byte for a final string terminator.
inline bool split(char* data, size_t size, char*& answer) {
  if (!data || size < 3 || size > maxQuestion + maxAnswer + 1) return false;
  char* sep = static_cast<char*>(memchr(data, 0, size));
  if (!sep || sep == data || size_t(sep - data) > maxQuestion) return false;
  size_t length = size - size_t(sep - data) - 1;
  if (!length || length > maxAnswer || memchr(sep + 1, 0, length)) return false;
  data[size] = 0;
  answer = sep + 1;
  return true;
}
}  // namespace voice
