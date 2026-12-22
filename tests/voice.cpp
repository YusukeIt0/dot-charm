#include "voice.h"
#include "voice_copy.h"
#include "interface.h"
#include <algorithm>
#include <cassert>
#include <string>
int main() {
  using namespace voice;
  assert(submit(Idle,true,false,false,2200,30000));
  assert(!submit(Idle,true,false,true,2200,30000));
  assert(!submit(Idle,false,false,false,500,30000));
  assert(!submit(Idle,true,true,false,30000,30000));
  assert(!submit(Preparing,true,false,false,1000,30000));
  assert(sendWhole(true, false));   // early write failed, then release
  assert(!sendWhole(false, false)); // cancel or time limit after a failed batch
  assert(!sendWhole(true, true));   // lost trailer or response
  assert(!sendWhole(false, true));
  assert(startError(false, false) == Offline);
  assert(startError(false, true) == Offline);
  assert(startError(true, true) == Idle);
  assert(startError(true, false) == Unpaired);
  assert(sendError(422) == NoSpeech);
  for (auto &language : copy) {
    assert(strstr(language.state[startError(true, false)], "Mac"));
    for (int code : {0, 404, 409, 503}) {
      assert(sendError(code) == Unavailable);
      assert(!strstr(language.state[sendError(code)], "Mac"));
    }
    assert(language.state[Preparing] && *language.state[Preparing]);
    assert(strcmp(language.record, language.state[Preparing]) != 0);
  }
  Capture c;
  assert(!c.complete(chunk - 1));
  int16_t pcm[2 * chunk] = {};
  for (size_t i = 0; i < rate; i += chunk) {
    std::fill_n(pcm + c.filled, chunk, -100);
    assert(c.complete(chunk));
    assert(c.filled == 0);
  }
  assert(microphoneState(1200, false, false) == Preparing);
  assert(microphoneState(3000, false, false) == Microphone);
  std::fill_n(pcm + c.filled, chunk, 42);
  assert(c.complete(chunk) && c.filled == chunk);
  std::fill_n(pcm + c.filled, chunk, 84);
  assert(c.complete(chunk) && c.filled == 2 * chunk);
  for (size_t i = 0; i < c.filled; ++i)
    assert(pcm[i] == (i < chunk ? 42 : 84));
  assert(microphoneState(999, true, false) == Preparing);
  assert(microphoneState(1000, true, false) == Idle);
  assert(microphoneState(1200, true, true) == Microphone);
  for (size_t i = c.filled; i < samples; i += chunk) assert(c.complete(chunk));
  assert(!c.complete(chunk) && c.filled == samples);
  charm::Interface ui;
  ui.buttons(0, false, true);
  ui.buttons(350, false, true);
  ui.buttons(700, false, false);
  assert(ui.screen == charm::Screen::Home);
  ui.buttons(1000, false, true);
  ui.buttons(1350, false, true);
  ui.recordingSince = 2500;
  ui.buttons(32499, false, true);
  assert(ui.screen == charm::Screen::Level);
  ui.buttons(32500, false, true);
  assert(ui.screen == charm::Screen::Home && !ui.buttonHeld);
  char* answer = nullptr;
  char sample[] = "質問\0返答";
  assert(split(sample,sizeof(sample)-1,answer));
  assert(!strcmp(answer,"返答"));
  assert(!split(sample,sizeof(sample),answer));
  assert(!split(sample,6,answer));
  std::string max(maxQuestion,'q');
  max += '\0'; max += std::string(maxAnswer,'a'); max += '\0';
  assert(split(&max[0],max.size()-1,answer));
  assert(!split(&max[0],max.size(),answer));
}
