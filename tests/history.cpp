#include "dialogues.h"
#include "conversation.h"
#include "image_view.h"
#include "emoji_scan.h"
#include "voice_copy.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#include <zlib.h>

using namespace charm;

struct MemoryStore {
  std::map<uint32_t, std::vector<uint8_t>> records;
  bool failWrite = false, failErase = false;
  bool list(uint32_t* keys, size_t cap, size_t& count) {
    for (auto it = records.rbegin(); it != records.rend(); ++it) {
      if (count == cap) return false;
      keys[count++] = it->first;
    }
    return true;
  }
  bool read(uint32_t id, void* data, size_t& size) {
    const auto& record = records.at(id);
    if (record.empty() || record.size() > size) return false;
    size = record.size();
    memcpy(data, record.data(), size);
    return true;
  }
  bool write(uint32_t id, const uint8_t* data, size_t n) {
    if (failWrite) return false;
    assert(!records.count(id));
    records[id].assign(data, data + n);
    return true;
  }
  bool erase(uint32_t id) { return !failErase && records.erase(id) == 1; }
};

static History history;
static Conversation chat;

void retention() {
  MemoryStore store;
  assert(history.restore(store) && !history.bytes());
  std::string reply;
  for (int i = 0; i < 499; ++i) reply += "字";
  for (int i = 1; i <= 1000; ++i)
    assert(history.append(store, "問", reply.c_str(), i + 100));
  assert(store.records.size() > 90 && store.records.size() <= 105);
  printf("500 Japanese characters per turn: %zu retained after 1000\n", store.records.size());
  History reboot;
  assert(reboot.restore(store) && reboot.bytes() == history.bytes());
  size_t index = 0;
  for (size_t offset = 0; offset < reboot.bytes();) {
    Turn t = reboot.at(offset);
    assert(t.header.sequence == 1001 - store.records.size() + index);
    assert(t.header.utc == t.header.sequence + 100);
    assert(!strcmp(t.question, "問") && reply == t.answer);
    offset += t.bytes();
    ++index;
  }
  assert(index == store.records.size());
  auto previous = store.records;
  store.failWrite = true;
  assert(!history.append(store, "Question", "Answer", 0));
  store.failWrite = false;
  assert(!history.append(store, "X", std::string(maxTurnBytes, 'z').c_str(), 0));
  assert(store.records == previous && history.bytes() == reboot.bytes());
  // Power loss after committing a new exchange but before removing the oldest.
  store.failErase = true;
  assert(!history.append(store, "問", reply.c_str(), 1101));
  assert(!history.available() && store.records.size() == index + 1);
  store.failErase = false;
  assert(reboot.restore(store) && store.records.size() == index);
  assert(store.records.rbegin()->first == 1001);
  assert(history.restore(store) && history.bytes() == reboot.bytes());
}

void shortExchanges() {
  MemoryStore store;
  assert(history.restore(store) && !history.bytes());
  for (int i = 0; i < 2000; ++i) assert(history.append(store, "x", "y", 0));
  assert(store.records.size() > 1000 && history.restore(store));
  store.records.rbegin()->second.back() = '!';
  assert(!history.restore(store) && !history.available());
  assert(!history.append(store, "x", "y", 0));
  store.records.rbegin()->second.back() = 0;
  store.records.rbegin()->second[0] = 2;
  assert(!history.restore(store) && !history.bytes());
}

void gestures() {
  Scroll scroll;
  scroll.layout(2000, true);
  int bottom = scroll.end();
  assert(scroll.position == bottom);
  scroll.press(100, 0xfffffff0);
  scroll.move(200, 16);
  assert(scroll.position == bottom - 100);
  scroll.release(20);
  assert(scroll.tick(50) && scroll.position < bottom - 100);
  for (int i = 1; i < 150; ++i) scroll.tick(50 + i * 15);
  assert(!scroll.velocity);
  int anchor = scroll.position;
  scroll.layout(2200);
  assert(scroll.position == anchor);
  scroll.layout(2200, false, 80);
  assert(scroll.position == anchor - 80);
  scroll.press(200, 3000);
  scroll.move(130, 3030);
  scroll.release(3200);
  assert(!scroll.velocity && scroll.position == anchor - 10);
  scroll.layout(2300, true);
  scroll.layout(2500);
  assert(scroll.position == scroll.end());
  scroll.press(200, 3201);
  scroll.move(0, 3230);
  assert(scroll.position == scroll.end());
  scroll.layout(100, true);
  assert(!scroll.position && !scroll.end() && !scroll.dragging);
}

size_t inflateBlock(uint8_t* out, size_t capacity, const uint8_t* data, size_t size) {
  uLongf n = capacity;
  return uncompress(out, &n, data, size) == Z_OK ? n : 0;
}

void inboxHistory(Typeface& font) {
  for (int code = voice::Idle; code <= voice::Unpaired; ++code) {
    auto state = static_cast<voice::State>(code);
    assert(voiceBlocksInbox(state, true));
    assert(voiceBlocksInbox(state, false) == (state == voice::Sending || state == voice::Preparing));
  }
  MemoryStore store;
  assert(history.restore(store));
  assert(history.append(store,"first","answer",10));
  const auto old = store.records;
  assert(!history.newestUnread(0));
  auto receive = [&](std::string bytes) {
    const size_t n = bytes.size();
    bytes += '\0';
    return history.receive(store,&bytes[0],n,20);
  };
  auto independent = std::string(32,'a') + std::string(32,'0') + '\0' + "新着";
  auto follow = std::string(32,'b') + std::string(32,'1') + "first" + '\0' + "続報";
  assert(receive("") == Admission::Retry);
  assert(receive(independent.substr(1)) == Admission::Retry);
  assert(receive(independent + '\0') == Admission::Retry);
  assert(receive(std::string(64,'a') + '\0' + "bad") == Admission::Retry);
  assert(receive(std::string(64,'0') + "wrong" + '\0' + "bad") == Admission::Retry);
  store.failWrite = true;
  assert(receive(independent) == Admission::Retry);
  assert(store.records == old);
  store.failWrite = false;
  assert(receive(independent) == Admission::Stored);
  assert(history.restore(store)); // power cut between commit and ACK
  const auto readThrough = history.newestUnread(0);
  assert(readThrough == 2);
  assert(receive(independent) == Admission::Duplicate);
  assert(history.restore(store) && history.newestUnread(0) == readThrough);
  assert(history.restore(store) && !history.newestUnread(readThrough));
  assert(receive(independent+"!") == Admission::Retry);
  assert(history.append(store,"second","second answer",21));
  const uint32_t pendingAfter = history.latestSequence();
  assert(receive(follow) == Admission::Stored);
  assert(history.restore(store) && history.newestUnread(readThrough) == 4);
  assert(history.restore(store) && !history.newestUnread(4));
  assert(store.records.size() == 4 && old.at(1) == store.records.at(1));
  assert(history.restore(store));
  for (int size = 0; size <= 2; ++size) {
    assert(chat.build(history,font,0,size,"pending"));
    assert(chat.count == 8);
    assert(!chat.bubbles[0].fromDot && chat.bubbles[1].fromDot);
    assert(chat.bubbles[2].fromDot && !chat.bubbles[2].quote &&
           !strcmp(chat.bubbles[2].text,"新着"));
    assert(!chat.bubbles[3].fromDot && chat.bubbles[4].fromDot);
    assert(chat.bubbles[5].fromDot && !strcmp(chat.bubbles[5].quote,"first"));
    assert(!chat.bubbles[6].fromDot && chat.bubbles[7].waiting());
    assert(chat.build(history,font,0,size,"pending",nullptr,pendingAfter));
    assert(chat.count == 8 && !chat.bubbles[5].fromDot && chat.bubbles[6].waiting());
    assert(chat.bubbles[7].fromDot && !strcmp(chat.bubbles[7].quote,"first") &&
           !strcmp(chat.bubbles[7].text,"続報"));

    const int plain = chat.height;
    chat.placeImages([](uint32_t id) { return id == 1 || id == 4; });
    assert(!chat.bubbles[0].image && chat.bubbles[1].image && chat.bubbles[7].image);
    assert(chat.height == plain + 2 * Conversation::imageHeight);
    assert(chat.bubbles[7].top + chat.bubbles[7].height + 20 == chat.height);
    Scroll scroll;
    scroll.layout(chat.height, true);
    assert(chat.imageAt(scroll, 160, chatBottom - 80) == 4);
    assert(chat.imageAt(scroll, 20, chatBottom - 80) == 0);
    assert(chat.imageAt(scroll, 160, chatBottom) == 0);
    scroll.position = chat.bubbles[1].top;
    assert(chat.imageAt(scroll, 150, chatTop + 10) == 0);
    assert(chat.imageAt(scroll, 150, chatTop + 110) == 1);
    const int position = scroll.position;
    scroll.layout(chat.height + 110, false, 0, true);
    assert(scroll.position == position);
    assert(chat.build(history,font,0,size,"pending",nullptr,pendingAfter));
    chat.placeImages([](uint32_t) { return false; });
    assert(!chat.bubbles[1].image && chat.height == plain && store.records.size() == 4);
  }
  store.records.at(4)[sizeof(TurnHeader)]='!';
  assert(!history.restore(store) && !history.available());
  assert(receive(independent) == Admission::Retry);
}

void firstReply(Typeface& font) {
  MemoryStore store;
  assert(history.restore(store));
  const char* list = "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12";
  assert(history.append(store, "old", list, 10));
  assert(history.append(store, "question", list, 11));
  const auto answer = history.latestSequence();
  for (int size = 0; size <= 2; ++size) {
    assert(chat.build(history, font, 0, size));
    const auto& reply = chat.bubbles[3];
    assert(reply.sequence == answer && reply.height > chatHeight);
    Scroll scroll;
    scroll.layout(700, true);
    chat.layoutReply(scroll, 0, false);
    assert(chat.origin(scroll) + reply.top == chatTop && scroll.position < scroll.end());
    scroll.layout(chat.height, true);  // Reopening still shows the latest line.
    assert(scroll.position == scroll.end());

    // A late image, eviction, or a touch must not pull a reader away.
    scroll.layout(700, true);
    const int anchor = scroll.position;
    chat.layoutReply(scroll, 0, true);
    assert(scroll.position == anchor);
    scroll.position -= 30;
    chat.layoutReply(scroll, 50, false);
    assert(scroll.position == anchor - 80);
    scroll.layout(700, true);
    scroll.press(175, 42);
    chat.layoutReply(scroll, 0, false);
    assert(scroll.position == anchor && scroll.dragging);

    // A short answer after a long one must not select the earlier reply.
    assert(chat.build(history, font, 0, size, "another", "OK"));
    scroll.layout(700, true);
    chat.layoutReply(scroll, 0, false);
    assert(scroll.position == scroll.end());
    assert(chat.build(history, font, 0, size, "another", list));
    chat.layoutReply(scroll, 0, false);
    assert(scroll.position == chat.bubbles[5].top);
  }
  // An incoming follow-up has no matching question bubble of its own.
  std::string msg = std::string(32,'a') + std::string(32,'1') + "question" + '\0' + list;
  const size_t bytes = msg.size();
  msg += '\0';
  assert(history.receive(store, &msg[0], bytes, 12) == Admission::Stored);
  assert(chat.build(history, font, 0, 1));
  chat.placeImages([](uint32_t id) { return id == 1; });
  Scroll scroll;
  chat.layoutReply(scroll, 0, false);
  assert(chat.count == 5 && chat.bubbles[4].quote);
  assert(scroll.position == chat.bubbles[3].top);
  assert(chat.bubbles[3].sequence == answer);
}

void idleEmojiBatches() {
  MemoryStore store;
  History h;
  assert(h.restore(store));
  assert(h.append(store,"😊","☀️🐰👍❤️🎉🍣🥺🇯🇵👍🏽👩‍💻👨‍👩‍👧‍👦😊",42));
  emoji::Scan scan = {};
  std::vector<emoji::Key> saved;
  for (unsigned i=0;i<2;++i) {
    emoji::Requests queued = {};
    auto& batch = queued.pending;
    scan.resume(h,[&](const emoji::Key& k) {
      if (batch.count == emoji::batchSize) return false;
      for (auto& previous : saved) if (previous.same(k)) return true;
      assert(batch.add(k));
      return true;
    });
    assert(batch.count == (i == 0 ? 8 : 4));
    assert(scan.complete == (i == 0 ? 0 : h.latestSequence()));
    uint8_t before[emoji::Batch::maxRequest], after[emoji::Batch::maxRequest];
    auto n = batch.encode(before);
    for (int failure=0; failure<4; ++failure) assert(!queued.finish(queued.next,0));
    assert(queued.next == 74000);
    if (i == 1) {
      assert(!queued.finish(74000,404) && queued.unsupported);
      queued.reconnect(76000);
      assert(!queued.unsupported && queued.next == 76000);
    }
    assert(batch.encode(after)==n && !memcmp(before,after,n));
    for (size_t j=0;j<batch.count;++j) saved.push_back(batch.keys[j]);
    assert(queued.finish(queued.next,200) && !batch.count);
  }
  assert(saved.size()==12);
  scan.resume(h,[](const emoji::Key&) {assert(false); return false;});
}

void layout() {
  idleEmojiBatches();
  std::ifstream file(".runtime/font.bin", std::ios::binary);
  std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
  std::vector<uint8_t> cache(Typeface::cacheBytes);
  Typeface font;
  assert(font.begin(bytes.data(), bytes.size(), cache.data(), inflateBlock));
  inboxHistory(font);
  firstReply(font);
  for (int language = 0; language < 9; ++language) {
    MemoryStore store;
    assert(history.restore(store));
    assert(history.append(store, "demo", "demo", 0, 1));
    assert(chat.build(history, font, language, 1) && chat.count == 0);
    assert(chat.build(history, font, language, 1, "Pending") && chat.count == 2);
    assert(chat.bubbles[1].waiting() && chat.bubbles[1].height == 56);
    assert(chat.build(history, font, language, 1, "Pending", "...") && chat.count == 2);
    assert(!chat.bubbles[1].waiting() && !strcmp(chat.bubbles[1].text, "..."));
    const auto& status = voice::copy[language].state;
    assert(*status[voice::Sending] && !*status[voice::Waiting]);
    const char* pairing = status[voice::Unpaired];
    for (const char* p = pairing; *p;) assert(font.lookup(nextChar(p), language));
    assert(font.measure(pairing, language, 22, 285).width <= 285);
    const char* error = status[voice::Unavailable];
    assert(*error && !strstr(error, "Mac"));
    if (language == 0) assert(!strcmp(error, "送信できませんでした"));
    for (const char* p = error; *p;) assert(font.lookup(nextChar(p), language));
    assert(font.measure(error, language, 18, 249).width <= 249);
    assert(font.measure(error, language, 26, 340).width <= 340);
    for (const auto& pair : sampleCopy[language].examples)
      assert(history.append(store, pair.question, pair.answer, 100));
    assert(history.restore(store));
    auto& copy = historyCopy[language];
    for (auto label : {copy.empty, copy.error, copy.title}) {
      const char* p = label;
      while (*p) assert(font.lookup(nextChar(p), language));
    }
    for (int size = 0; size < 3; ++size) {
      assert(chat.build(history, font, language, size));
      assert(chat.count == 20 && chat.height > chatHeight);
      for (int i = 0; i < chat.count; ++i) {
        const auto& b = chat.bubbles[i];
        assert(b.width <= 286 && b.height >= 52);
        assert(!strcmp(b.text, i % 2 ? sampleCopy[language].examples[i/2].answer : sampleCopy[language].examples[i/2].question));
        for (int j = 0; j < b.lines; ++j) {
          char line[Conversation::lineBytes + 1];
          chat.line(b, j, line);
          const char* p = line;
          while (*p) assert(font.lookup(nextChar(p), language));
          auto measured = font.measure(line, language, chat.pixels, b.width - 32);
          assert(measured.width <= b.width - 32 && measured.size == chat.pixels);
        }
      }
      auto original = store.records;
      int previousRows = chat.rows;
      assert(chat.build(history, font, language, size, "Test"));
      assert(chat.count == 22 && chat.rows == previousRows + 1);
      auto pending = chat.bubbles[21];
      assert(pending.waiting() && pending.lines == 0);
      assert(pending.width == 96 && pending.height == chat.pitch + 20);
      Scroll scroll;
      scroll.layout(chat.height, true);
      scroll.press(200, 0);
      scroll.move(245, 25);
      int anchor = scroll.position;
      int cy = chatTop + pending.top - anchor + pending.height / 2;
      for (int tick = 0; tick < 10; ++tick) {
        int dots = 0;
        ReplyDots::paint(210 * tick, 118, cy, [&](int x, int y, uint8_t light) {
          assert(x == 98 + 20 * dots && y == cy);
          assert((light == 250) == (tick % 5 == dots));
          ++dots;
        });
        assert(dots == 3 && scroll.position == anchor && chat.bubbles[21].top == pending.top);
      }
      assert(chat.build(history, font, language, size, "Test", "OK"));
      assert(!chat.bubbles[21].waiting() && chat.bubbles[21].top == pending.top);
      assert(chat.build(history, font, language, size) && chat.count == 20);
      assert(store.records == original);
    }
  }
  MemoryStore longText;
  assert(history.restore(longText));
  assert(history.append(longText, "line 1\nline 2", std::string(23000, 'W').c_str(), 0));
  assert(chat.build(history, font, 1, 2));
  assert(chat.bubbles[0].lines == 2 && chat.bubbles[1].lines > 100);
  std::string result;
  const auto& b = chat.bubbles[1];
  for (int i = 0; i < b.lines; ++i) {
    char line[Conversation::lineBytes + 1];
    chat.line(b, i, line);
    result += line;
  }
  assert(result == std::string(23000, 'W'));
}

void imageView() {
  for (int width : {1, 80, 320}) for (int height : {1, 240, 320}) {
    std::vector<uint16_t> pixels(width * height, 0xf800);
    for (int side : {180, 320}) {
      auto rect = ImageRect::fit(width, height, side, 233, 233);
      assert(std::max(rect.w, rect.h) == side && rect.w && rect.h);
      int rows = 0;
      rect.paint<uint16_t>(pixels.data(), width, height,
          [&](int x, int y, int n, const uint16_t* p) {
        assert(y == rect.y + rows++ && x == rect.x && n == rect.w);
        for (int i = 0; i < n; ++i) {
          const int dx = x+i-233, dy = y-233;
          assert(dx*dx + dy*dy < 233*233 && p[i] == 0xf800);
        }
      });
      assert(rows == rect.h);
    }
  }
  ImageTap tap;
  tap.begin(2, 130, 130);
  tap.move(132, 155);
  assert(!tap.end(2, 130, 130));
  tap.begin(2, 130, 130);
  assert(!tap.end(3, 130, 130));
  tap.begin(3, 130, 130);
  assert(tap.end(3, 131, 132));
  Scroll s;
  s.layout(900, true);
  const int previous = s.position;
  s.layout(1100, false, 0, true);
  assert(s.position == previous);
}

int main() {
  imageView();
  retention();
  shortExchanges();
  gestures();
  layout();
}
