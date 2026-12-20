#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include "controls.h"

namespace device {
enum class Link { Offline, Joining, Online, Failed, SaveError };
enum class Sync { Idle, Busy, Done, Failed };
struct AccessPoint {
  String name;
  bool open;
  bool supported;
};
constexpr int maxNetworks = 36;
extern AccessPoint nearby[maxNetworks];
extern int found;
extern Link link;
extern Sync sync;
extern bool automatic;
extern int zone;
extern String savedName, activeName;
void begin(Preferences* storage);
void poll(uint32_t now);
void scan();
void leaveScan();
void connect(const char* ssid, const char* password);
void reconnect();
bool forget();
bool setAutomatic(bool enabled);
bool selectZone(int id);
bool setManualUtc(time_t epoch);
bool localTime(tm& out);
bool needsZone();
}  // namespace device
