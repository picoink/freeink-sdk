#pragma once

inline bool hostUsbConnected = false;
inline bool usb_serial_jtag_is_connected() { return hostUsbConnected; }
