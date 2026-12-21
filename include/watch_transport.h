#pragma once
#include <esp_http_client.h>

namespace watchnet {
esp_http_client_handle_t client(const char* path, void* response = nullptr);
bool readAll(esp_http_client_handle_t c, uint8_t* out, size_t n);
}
