#include "paired_route.h"
#include <cassert>
#include <vector>

using namespace watchnet;
using Packet = std::vector<uint8_t>;

int main() {
  assert(routeTimedOut(true, false, 12015, 12000));
  assert(!routeTimedOut(true, true, 12010, 12000));   // verification failed
  assert(!routeTimedOut(false, false, 20000, 12000)); // response or upload
  assert(!routeTimedOut(true, false, 1200, 12000));
  dns::Question q;
  assert(!q.make("", 0));
  assert(!q.make("bad..name", 0));
  assert(q.make("watch.example.org", 0x1234));
  Packet p(q.data, q.data + q.size);
  p[2] = 0x81;
  p[3] = 0x80;
  p[7] = 1;
  const Packet record{0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 203, 0, 113, 1};
  p.insert(p.end(), record.begin(), record.end());
  uint32_t a, b;
  std::memcpy(&a, &p[p.size()-4], 4);
  Route route;
  assert(!route.avoid(a, 0));
  const uint32_t t = UINT32_MAX - 8000;
  route.timeout(a, t);
  assert(route.avoid(a, t + 599999u));
  assert(!route.avoid(a, t + 600000u));
  assert(!q.answer(p.data(), p.size(), route, t)); // only the timed-out address
  p[7] = 2;
  p.insert(p.end(), record.begin(), record.end());
  p.back() = 2;
  std::memcpy(&b, &p[p.size()-4], 4);
  assert(!route.avoid(b, t));
  Route rotated = route;
  rotated.connected(b, t + 1000u);
  assert(rotated.avoid(a, t + 599999u));
  assert(!rotated.avoid(a, t + 600000u));
  rotated.connected(b, t + 600000u);
  assert(!rotated.failed);
  rotated = route;
  rotated.connected(a, t + 1000u);
  assert(!rotated.avoid(a, t + 1001u));
  for (size_t n = 0; n < p.size(); ++n) assert(!q.answer(p.data(), n, route, t));
  for (size_t at : {0, 2, 3, 5, 12, 24}) {
    Packet bad(p);
    bad[at] ^= 2;
    assert(!q.answer(bad.data(), bad.size(), route, t));
  }
  for (size_t offset : {16, 15, 13, 11, 7, 5}) {
    Packet bad(p);
    bad[p.size()-offset] = 0;
    assert(!q.answer(bad.data(), bad.size(), route, t));
  }
  for (int octet : {0, 10, 127, 224, 255}) {
    Packet bad(p);
    bad[p.size()-4] = octet;
    assert(!q.answer(bad.data(), bad.size(), route, t));
  }
  assert(!route.cached(t));
  assert(q.answer(p.data(), p.size(), route, t));
  // A refused connection or a certificate rejection on B must not pin B.
  Route rejected = route;
  assert(rejected.failedOpen(b, t + 100u, false));
  assert(!rejected.avoid(a, t + 101u) && !rejected.cached(t + 101u));
  Route both = route;
  assert(both.failedOpen(b, t + 12000u, true));
  assert(!both.avoid(a, t + 12001u) && both.avoid(b, t + 12001u));
  assert(!both.cached(t + 12001u));
  Route direct;
  assert(!direct.failedOpen(a, t, false) && !direct.avoid(a, t));
  route.connected(b, t + 500u);
  assert(route.avoid(a, t + 500u));
  rejected = route;
  assert(rejected.failedOpen(b, t + 700u, false));
  assert(!rejected.avoid(a, t + 701u) && !rejected.cached(t + 701u));
  assert(route.cached(t + 29999u) == b);
  assert(!route.cached(t + 30000u));
  p[p.size()-8] = 255;
  assert(q.answer(p.data(), p.size(), route, t));
  assert(route.cached(t + 299999u) == b);
  assert(!route.cached(t + 300000u));
  route.timeout(b, t);
  assert(!route.cached(t) && route.avoid(b, t) && !route.avoid(a, t));
  route = Route{};
  assert(!route.avoid(b, t));
}
