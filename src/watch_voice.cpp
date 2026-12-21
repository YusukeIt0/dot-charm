#include <Arduino.h>
#include "watch_voice.h"
#include "watch_pet.h"
#include "watch_transport.h"
#include "watch_history.h"
#include "controls.h"
#include <M5Unified.h>
#include <atomic>
#include <esp_system.h>
#include <time.h>

namespace voice {
namespace {
State stage = Idle;
bool recording = false, queued = false, stored = false;
int16_t* pcm = nullptr;
Capture capture;
uint32_t poweredAt = 0;
std::atomic<int> peak{0};
std::atomic<bool> capturing{false}, dropped{false}, primed{false};
struct Event { State state; char* text; char* answer; };
QueueHandle_t events = nullptr;
Event visible = {Idle, nullptr, nullptr};

void dispose(char*& p) {
  if (p) {
    charm::clearBytes(p, strlen(p));
    free(p);
    p = nullptr;
  }
}
void forget() {
  if (visible.answer) charm::clearBytes(visible.answer, strlen(visible.answer));
  dispose(visible.text);
  visible.answer = nullptr;
}
void clearPCM() {
  if (pcm) {
    charm::clearBytes(pcm, samples * sizeof(int16_t));
    free(pcm);
    pcm = nullptr;
  }
}

// M5Unified calls this on the capture task after releasing the completed
// block. Queue the next block here, independently of display refresh.
void captured(void*, void* data, size_t count) {
  if (!capturing.load()) return;
  if (data != pcm + capture.filled || !capture.complete(count)) {
    dropped = true;
    return;
  }
  if (capture.filled < samples && !M5.Mic.record(pcm + capture.filled, chunk, rate) && capturing.load()) dropped = true;
  if (!capture.filled) return;
  if (capture.filled == chunk) primed = true;
  int value = 0;
  auto* block = static_cast<int16_t*>(data);
  for (size_t i = 0; i < count; ++i) value = max(value, abs(int(block[i])));
  peak = value;
}

int exchange(const char* path, size_t length, char*& body, size_t& size) {
  auto c = watchnet::client(path);
  if (!c) return 0;
  if (length) {
    esp_http_client_set_method(c, HTTP_METHOD_PUT);
    esp_http_client_set_header(c, "Content-Type", "application/octet-stream");
  }
  int status = 0;
  if (esp_http_client_open(c, length) == ESP_OK) {
    size_t sent = 0;
    while (sent < length) {
      int n = esp_http_client_write(c, reinterpret_cast<char*>(pcm) + sent,
                                    std::min<size_t>(4096, length - sent));
      if (n <= 0) break;
      sent += n;
    }
    if (sent == length) {
      int n = esp_http_client_fetch_headers(c);
      status = esp_http_client_get_status_code(c);
      if (!length && (status == 200 || status == 202)) {
        if (n < 0 || n > int(status == 202 ? maxQuestion : maxQuestion + 1 + maxAnswer)) status = 0;
        else if (n > 0) {
          body = static_cast<char*>(ps_malloc(n + 1));
          if (!body || !watchnet::readAll(c, reinterpret_cast<uint8_t*>(body), n)) {
            if (body) charm::clearBytes(body, n + 1);
            free(body);
            body = nullptr;
            status = 0;
          } else {
            size = n;
            body[n] = 0;
          }
        }
      }
    }
  }
  esp_http_client_cleanup(c);
  return status;
}

void post(State state, char* text = nullptr, char* reply = nullptr) {
  Event event{state, text, reply};
  xQueueSend(events, &event, portMAX_DELAY);
}

void transfer(void*) {
  char path[44] = "/v1/voice/";
  uint8_t random[16];
  esp_fill_random(random, sizeof(random));
  for (unsigned i = 0; i < sizeof(random); i++) snprintf(path + 10 + 2*i, 3, "%02x", random[i]);
  char* body = nullptr;
  size_t n = 0;
  int code = exchange(path, capture.filled * sizeof(int16_t), body, n);
  clearPCM();
  bool shown = false;
  uint32_t start = millis();
  // Polling can retry after a lost connection. Never resend an utterance.
  if (code == 202) {
    while (millis() - start < 300000u) {
      delay(shown ? 2300 : 1000);
      code = exchange(path, 0, body, n);
      if (code == 0) continue;
      if (code != 202) break;
      if (body && !shown && !memchr(body, 0, n)) {
        post(Waiting, body);
        body = nullptr;
        shown = true;
      }
      dispose(body);
    }
  }
  char* reply = nullptr;
  if (code == 200 && split(body, n, reply)) post(Idle, body, reply);
  else {
    dispose(body);
    post(code == 422 ? NoSpeech : Unavailable);
  }
  vTaskDelete(nullptr);
}
}  // namespace

State state() { return stage; }
bool saved() { return stored; }
const char* question() { return visible.text; }
const char* answer() { return visible.answer; }
int amplitude() { return min(42, peak.load() / 90); }

void start(bool online) {
  if (active(stage)) return;
  forget();
  stored = false;
  if (!online || time(nullptr) < 1704067200) { stage = Offline; return; }
  if (!watchpet::paired()) { stage = Unavailable; return; }
  stage = Microphone;
  if (!events) events = xQueueCreate(2, sizeof(Event));
  if (!events) return;
  pcm = static_cast<int16_t*>(ps_malloc(samples * sizeof(int16_t)));
  if (!pcm) return;
  capture = Capture{};
  primed = false;
  dropped = false;
  peak = 0;
  M5.Mic.setBufferReleaseCallback(nullptr, captured);
  capturing = true;
  poweredAt = millis();
  if (!M5.Mic.begin() || !M5.Mic.record(pcm, chunk, rate)) {
    capturing = false;
    M5.Mic.end();
    clearPCM();
    return;
  }
  recording = true;
  stage = Preparing;
}

void finish(bool send, bool timedOut) {
  if (!recording) return;
  capturing = false;
  M5.Mic.end();
  recording = false;
  if (!send || timedOut || dropped || capture.filled < rate / 5) {
    clearPCM();
    stage = timedOut ? Limit : !send ? Idle : dropped ? Microphone : NoSpeech;
    return;
  }
  stage = Sending;
  queued = true;
}

bool poll() {
  if (recording) {
    const auto next = microphoneState(millis() - poweredAt, primed, dropped);
    if (next == stage) return false;
    if (next == Microphone) finish(false, false);
    stage = next;
    return true;
  }
  if (queued && !watchpet::fetching()) {
    queued = false;
    if (xTaskCreate(transfer, "charm-voice", 16384, nullptr, 1, nullptr) != pdPASS) {
      clearPCM();
      stage = Unavailable;
      return true;
    }
  }
  Event event;
  if (!events || xQueueReceive(events, &event, 0) != pdTRUE) return false;
  forget();
  visible = event;
  stage = event.state;
  if (event.answer) {
    stored = device::saveTurn(event.text, event.answer, uint32_t(time(nullptr)));
    if (stored) forget();
    else stage = SaveFailed;
  }
  return true;
}
}  // namespace voice
