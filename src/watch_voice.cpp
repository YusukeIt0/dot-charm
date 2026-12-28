#include <Arduino.h>
#include "watch_voice.h"
#include "voice_codec.h"
#include "watch_pet.h"
#include "watch_transport.h"
#include "watch_history.h"
#include "controls.h"
#include <M5Unified.h>
#include <atomic>
#include <new>
#include <esp_system.h>
#include <esp_wifi.h>
#include <time.h>

namespace voice {
namespace {
State stage = Idle;
bool recording = false, queued = false, stored = false;
// A cancelled transfer can finish shutting down after the next recording
// starts. Its task owns its buffer through the last network write.
struct Recording {
  std::atomic<size_t> available{0};
  std::atomic<bool> listening{false}, stopped{false};
  bool prepare;
  int16_t pcm[samples];
};
Recording* current = nullptr;
Capture capture;
uint32_t poweredAt = 0;
std::atomic<int> peak{0};
std::atomic<bool> capturing{false}, dropped{false}, primed{false};
struct Event { State state; char* text; char* answer; watchimage::Token image; };
QueueHandle_t events = nullptr;
struct Decision { bool send; uint32_t released; };
QueueHandle_t decision = nullptr;
Preparation preparation;
std::atomic<bool> transportBusy{false};
uint32_t releasedAt = 0;
std::atomic<uint32_t> readyMs{0}, uploadedMs{0}, bodyBytes{0};
Event visible = {Idle, nullptr, nullptr, {}};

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
  visible.image = {};
}
void clearPCM(Recording* take) {
  charm::clearBytes(take->pcm, sizeof(take->pcm));
  take->~Recording();
  free(take);
}

// M5Unified calls this on the capture task after releasing the completed
// block. Queue the next block here, independently of display refresh.
void captured(void*, void* data, size_t count) {
  if (!capturing.load()) return;
  auto* pcm = current->pcm;
  if (data != pcm + capture.filled || !capture.complete(count)) {
    dropped = true;
    return;
  }
  if (capture.filled < samples && !M5.Mic.record(pcm + capture.filled, chunk, rate) && capturing.load()) dropped = true;
  if (!capture.filled) return;
  current->available = capture.filled;
  if (capture.filled == chunk) primed = true;
  int value = 0;
  auto* block = static_cast<int16_t*>(data);
  for (size_t i = 0; i < count; ++i) value = max(value, abs(int(block[i])));
  peak = value;
}

int receive(esp_http_client_handle_t c, watchnet::Headers& headers, char*& body, size_t& size) {
  headers.phase = "response";
  headers.image = {}; // Never reuse a marker from HEAD or a previous poll.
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
  headers.phase = "done";
  return status;
}

bool writeAll(esp_http_client_handle_t c, const uint8_t* data, size_t size) {
  while (size) {
    int n = esp_http_client_write(c, reinterpret_cast<const char*>(data), std::min<size_t>(4096, size));
    if (n <= 0) return false;
    data += n;
    size -= n;
  }
  return true;
}

// Reconnect once before writing any audio. Once writing starts only a GET
// can be retried, even when the upload response is lost.
int exchange(esp_http_client_handle_t& c, const char* path, watchnet::Headers& headers,
             size_t length, bool shown, bool& uploaded,
             char*& body, size_t& size, const uint8_t* data = nullptr, bool compact = false) {
  for (int attempt = 0; ; ++attempt) {
    headers.phase = "connect";
    if (!c) c = watchnet::client(path, &headers);
    if (!c || esp_http_client_set_method(c, length ? HTTP_METHOD_PUT : HTTP_METHOD_GET) != ESP_OK ||
        esp_http_client_set_header(c, "X-Charm-Wait", shown ? "reply" : "transcript") != ESP_OK)
      return 0;
    if (length && esp_http_client_set_header(c, "Content-Type", compact ? "audio/x-charm-rice16-v1" : "application/octet-stream") != ESP_OK)
      return 0;
    if (watchnet::openPaired(c, length, headers) == ESP_OK) break;
    if (!length || attempt) return 0;
    headers.report("open", releasedAt, 0);
    esp_http_client_cleanup(c);
    c = nullptr;
    delay(350);
  }
  if (length) {
    headers.phase = "upload";
    readyMs = millis() - releasedAt;
    if (!writeAll(c, data, length)) return 0;
    uploadedMs = millis() - releasedAt;
    uploaded = true;
  }
  return receive(c, headers, body, size);
}

void post(State state, char* text = nullptr, char* reply = nullptr, watchimage::Token image = {}) {
  Event event{state, text, reply, image};
  xQueueSend(events, &event, portMAX_DELAY);
}

// The capture callback publishes only immutable, complete microphone blocks.
// Keep one request open. A cancelled or truncated body never gets a trailer.
bool overlap(esp_http_client_handle_t& c, watchnet::Headers& headers, Recording& take,
             Decision& d, bool& uploaded) {
  const TickType_t tick = pdMS_TO_TICKS(20);
  while (!take.listening || take.available.load() < rate / 5) {
    if (xQueueReceive(decision, &d, tick) == pdTRUE) return false;
  }
  if (xQueueReceive(decision, &d, 0) == pdTRUE) return false;

  // The HEAD request left Content-Length: 0 on this persistent handle.
  esp_http_client_delete_header(c, "Content-Length");
  if (esp_http_client_set_method(c, HTTP_METHOD_PUT) != ESP_OK ||
      esp_http_client_set_header(c, "Content-Type", "audio/x-charm-rice16-stream-v1") != ESP_OK ||
      esp_http_client_set_header(c, "X-Charm-Wait", "transcript") != ESP_OK ||
      esp_http_client_set_header(c, "Trailer", "X-Charm-Send") != ESP_OK ||
      watchnet::openPaired(c, -1, headers) != ESP_OK) {
    esp_http_client_cleanup(c);
    c = nullptr;
    xQueueReceive(decision, &d, portMAX_DELAY);
    return false;  // No audio written. Use the existing release path.
  }

  headers.phase = "upload";
  VoiceChunk frame;
  bool decided = false, trailerAttempted = false;
  size_t sent = 0, bytes = 0, early = 0;
  while (true) {
    if (!decided) decided = xQueueReceive(decision, &d, 0) == pdTRUE;
    if (decided && !d.send) break;
    const auto left = take.available.load() - sent;
    if (decided && !left) {
      const auto n = frame.commit(sent);
      trailerAttempted = n != 0;
      if (trailerAttempted && writeAll(c, frame.bytes, n)) {
        uploadedMs = millis() - d.released;
        uploaded = true;
      }
      break;
    }
    if (!decided && left < batch) {
      decided = xQueueReceive(decision, &d, tick) == pdTRUE;
      continue;
    }
    const auto count = std::min(left, batch);
    const auto n = frame.encode(take.pcm + sent, count);
    if (!n || !writeAll(c, frame.bytes, n)) break;
    sent += count;
    bytes += n - 7;
    if (!decided && !take.stopped) early = bytes;
  }
  charm::clearBytes(&frame, sizeof(frame));
  if (!uploaded) {
    esp_http_client_cleanup(c); // close without the terminating chunk
    c = nullptr;
  } else {
    esp_http_client_delete_header(c, "Transfer-Encoding");
    esp_http_client_delete_header(c, "Trailer");
  }
  if (!decided) xQueueReceive(decision, &d, portMAX_DELAY);
  if (d.send && trailerAttempted) bodyBytes = bytes;
  if (Serial) Serial.printf("charm: net=stream early_bytes=%u committed=%u cancelled=%u\n",
                            unsigned(early), unsigned(uploaded), unsigned(!d.send));
  // A failed batch cannot have committed anything. Keep the original
  // recording for a single complete upload on release, on a fresh socket.
  return !sendWhole(d.send, trailerAttempted);
}

void transfer(void* arg) {
  auto* take = static_cast<Recording*>(arg);
  const bool prepare = take->prepare;
  char path[44] = "/v1/voice/";
  uint8_t random[16];
  esp_fill_random(random, sizeof(random));
  for (unsigned i = 0; i < sizeof(random); i++) snprintf(path + 10 + 2*i, 3, "%02x", random[i]);
  wifi_ps_type_t previous = WIFI_PS_NONE;
  const bool restore = esp_wifi_get_ps(&previous) == ESP_OK && previous != WIFI_PS_NONE &&
                       esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK;
  const uint32_t started = millis();
  watchnet::Session local;
  auto& session = watchnet::acquire(local, path, prepare);
  auto& headers = session.headers;
  auto& client = session.handle;
  bool send = true, streaming = false, uploaded = false;
  if (prepare) {
    int code = 0;
    // Always validate the new turn with a body-free HEAD, even on a
    // recently used socket. Only that probe has a short reuse timeout.
    bool warm = session.reused;
    for (;;) {
      if (!client) break;
      if (esp_http_client_set_method(client, HTTP_METHOD_HEAD) == ESP_OK &&
          watchnet::openPaired(client, 0, headers, warm ? 1200 : 12000) == ESP_OK) {
        headers.phase = "response";
        if (esp_http_client_fetch_headers(client) == 0) code = esp_http_client_get_status_code(client);
      }
      if (code == 204 && (!warm || esp_http_client_set_timeout_ms(client, 12000) == ESP_OK)) break;
      headers.report("prepare", started, code);
      esp_http_client_cleanup(client);
      client = nullptr;
      headers = watchnet::Headers{};
      if (!watchnet::retryProbe(warm, code, take->stopped)) break;
      warm = false;
      client = watchnet::client(path, &headers);
    }
    const uint32_t prepared = millis();
    const uint32_t opened = headers.connectedAt ? headers.connectedAt - started : 0;
    Decision d{};
    if (code == 204 && headers.stream)
      streaming = overlap(client, headers, *take, d, uploaded);
    else
      xQueueReceive(decision, &d, portMAX_DELAY);
    send = d.send;
    if (send) releasedAt = d.released;
    const int32_t held = int32_t(d.released - started);
    if (Serial) Serial.printf("charm: net=prepare reused=%u open_ms=%u head_ms=%u held_ms=%u status=%d\n",
                              unsigned(warm && code == 204), unsigned(opened), unsigned(prepared - started),
                              held > 0 ? unsigned(held) : 0u, code);
  }
  char* body = nullptr;
  size_t n = 0;
  bool shown = false;
  int code = 0;
  if (send && !streaming) {
    const auto count = take->available.load();
    const size_t raw = count * sizeof(int16_t);
    auto* packed = prepare && headers.compact ? static_cast<uint8_t*>(ps_malloc(raw)) : nullptr;
    size_t length = packed ? packVoice(take->pcm, count, packed, raw) : 0;
    bodyBytes = length ? length : raw;
    const auto* data = length ? packed : reinterpret_cast<const uint8_t*>(take->pcm);
    code = exchange(client, path, headers, bodyBytes.load(), false, uploaded, body, n, data, length != 0);
    if (packed) { charm::clearBytes(packed, raw); free(packed); }
  }
  clearPCM(take);
  if (streaming && uploaded) code = receive(client, headers, body, n);
  if (send) headers.report("voice", releasedAt, code);
  if (restore) esp_wifi_set_ps(previous);
  if (!send) {
    watchnet::finish(session, false);
    transportBusy = false;
    vTaskDelete(nullptr);
    return;
  }
  uint32_t start = millis();
  while (uploaded && (code == 202 || code == 0) && millis() - start < 300000u) {
    if (code == 0) {
      if (client) esp_http_client_cleanup(client);
      client = nullptr;
      delay(350);
    }
    if (body && !shown && !memchr(body, 0, n)) {
      post(Waiting, body);
      body = nullptr;
      shown = true;
    }
    dispose(body);
    uint32_t requestAt = millis();
    code = exchange(client, path, headers, 0, shown, uploaded, body, n);
    if (code != 202) headers.report("reply", requestAt, code);
    // Keep an endpoint that returns immediately without progress from spinning.
    if (code == 202 && (!body || shown) && millis() - requestAt < 300u) delay(350);
  }
  char* reply = nullptr;
  const bool complete = code == 200 && split(body, n, reply);
  const auto image = headers.image;
  watchnet::finish(session, complete);
  transportBusy = false;
  if (complete) post(Idle, body, reply, image);
  else {
    dispose(body);
    post(sendError(code));
  }
  vTaskDelete(nullptr);
}
bool launch(bool prepare) {
  current->prepare = prepare;
  transportBusy = true;
  if (xTaskCreate(transfer, "charm-voice", 16384, current, 1, nullptr) == pdPASS)
    return true;
  transportBusy = false;
  return false;
}

void prepareWhenFree() {
  preparation.tryStart(decision && !transportBusy && !watchpet::fetching(),
                       [] { return launch(true); });
}
}  // namespace

uint32_t uploadBytes() { return bodyBytes.load(); }
uint32_t recordingMs() { return capture.filled / (rate / 1000); }
uint32_t connectionMs() { return readyMs.load(); }
uint32_t uploadMs() { return uploadedMs.load(); }
State state() { return stage; }
bool isRecording() { return recording; }
bool saved() { return stored; }
const char* question() { return visible.text; }
const char* answer() { return visible.answer; }
int amplitude() { return min(42, peak.load() / 90); }

void start(bool online) {
  if (active(stage)) return;
  forget();
  stored = false;
  readyMs = 0;
  uploadedMs = 0;
  bodyBytes = 0;
  stage = startError(online && time(nullptr) >= 1704067200, watchpet::paired());
  if (stage != Idle) return;
  stage = Microphone;
  if (!events) events = xQueueCreate(2, sizeof(Event));
  if (!events) return;
  void* storage = ps_malloc(sizeof(Recording));
  if (!storage) return;
  current = new (storage) Recording;
  capture = Capture{};
  primed = false;
  dropped = false;
  peak = 0;
  M5.Mic.setBufferReleaseCallback(nullptr, captured);
  capturing = true;
  poweredAt = millis();
  // Overlap the network probe with microphone startup. A short press
  // never reaches this point. Audio still waits for Listening.
  if (!decision) decision = xQueueCreate(1, sizeof(Decision));
  preparation = Preparation{};
  prepareWhenFree();
  if (!M5.Mic.begin() || !M5.Mic.record(current->pcm, chunk, rate)) {
    capturing = false;
    M5.Mic.end();
    if (preparation.started) {
      current->stopped = true;
      Decision d{false, millis()};
      xQueueOverwrite(decision, &d);
    } else clearPCM(current);
    return;
  }
  recording = true;
  stage = Preparing;
}

void finish(bool send, bool timedOut) {
  if (!recording) return;
  const uint32_t released = millis();
  current->stopped = true;
  capturing = false;
  M5.Mic.end();
  recording = false;
  const bool submit = send && !timedOut && !dropped && capture.filled >= rate / 5;
  if (preparation.started) {
    Decision d{submit, released};
    xQueueOverwrite(decision, &d);
  }
  if (!submit) {
    if (!preparation.started) clearPCM(current);
    stage = timedOut ? Limit : !send ? Idle : dropped ? Microphone : NoSpeech;
    return;
  }
  stage = Sending;
  queued = !preparation.started;
  if (queued) releasedAt = released;
}

bool poll() {
  if (recording) {
    const auto next = microphoneState(millis() - poweredAt, primed, dropped);
    // A Pet check or the previous cancellation can finish mid-recording.
    if (next != Microphone && !preparation.attempted) prepareWhenFree();
    if (next == stage) return false;
    if (next == Microphone) finish(false, false);
    else if (next == Idle) current->listening = true;
    stage = next;
    return true;
  }
  if (queued && !transportBusy && !watchpet::fetching()) {
    queued = false;
    if (!launch(false)) {
      clearPCM(current);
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
    if (stored) {
      watchimage::attach(event.image);
      forget();
    } else stage = SaveFailed;
  }
  return true;
}
}  // namespace voice
