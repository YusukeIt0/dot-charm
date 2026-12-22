#pragma once
#include "voice.h"
namespace voice {
State state();
bool isRecording();
void start(bool online);
int amplitude();
uint32_t uploadBytes();
uint32_t recordingMs();
uint32_t connectionMs();
uint32_t uploadMs();
void finish(bool send, bool timedOut);
bool poll();
const char* question();
const char* answer();
bool saved();
}
