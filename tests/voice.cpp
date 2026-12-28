#include "voice.h"
#include "voice_copy.h"
#include "interface.h"
#include <algorithm>
#include <cassert>
#include <string>
int main() {
  using namespace voice;
  // Same three-second hold, with or without contention at microphone start.
  // Before deferral only the first tick could start the streaming task.
  for (int freeAt : {0, 200, 1400, 2980, 3000, 3200}) {
    Preparation prep;
    int launches = 0, startedAt = -1;
    for (int t = 0; t < 3000; t += 20) {
      prep.tryStart(t >= freeAt, [&] { ++launches; startedAt = t; return true; });
    }
    assert(launches == (freeAt < 3000 ? 1 : 0));
    assert(startedAt == (freeAt < 3000 ? freeAt : -1));
    assert(prep.started == (freeAt < 3000));
  }
  Preparation deferred;
  deferred.tryStart(false, [] { assert(false); return true; });
  assert(!deferred.attempted && !deferred.started); // cancellation owns no worker
  deferred.tryStart(true, [] { return false; }); // task allocation failed
  deferred.tryStart(true, [] { assert(false); return true; });
  assert(deferred.attempted && !deferred.started);
  deferred = Preparation{};
  deferred.tryStart(true, [] { return true; });
  assert(deferred.started); // the next recording gets its own chance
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
  assert(ui.recordingArc(350, false) == 0); // preparing
  ui.buttons(700, false, false);
  assert(ui.screen == charm::Screen::Home);
  assert(ui.recordingArc(700, true) == 0);
  ui.buttons(1000, false, true);
  ui.buttons(1350, false, true);
  ui.recordingSince = 2500;
  assert(ui.recordingArc(2500, true) == 360);
  assert(ui.recordingArc(10000, true) == 270);
  assert(ui.recordingArc(17500, true) == 180);
  assert(ui.recordingArc(25000, true) == 90);
  assert(ui.recordingArc(25000, false) == 0); // recording failure
  assert(ui.recordingArc(22500, true, 40000) == 180);
  assert(ui.recordingArc(42500, true, 40000) == 0);
  ui.buttons(32499, false, true);
  assert(ui.screen == charm::Screen::Level);
  assert(ui.recordingArc(32499, true) > 0);
  assert(ui.recordingArc(32500, true) == 0);
  ui.buttons(32500, false, true);
  assert(ui.screen == charm::Screen::Home && !ui.buttonHeld);
  assert(ui.recordingArc(32501, true) == 0);
  ui.buttons(33000, false, false);
  ui.buttons(34000, false, true);
  ui.buttons(34350, false, true);
  ui.recordingSince = 35500;
  assert(ui.recordingArc(35500, true) == 360);
  ui.buttons(37000, true, true); // yellow cancellation
  assert(ui.recordingArc(37000, true) == 0);
  ui.buttons(37100, false, false);
  ui.buttons(UINT32_MAX - 2000u, false, true);
  ui.buttons(UINT32_MAX - 1650u, false, true);
  ui.recordingSince = UINT32_MAX - 1000u;
  assert(ui.recordingArc(ui.recordingSince, true) == 360);
  assert(ui.recordingArc(13999, true) == 180);
  ui.buttons(14000, false, false); // release early
  assert(ui.recordingArc(14000, true) == 0);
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
