#include "voice_light.h"
#include <cassert>
#include <initializer_list>

int main() {
  using namespace voice;
  assert(lightFor(Idle, false) == Light::Off);
  assert(lightFor(Idle, true) == Light::Steady);
  for (State state : {Preparing, Offline, NoSpeech, Unavailable, SaveFailed,
                      Microphone, Limit, Unpaired}) {
    assert(lightFor(state, false) == Light::Off);
    assert(lightFor(state, true) == Light::Off);
  }
  assert(lightFor(Sending, false) == Light::Pulse);
  assert(lightFor(Waiting, false) == lightFor(Sending, false));
  uint32_t last = 8000;
  for (unsigned frame = 0; frame <= 300; ++frame) {
    const uint64_t start = frame * 10000;
    const auto high = lightStep(start);
    assert(high.on && high.nextUs >= 1200 && high.nextUs <= 8000);
    assert(frame <= 150 ? high.nextUs <= last : high.nextUs >= last);
    last = high.nextUs;
    const auto edge = lightStep(start + last - 1);
    assert(edge.on && edge.nextUs == 1);
    const auto low = lightStep(start + last);
    assert(!low.on && low.nextUs + last == 10000);
    assert(!lightStep(start + 9999).on);
    assert(lightStep(start + 3000000ULL * 2000).nextUs == last);
  }
  assert(lightStep(0).nextUs == 8000 && lightStep(1500000).nextUs == 1200);
  assert(lightStep(3000000).nextUs == 8000);
}
