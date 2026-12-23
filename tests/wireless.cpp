#define CHARM_WIRELESS
#include <cassert>
#include <cstring>
#include "interface.h"
#include "wireless.h"
#include "update_copy.h"

struct Slot {
  int failure, blocks = 0;
  bool selected = false, aborted = false;
  explicit Slot(int n) : failure(n) {}
  bool powered() { return failure != 1 && !(failure == 2 && blocks == 1) && !(failure == 3 && blocks == 3); }
  bool start(size_t) { return failure != 4; }
  bool write(const uint8_t*, size_t n) { return ++blocks != 2 ? n > 0 : failure != 5; }
  void abort() { aborted = true; }
  void progress(size_t, size_t) {}
  bool finish() { return failure != 6; }
  bool verify(uint8_t*, size_t) { assert(blocks == 3); return failure != 7; }
  bool select() { return selected = failure != 8; }
};
int main() {
  using namespace wireless;
  assert(startup(false, false) == Continue && startup(false, true) == Continue);
  assert(startup(true, false) == RollBack && startup(true, true) == Confirm);
  struct Notes {
    bool reported = false;
    unsigned writes = 0;
    bool getBool(const char*, bool) { return reported; }
    size_t putBool(const char*, bool value) { reported = value; ++writes; return 1; }
    void remove(const char*) { reported = false; ++writes; }
  } notes;
  newTrial(notes);
  assert(notes.writes == 0);
  assert(firstRecovery(notes));
  // Two restarts with the same invalid slot both open the clock.
  assert(!firstRecovery(notes) && !firstRecovery(notes) && notes.writes == 1);
  newTrial(notes);
  assert(firstRecovery(notes) && !firstRecovery(notes) && notes.writes == 3);
  assert(retryScreen(Failed, true, true, true));
  assert(retryScreen(Charging, true, true, true));
  assert(!retryScreen(Failed, false, true, true));
  assert(!retryScreen(Charging, true, true, false));
  assert(!retryScreen(Failed, true, false, true));
  assert(!retryScreen(Available, true, true, true));
  Request request;
  request.receive(2, 10);
  assert(!request.consume(2, 20, false));
  assert(!request.consume(2, 3500, true));
  request.receive(2, 3400);
  assert(request.consume(2, 3500, true));
  assert(!request.consume(2, 3501, true));
  request.receive(2, 5000);
  assert(!request.consume(3, 5010, true));
  assert(!request.consume(2, 5020, true));
  request.receive(2, 0xffffff00);
  assert(!request.consume(2, 60000, true));
  request.receive(2, 100, 500);
  assert(!request.consume(2, 599, false));
  assert(!request.consume(2, 600, true));
  request.receive(2, 0xffffff00, 512);
  assert(request.consume(2, 0, true));
  assert(!request.consume(2, 1, true));
  ListenSchedule listener;
  uint32_t now = 0xfffff000;
  for (int i = 0; i < 5; ++i) {
    listener.failed(now);
    assert(!listener.due(now) && listener.due(now + 8000));
    now += 8000;
  }
  now -= 7900;
  assert(!listener.due(now));
  listener.reset(now); // Successful paired contact, then immediate approval.
  assert(listener.due(now));
  listener.failed(now);
  assert(listener.due(now + 2000));
  // An install response and wake can arrive during the same poll.
  request.receive(4, now, 19000);
  const bool wake = true;
  const bool startFetch = !request.pending() && wake;
  assert(!startFetch);
  assert(request.consume(4, now + 1, !startFetch));
  assert(!request.pending() && !request.consume(4, now + 2, true));
  Announce notice;
  unsigned calls = 0, due = 300;
  for (unsigned t = 0; t < 3600; ++t) {
    if (notice.changed(2) || t >= due) { ++calls; due = t + 300; }
  }
  assert(calls == 12 && notice.changed(3));
  uint8_t update[8193]{};
  for (int failure = 0; failure <= 8; ++failure) {
    Slot slot(failure);
    assert(stage(slot, update, sizeof(update)) == (!failure ? Restart : failure <= 3 ? Charging : Failed));
    assert(slot.selected == !failure);
    assert(slot.aborted == (failure == 2 || failure == 5));
  }
  Manifest m{};
  memcpy(m.magic, "DCC152A1", 8);
  m.version=build+1;
  m.size=slotSize;
  uint8_t font[16]={};
  assert(compatible(m,font));
  m.size++;
  assert(!compatible(m,font));
  m.size--;
  font[0]=1;
  assert(!compatible(m,font));
  font[0]=0;
  m.magic[4]='X';
  assert(!compatible(m,font));
  assert(safeSlot(first,second,slotSize) && safeSlot(second,first,slotSize));
  assert(!safeSlot(first,first,slotSize) && !safeSlot(second,profileAt,slotSize));
  assert(!safeSlot(second,first,slotSize-1));
  assert(!enoughPower(-1,true) && !enoughPower(34,false) && enoughPower(35,false));
  assert(!enoughPower(14,true) && enoughPower(15,true));
  const uint8_t marker[]="DotCharm/S3OTA1:";
  uint8_t bytes[90]={0xe9};
  bytes[12]=9;
  memcpy(bytes+35,marker,16);
  memcpy(bytes+51,&m.version,4);
  assert(imageMatches(bytes, sizeof(bytes), marker, build+1));
  assert(!imageMatches(bytes,54,marker,build+1));
  assert(!imageMatches(bytes,sizeof(bytes),marker,build));
  assert(!imageMatches(bytes,sizeof(bytes),marker,build+2));
  memcpy(bytes+60,bytes+35,20);
  assert(!imageMatches(bytes,sizeof(bytes),marker,build+1));
  static_assert(sizeof(wireless::copy)/sizeof(wireless::copy[0])==9,"locales");
  assert(charm::SettingsMenu::count(0) == 3 && charm::SettingsMenu::count(1) == 3);
  assert(charm::SettingsMenu::target(0, 1) == charm::Screen::Display);
  assert(charm::SettingsMenu::target(1, 0) == charm::Screen::Clock);
  assert(charm::SettingsMenu::target(1, 1) == charm::Screen::Language);
  for (int row = 0; row < 3; ++row) {
    charm::Interface ui;
    ui.screen = charm::Screen::Settings;
    int y = charm::SettingsMenu::rowY(row);
    assert(!ui.navigateOnPress(200, y));
    ui.tap(200, y);
    assert(ui.screen == charm::SettingsMenu::target(0, row) && ui.vibration);
    if (row == 2) assert(ui.screen == charm::Screen::Update);
    ui.screen = charm::Screen::Settings;
    ui.tap(306, 354);
    assert(!ui.navigateOnPress(200, y));
    ui.tap(200, y);
    assert(ui.screen == charm::SettingsMenu::target(1, row));
    assert(ui.vibration == (row != 2));
  }
}
