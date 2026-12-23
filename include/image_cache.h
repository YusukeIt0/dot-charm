#pragma once
#include "watch_image.h"
#include "controls.h"
#include <cstdlib>
#include <memory>

namespace watchimage {
constexpr unsigned side = 320, capacity = 4;

struct Frame {
  int width, height;
  uint16_t pixels[side * side];
};

struct Release {
  void operator()(Frame* p) const {
    charm::clearBytes(p->pixels, 2 * p->width * p->height);
    free(p);
  }
};
using Picture = std::unique_ptr<Frame, Release>;

// Two big-endian dimensions followed by native little-endian RGB565.
// Publish only a complete frame, leaving the prior four intact on failure.
template<class Read, class Allocate>
Picture decode(int64_t length, Read read, Allocate allocate) {
  uint8_t size[4];
  if (length < 6 || length > 4 + 2 * side * side || !read(size, 4)) return {};
  const int w = size[0]*256 + size[1], h = size[2]*256 + size[3];
  if (!w || !h || w > int(side) || h > int(side) || length != 4 + 2*w*h) return {};
  auto memory = allocate(sizeof(Frame));
  if (!memory) return {};
  Picture result(new (memory) Frame);
  result->width = w;
  result->height = h;
  if (!read(reinterpret_cast<uint8_t*>(result->pixels), 2*w*h)) return {};
  return result;
}

struct Request {
  Token token;
  uint32_t sequence = 0, next = 0, expires = 0;
  unsigned retries = 0;
};

// Sequence follows the text journal. Requests and pictures never occupy
// journal space, and reading an old picture does not change eviction order.
class Cache {
  struct Entry { uint32_t sequence = 0; Picture picture; };
  Entry saved[capacity];
  Request queue[capacity];
  uint32_t unsaved = 0;

  template<class T>
  static T& oldest(T (&items)[capacity]) {
    T* first = items;
    for (auto& item : items) if (item.sequence < first->sequence) first = &item;
    return *first;
  }

public:
  unsigned count() const {
    unsigned n = 0;
    for (const auto& item : saved) if (item.sequence) ++n;
    return n;
  }
  bool empty() const {
    if (count()) return false;
    for (const auto& r : queue) if (r.sequence) return false;
    return true;
  }
  const Frame* find(uint32_t id) const {
    for (const auto& item : saved) if (item.sequence == id) return item.picture.get();
    return nullptr;
  }
  bool keep(uint32_t id, Picture picture) {
    if (!id || !picture || find(id)) return false;
    auto& item = oldest(saved);
    if (id <= item.sequence) return false;
    item.sequence = id;
    item.picture = std::move(picture);
    return true;
  }
  bool pending(uint32_t id) const {
    for (const auto& r : queue) if (id && r.sequence == id) return true;
    return false;
  }
  void add(uint32_t id, const Token& token, uint32_t now) {
    if (!id || !token.value[0] || find(id) || pending(id)) return;
    auto& r = oldest(queue);
    r = Request{};
    r.sequence = id;
    r.token = token;
    r.next = now;
    r.expires = now + 30u * 60u * 1000u;
  }
  bool prune(uint32_t first, uint32_t now) {
    bool changed = false;
    for (auto& item : saved) {
      if (item.sequence && (!first || item.sequence < first)) {
        if (unsaved == item.sequence) unsaved = 0;
        item = Entry{};
        changed = true;
      }
    }
    for (auto& r : queue) {
      if (r.sequence && (!first || r.sequence < first || int32_t(now - r.expires) >= 0)) {
        r = Request{};
        changed = true;
      }
    }
    return changed;
  }
  const Request* next(uint32_t now) const {
    const Request* choice = nullptr;
    for (const auto& r : queue)
      if (r.sequence && int32_t(now - r.next) >= 0 &&
          (!choice || choice->sequence < r.sequence)) choice = &r;
    return choice;
  }
  bool finish(const Request& sent, uint32_t now, int status, Picture picture) {
    for (auto& r : queue) {
      if (!r.sequence || r.sequence != sent.sequence || strcmp(r.token.value, sent.token.value)) continue;
      if (status == 200 && picture) {
        if (keep(r.sequence, std::move(picture))) unsaved = r.sequence;
      } else if ((status == 0 || status == 202 || status == 409 || status >= 500) && r.retries < 5) {
        r.next = now + (1000u << r.retries++);
        return false;
      }
      r = Request{};
      return true; // Replace the loading indicator or remove it on failure.
    }
    return false;
  }

  // The worker cannot start the next download until this copy is consumed.
  // Publishing pixels never has to wait for recording or a reply to finish.
  template<class Save>
  void saveReady(bool pause, Save save) {
    if (pause || !unsaved) return;
    save(unsaved);
    unsaved = 0;
  }
};
} // namespace watchimage
