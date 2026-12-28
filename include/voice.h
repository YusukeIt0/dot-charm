#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace voice {
constexpr size_t rate = 16000, chunk = 320, samples = rate * 30;
// StopWatch's ES8311 analog input needs about a second after power-up.
// Reuse the first block during warm-up. Only count audio after that point.
struct Capture {
  size_t settling = rate;
  size_t filled = 0;
  bool complete(size_t count) {
    if (count != chunk || filled + count > samples) return false;
    if (settling) settling -= count;
    else filled += count;
    return true;
  }
};
static_assert(rate % chunk == 0, "whole microphone blocks");

// Only the display loop schedules work. A busy transport defers this
// recording's one attempt. A failed task allocation keeps the release path.
struct Preparation {
  bool attempted = false;
  bool started = false;
  template<class Start>
  void tryStart(bool available, Start start) {
    if (attempted || !available) return;
    attempted = true;
    started = start();
  }
};
constexpr size_t maxQuestion = 4096, maxAnswer = 16384;
enum State { Idle, Sending, Waiting, Offline, NoSpeech, Unavailable, SaveFailed, Microphone, Limit, Preparing, Unpaired };
inline State startError(bool online, bool paired) {
  if (!online) return Offline;
  return paired ? Idle : Unpaired;
}
inline State sendError(int code) { return code == 422 ? NoSpeech : Unavailable; }
// A stream without a trailer can never start a turn. Once a trailer
// write was attempted its outcome is uncertain and only GET is safe.
inline bool sendWhole(bool released, bool trailerAttempted) {
  return released && !trailerAttempted;
}
inline State microphoneState(uint32_t elapsed, bool primed, bool dropped) {
  if (dropped || (!primed && elapsed >= 3000)) return Microphone;
  return primed && elapsed >= 1000 ? Idle : Preparing;
}
inline bool active(State s) { return s == Sending || s == Waiting; }
inline bool submit(State state, bool recording, bool blue, bool yellow, uint32_t duration, uint32_t limit) {
  return state != Preparing && recording && !blue && !yellow && duration < limit;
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
