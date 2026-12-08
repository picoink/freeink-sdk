#pragma once
#include <driver/i2c_master.h>

namespace freeink {
// V7 peripherals and the expansion connector share this board-owned bus.
i2c_master_bus_handle_t picoInkProBus();
}
