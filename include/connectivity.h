#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include "networks.h"

namespace device {
enum class Link { Offline, Joining, Online, Failed, SaveError };
enum class Sync { Idle, Busy, Done, Failed };
constexpr char settingsName[] = "charm";
constexpr int scanningList = -1, storageError = -2;
extern charm::NetworkScan networks;
extern int found;
extern Link link;
extern Sync sync;
extern bool automatic;
extern int zone;
extern String activeName;
void begin(Preferences* storage);
void poll(uint32_t now, bool editing);
void scan();
void leaveScan();
void connect(const char* ssid, const char* password);
bool saved(const char* ssid);
void reconnect(const char* ssid);
bool forget(const char* ssid);
bool setAutomatic(bool enabled);
bool selectZone(int id);
bool setManualUtc(time_t epoch);
bool localTime(tm& out);
bool needsZone();
}  // namespace device
