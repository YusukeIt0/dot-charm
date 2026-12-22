#pragma once
#include <esp_http_client.h>
#include "voice_connection.h"
#include "watch_image.h"

namespace watchnet {
struct Headers {
  uint32_t install = 0, remaining = 60000;
  const char* phase = "connect";
  void report(const char* operation, uint32_t start, int status) const;
  bool compact = false;
  bool stream = false;
  bool closing = false;
  bool certificateError = false;
  uint32_t connectedAt = 0;
  watchimage::Token image;
};
struct Session {
  Headers headers;
  esp_http_client_handle_t handle = nullptr;
  IdleWindow idle;
  bool reused = false;
};
Session& acquire(Session& local, const char* path, bool tryReuse);
void finish(Session& session, bool keep);
void networkChanged();
void forgetRoute();
esp_err_t openPaired(esp_http_client_handle_t c, int length, Headers& headers, uint32_t timeout = 12000);
const char* pairedHost();
void expire();
esp_http_client_handle_t client(const char* path, Headers* response);
bool readAll(esp_http_client_handle_t c, uint8_t* out, size_t n);
}
