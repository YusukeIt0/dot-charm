#include "image_cache.h"
#include <cassert>
#include <string>
#include <vector>

using namespace watchimage;

static Token token(unsigned i) {
  Token t;
  t.header(std::string(32, char('a' + i % 6)).c_str());
  return t;
}

static Picture frame(int width = 1, int height = 1, int missing = 0, int extra = 0) {
  std::vector<uint8_t> bytes(4 + width * height * 2, 0);
  bytes[0] = width >> 8;
  bytes[1] = width;
  bytes[2] = height >> 8;
  bytes[3] = height;
  if (bytes.size() >= 6) { bytes[4] = 0x34; bytes[5] = 0x12; }
  size_t at = 0;
  return decode(bytes.size() + extra, [&](uint8_t* out, size_t n) {
    if (at + n > bytes.size() - missing) return false;
    memcpy(out, bytes.data()+at, n);
    at += n;
    return true;
  }, malloc);
}

int main() {
  Token t;
  for (auto s : {"", "a", "0123456789abcdef0123456789abcdef0", "0123456789ABCDEF0123456789abcdef",
                 "0123456789abcdef0123456789abcde/"}) {
    t = {};
    t.header(s);
    assert(!t.value[0]);
  }
  t = {};
  t.header("0123456789abcdef0123456789abcdef");
  assert(t.value[0]);
  t.header("0123456789abcdef0123456789abcdef");
  assert(!t.value[0]);
  auto full = frame(320,320);
  assert(full && full->width == 320 && full->height == 320 && full->pixels[0] == 0x1234);
  assert(frame(1,320) && frame(320,1) && !frame(0,1) && !frame(1,0));
  assert(!frame(321,1) && !frame(1,321) && !frame(320,320,1) && !frame(2,2,0,1));
  assert(!frame(1,1,3));

  // A new question pauses flash writes. A completed download is already
  // visible, even if the connection goes away before the write can run.
  Cache paused;
  unsigned saves = 0;
  auto save = [&](uint32_t id) { assert(id == 1 && paused.find(id)); ++saves; };
  paused.add(1, token(1), 0);
  const Request download = *paused.next(0);
  assert(paused.finish(download, 10, 200, frame()));
  paused.saveReady(true, save);
  assert(paused.find(1) && !paused.pending(1) && !saves);
  paused.saveReady(false, save);
  paused.saveReady(false, save);
  assert(saves == 1);
  paused.add(2, token(2), 20);
  const Request removed = *paused.next(20);
  assert(paused.finish(removed, 30, 200, frame()));
  paused.saveReady(true, save);
  assert(paused.prune(3, 40));
  paused.saveReady(false, save);
  assert(saves == 1);

  Cache cache;
  cache.add(1, {}, 0);
  assert(cache.empty() && !cache.next(0) && !cache.pending(1));
  for (unsigned id = 1; id <= 4; ++id) {
    cache.add(id, token(id), 0);
    auto sent = *cache.next(0);
    assert(sent.sequence == id && cache.pending(id) && !cache.find(id));
    assert(cache.finish(sent, 1, 200, frame(id,1)));
    assert(cache.find(id)->width == int(id) && !cache.pending(id));
  }
  // Waiting for the Mac, an interrupted response and expiry leave the four
  // offline pictures intact. Retrying never reissues a voice request.
  constexpr uint32_t start = UINT32_MAX-500;
  cache.add(5, token(5), start);
  auto sent = *cache.next(start);
  assert(!cache.finish(sent, start, 202, {}));
  assert(!cache.next(start+999) && cache.next(start+1000));
  assert(!cache.finish(sent, start+1000, 0, frame(2,2,1)));
  assert(!cache.next(start+2999) && cache.next(start+3000));
  assert(cache.pending(5));
  assert(cache.finish(sent, start+3000, 404, {}) && !cache.pending(5));
  assert(!cache.next(start+3000) && !cache.find(5));
  assert(!cache.prune(1, 3600000));
  for (unsigned i = 1; i <= 4; ++i) assert(cache.find(i));

  // A delayed response cannot evict a newer completed picture.
  cache.add(6, token(6), 0);
  auto delayed = *cache.next(0);
  assert(!cache.finish(delayed, 0, 202, {}));
  for (unsigned i = 7; i <= 10; ++i) {
    cache.add(i, token(i), 0);
    assert(cache.finish(*cache.next(0), 0, 200, frame()));
  }
  assert(cache.finish(delayed, 1000, 200, frame()) && !cache.pending(6));
  assert(!cache.find(6));
  for (unsigned i = 7; i <= 10; ++i) assert(cache.find(i));
  assert(cache.prune(8, 1000) && !cache.find(7));
  cache.add(11, token(11), 0);
  sent = *cache.next(0);
  for (unsigned i = 0; i < 5; ++i) assert(!cache.finish(sent, i*60000, 503, {}));
  assert(cache.finish(sent, 300000, 503, {}) && !cache.pending(11));
  cache.add(12, token(12), 0);
  assert(cache.prune(8, 1800000) && !cache.pending(12));
  cache.add(13, token(13), 0);
  sent = *cache.next(0);
  assert(cache.prune(0, 1) && cache.empty() && !cache.find(10) && !cache.pending(13));
  assert(!cache.finish(sent, 2, 200, frame()) && !cache.find(13));

  // A fifth pending request bounds the work queue. Ignore the displaced
  // transfer even if it was in flight when the newer requests arrived.
  cache.add(14, token(14), 1);
  sent = *cache.next(1);
  for (unsigned id = 15; id <= 18; ++id) cache.add(id, token(id), 2);
  assert(!cache.pending(14) && cache.next(2)->sequence == 18);
  assert(!cache.finish(sent, 3, 200, frame()) && !cache.find(14));
  sent = *cache.next(3);
  sent.token = token(19);
  assert(!cache.finish(sent, 3, 200, frame()) && cache.pending(18));
}
