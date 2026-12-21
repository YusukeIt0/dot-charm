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

// One connection per turn. Only a GET may be retried, even when the upload
// completed but the first response was lost.
int exchange(esp_http_client_handle_t c, size_t length, bool shown, bool& uploaded,
             char*& body, size_t& size) {
  if (!c || esp_http_client_set_method(c, length ? HTTP_METHOD_PUT : HTTP_METHOD_GET) != ESP_OK ||
      esp_http_client_set_header(c, "X-Charm-Wait", shown ? "reply" : "transcript") != ESP_OK)
    return 0;
  if (length && esp_http_client_set_header(c, "Content-Type", "application/octet-stream") != ESP_OK)
    return 0;
  if (esp_http_client_open(c, length) != ESP_OK) return 0;
  if (length) {
    size_t sent = 0;
    while (sent < length) {
      int n = esp_http_client_write(c, reinterpret_cast<char*>(pcm) + sent,
                                    std::min<size_t>(4096, length - sent));
      if (n <= 0) return 0;
      sent += n;
    }
    uploaded = true;
    clearPCM();
  }
  int n = esp_http_client_fetch_headers(c);
  if (n < 0) return 0;
  int status = esp_http_client_get_status_code(c);
  if (status != 200 && status != 202) return status;
  if (n > int(status == 202 ? maxQuestion : maxQuestion + 1 + maxAnswer)) return 0;
  if (n > 0) {
    body = static_cast<char*>(ps_malloc(n + 1));
    if (!body) return 0;
    if (!watchnet::readAll(c, reinterpret_cast<uint8_t*>(body), n)) {
      charm::clearBytes(body, n + 1);
      free(body);
      body = nullptr;
      return 0;
    }
    size = n;
    body[n] = 0;
  }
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
  bool uploaded = false, shown = false;
  auto client = watchnet::client(path);
  int code = exchange(client, capture.filled * sizeof(int16_t), false, uploaded, body, n);
  if (!uploaded) clearPCM();
  uint32_t start = millis();
  while (uploaded && (code == 202 || code == 0) && millis() - start < 300000u) {
    if (code == 0) {
      if (client) esp_http_client_cleanup(client);
      delay(350);
      client = watchnet::client(path);
    }
    if (body && !shown && !memchr(body, 0, n)) {
      post(Waiting, body);
      body = nullptr;
      shown = true;
    }
    dispose(body);
    uint32_t requestAt = millis();
    code = exchange(client, 0, shown, uploaded, body, n);
    // Keep an endpoint that returns immediately without progress from spinning.
    if (code == 202 && (!body || shown) && millis() - requestAt < 300u) delay(350);
  }
  if (client) esp_http_client_cleanup(client);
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
