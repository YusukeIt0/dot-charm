#pragma once
#include "voice.h"
namespace voice {
State state();
void start(bool online);
int amplitude();
void finish(bool send, bool timedOut);
bool poll();
const char* question();
const char* answer();
bool saved();
}
