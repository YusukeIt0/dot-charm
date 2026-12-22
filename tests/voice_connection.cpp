#include "voice_connection.h"
#include <cassert>
#include <initializer_list>

int main() {
  using namespace watchnet;
  IdleWindow idle;
  idle.network = 12;
  idle.since = 42;
  assert(idle.valid(42, 12));
  assert(idle.valid(30041, 12));
  assert(!idle.valid(30042, 12));
  assert(!idle.valid(43, 13));
  idle.since = UINT32_MAX - 2000;
  assert(idle.valid(1000, 12));
  assert(!idle.valid(27999, 12));

  Slot slot;
  assert(slot.claim());
  assert(!slot.claim()); // an active handle cannot be claimed twice
  slot.release();
  assert(slot.claim());
  slot.release();

  assert(retryProbe(true, 0, false));
  assert(!retryProbe(false, 0, false));
  assert(!retryProbe(true, 0, true));
  for (int status : {204, 401, 403, 404, 503})
    assert(!retryProbe(true, status, false));
}
