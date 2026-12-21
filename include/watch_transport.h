#pragma once
#include <esp_http_client.h>

namespace watchnet {
struct Headers {
  uint32_t install = 0;
  bool compact = false;
};
esp_http_client_handle_t client(const char* path, Headers* response = nullptr);
bool readAll(esp_http_client_handle_t c, uint8_t* out, size_t n);
}
