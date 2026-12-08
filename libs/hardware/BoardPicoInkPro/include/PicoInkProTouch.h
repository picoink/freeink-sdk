#pragma once

#include <stddef.h>
#include <stdint.h>

namespace freeink::picoink_pro {
bool touchBegin();
bool touchRead(uint8_t reg, uint8_t* data, size_t size);
void touchStop();
}
