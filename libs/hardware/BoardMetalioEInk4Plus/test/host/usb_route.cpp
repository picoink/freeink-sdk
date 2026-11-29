#include <Arduino.h>
#include <USB.h>
#include <USBMSC.h>
#include <UsbMassStorage.h>
#include "TestDisk.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <future>
#include <initializer_list>
#include <vector>

namespace {
enum Event { Detach, PinOutput, Storage, Debug, Wait, Attach, Flush };
std::vector<Event> events;
std::promise<void>* detached = nullptr;
std::atomic<bool> storageSelected{false};

class RouteTestDisk : public Disk {
 public:
  bool syncDevice() override {
    events.push_back(Flush);
    return Disk::syncDevice();
  }
};

void expect(std::initializer_list<Event> expected) {
  assert(events == std::vector<Event>(expected));
  events.clear();
}
}  // namespace

void pinMode(int pin, int mode) {
  assert(pin == 36 && mode == OUTPUT);
  events.push_back(PinOutput);
}
void digitalWrite(int pin, int level) {
  assert(pin == 36 && (level == LOW || level == HIGH));
  storageSelected.store(level == LOW);
  events.push_back(level == LOW ? Storage : Debug);
}
void delay(unsigned ms) {
  assert(ms == 250);
  events.push_back(Wait);
}
extern "C" bool tud_disconnect() {
  events.push_back(Detach);
  if (detached) detached->set_value();
  return true;
}
extern "C" bool tud_connect() { events.push_back(Attach); return true; }
extern "C" bool tud_mounted() { return false; }
extern "C" bool tud_suspended() { return false; }

int main() {
  RouteTestDisk disk;
  freeink::UsbMassStorage usb;
  usbBeginOk = false;
  assert(!usb.begin(&disk));
  expect({Wait, PinOutput, Debug});

  usbBeginOk = true;
  assert(usb.begin(&disk));
  expect({Detach, PinOutput, Storage, Wait, Attach});

  // Disconnecting the host must leave the storage PHY selected until the
  // last accepted sector read completes.
  disk.block = true;
  std::array<uint8_t, 512> sector{};
  auto read = std::async(std::launch::async, [&] {
    return readCallback(0, 0, sector.data(), sector.size());
  });
  {
    std::unique_lock<std::mutex> lock(disk.mutex);
    disk.cv.wait(lock, [&] { return disk.entered; });
  }
  std::promise<void> onDetach;
  auto waitForDetach = onDetach.get_future();
  detached = &onDetach;
  auto stop = std::async(std::launch::async, [&] { usb.end(); });
  assert(waitForDetach.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
  assert(stop.wait_for(std::chrono::milliseconds(30)) == std::future_status::timeout);
  assert(storageSelected.load());
  {
    std::lock_guard<std::mutex> lock(disk.mutex);
    disk.block = false;
  }
  disk.cv.notify_all();
  assert(read.get() == 512);
  stop.get();
  detached = nullptr;
  expect({Detach, Flush, Wait, PinOutput, Debug});

  assert(usb.begin(&disk));
  expect({Detach, PinOutput, Storage, Wait, Attach});
  usb.end();
  expect({Detach, Flush, Wait, PinOutput, Debug});
  puts("Metalio USB route, detach timing and debug restoration passed");
}
