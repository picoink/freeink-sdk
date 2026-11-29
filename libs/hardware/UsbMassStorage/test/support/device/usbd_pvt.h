#pragma once
#include <cassert>
#include <thread>
inline thread_local bool onUsbTask = false;
inline void usbd_defer_func(void (*fn)(void*), void* arg, bool isr) {
  assert(!isr);
  std::thread([=] { onUsbTask = true; fn(arg); }).detach();
}
