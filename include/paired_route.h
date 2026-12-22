#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace watchnet {
inline bool routeTimedOut(bool connectError, bool certificateError, uint32_t elapsed, uint32_t limit) {
  return connectError && !certificateError && limit >= 100 && elapsed >= limit - 100;
}

// This state belongs only to the paired service on the current network.
// Addresses are opaque, in network byte order. Never persist or print them.
struct Route {
  uint32_t failed = 0, since = 0;
  uint32_t alternate = 0, learned = 0, lifetime = 0;
  bool avoid(uint32_t address, uint32_t now) const {
    return failed && address == failed && now - since < 600000u;
  }
  uint32_t cached(uint32_t now) const {
    return now - learned < lifetime ? alternate : 0;
  }
  void timeout(uint32_t address, uint32_t now) {
    failed = address;
    since = now;
    alternate = lifetime = 0;
  }
  void connected(uint32_t address, uint32_t now) {
    // The SDK may select a different address without our intervention.
    // Its success says nothing about the previously timed-out endpoint.
    if (address == failed || !avoid(failed, now)) *this = Route{};
  }
  bool failedOpen(uint32_t address, uint32_t now, bool timedOut) {
    if (timedOut) timeout(address, now);
    else if (alternate && address == alternate) *this = Route{};
    else return false;
    return true;
  }
};

// Ask the network's resolver for another direct A record only when the
// SDK keeps returning a timed-out address. Leave aliases and unusual DNS
// responses to the SDK. No changes to the HTTP host or TLS verification.
namespace dns {
// The paired Funnel is public. Never use an extra answer to route to the LAN.
inline bool publicAddress(const uint8_t* a) {
  return a[0] && a[0] != 10 && a[0] != 127 && a[0] < 224 &&
         !(a[0] == 100 && a[1] >= 64 && a[1] <= 127) &&
         !(a[0] == 169 && a[1] == 254) &&
         !(a[0] == 172 && a[1] >= 16 && a[1] <= 31) &&
         !(a[0] == 192 && (a[1] == 168 || a[1] == 0)) &&
         !(a[0] == 198 && (a[1] == 18 || a[1] == 19));
}

inline uint16_t word(const uint8_t* p) {
  return uint16_t(p[0] << 8) | p[1];
}
struct Question {
  uint8_t data[12 + 255 + 4] = {};
  size_t size = 0;
  bool make(const char* host, uint16_t id) {
    data[0] = id >> 8;
    data[1] = uint8_t(id);
    data[2] = 1; // recursion desired
    data[5] = 1;
    size = 12;
    while (*host) {
      size_t length = std::strcspn(host, ".");
      if (!length || length > 63 || size + 1 + length + 5 > sizeof(data)) return false;
      data[size++] = uint8_t(length);
      std::memcpy(data + size, host, length);
      size += length;
      host += length;
      if (*host) ++host;
    }
    if (size == 12) return false;
    data[size++] = 0;
    data[size++] = 0;
    data[size++] = 1;
    data[size++] = 0;
    data[size++] = 1;
    return true;
  }

  bool answer(const uint8_t* packet, size_t n, Route& route, uint32_t now) const {
    if (size < 18 || n < size || n > 512 || word(packet) != word(data) ||
        (packet[2] & 0xfa) != 0x80 || (packet[3] & 0x0f) || word(packet + 4) != 1 ||
        std::memcmp(packet + 12, data + 12, size - 12)) return false;
    size_t pos = size;
    uint32_t selected = 0, seconds = 0;
    for (unsigned i = 0; i < word(packet + 6); ++i) {
      // Accept just the question name or a pointer directly to it.
      if (pos + 2 <= n && word(packet + pos) == 0xc00c) pos += 2;
      else if (pos + size - 16 <= n && !std::memcmp(packet + pos, data + 12, size - 16))
        pos += size - 16;
      else return false;
      if (pos + 14 > n || word(packet + pos) != 1 || word(packet + pos + 2) != 1 ||
          word(packet + pos + 8) != 4) return false;
      const auto* ip = packet + pos + 10;
      uint32_t candidate;
      std::memcpy(&candidate, ip, sizeof(candidate));
      const uint32_t ttl = (uint32_t(word(packet + pos + 4)) << 16) | word(packet + pos + 6);
      if (!selected && ttl && candidate != route.failed && publicAddress(ip)) {
        selected = candidate;
        seconds = ttl;
      }
      pos += 14;
    }
    if (!selected) return false;
    route.alternate = selected;
    route.learned = now;
    route.lifetime = (seconds < 300 ? seconds : 300) * 1000u;
    return true;
  }
};
}  // namespace dns
}  // namespace watchnet
