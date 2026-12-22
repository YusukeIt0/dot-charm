#pragma once
#include "history.h"

namespace device {
const charm::History* history();
charm::Admission receiveMessage(char* data, size_t size, uint32_t utc);
bool saveTurn(const char* question, const char* answer, uint32_t utc);
}  // namespace device
