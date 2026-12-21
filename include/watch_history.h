#pragma once
#include "history.h"

namespace device {
const charm::History* history();
bool saveTurn(const char* question, const char* answer, uint32_t utc);
}  // namespace device
