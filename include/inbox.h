#pragma once
#include <cstdint>
#include <cstring>
#include "voice.h"

namespace charm {
// Preserve the v1 envelope. Earlier readers skip tagged rows, so rollback
// still shows every ordinary exchange. The first field is never a user bubble.
constexpr uint32_t inboxTag = 0x31425849;
constexpr size_t tokenBytes = 32, prefixBytes = 2 * tokenBytes;
constexpr size_t maxDelivery = prefixBytes + voice::maxQuestion + 1 + voice::maxAnswer;

inline bool messageKey(const char* key, size_t length) {
  if (length < prefixBytes || length > prefixBytes + voice::maxQuestion) return false;
  bool hasParent = false;
  for (size_t i = 0; i < prefixBytes; ++i) {
    char c = key[i];
    if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return false;
    if (i >= tokenBytes && c != '0') hasParent = true;
  }
  return hasParent == (length > prefixBytes);
}

// Wire format: delivery token, parent tag (zero for independent messages),
// original question or empty, NUL, reply. Caller provides a spare terminator.
inline const char* unpackDelivery(char* data, size_t n) {
  if (!data || n < prefixBytes + 2 || n > maxDelivery) return nullptr;
  auto end = static_cast<const char*>(memchr(data, 0, n));
  if (!end || !messageKey(data, end - data)) return nullptr;
  size_t size = n - (end + 1 - data);
  if (!size || size > voice::maxAnswer || memchr(end + 1, 0, size)) return nullptr;
  data[n] = 0;
  return end + 1;
}

// Waiting already has a transcript. Its network request can remain open
// while the independent inbox admits a follow-up to an earlier question.
inline bool voiceBlocksInbox(voice::State state, bool recording) {
  return recording || state == voice::Preparing || state == voice::Sending;
}

enum class Admission { Retry, Stored, Duplicate };
}  // namespace charm
