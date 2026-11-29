#include "UsbMassStorage.h"

#if FREEINK_CAP_USB_MSC

#include <USB.h>
#include <USBMSC.h>
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <MetalioEInk4PlusUsbRoute.h>
#elif CONFIG_IDF_TARGET_ESP32S3 && ARDUINO_USB_MODE
#include <Arduino.h>
#include <hal/usb_serial_jtag_ll.h>
#endif
#include <esp_heap_caps.h>

#include <device/usbd_pvt.h>
#include <condition_variable>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

extern "C" bool tud_mounted(void);
extern "C" bool tud_suspended(void);
extern "C" bool tud_disconnect(void);
extern "C" bool tud_connect(void);

namespace freeink {
namespace {

USBMSC gMsc;
std::mutex gSessionMutex;  // Serialize begin/end across instances.
std::mutex gIoMutex;
std::atomic<bool> gAccepting{false};
std::atomic<UsbMassStorage*> gOwner{nullptr};
std::atomic<FsBlockDeviceInterface*> gDev{nullptr};
uint16_t gBlockSize = 512;
uint8_t* gSectorScratch=nullptr;
bool gEventsRegistered=false;

void mountedEvent(void*,esp_event_base_t,int32_t,void*) {
  std::lock_guard<std::mutex> lock(gIoMutex);
  if (gAccepting.load()) if (auto* owner=gOwner.load()) owner->markConnected();
}

void routeStorage(bool active) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  metalio_plus::routeUsbStorage(active);
#elif CONFIG_IDF_TARGET_ESP32S3 && ARDUINO_USB_MODE
  // Hardware CDC and OTG share the internal FS PHY. Give the host a detach
  // interval before changing the identity on the same connector.
  delay(250);
  usb_serial_jtag_ll_phy_enable_external(active);
#else
  (void)active;
#endif
}

bool isRangeValid(FsBlockDeviceInterface* dev, const uint32_t lba, const uint32_t offset, const uint32_t bufsize) {
  if (!dev || bufsize == 0 || bufsize > INT32_MAX) return false;
  const uint64_t totalBytes = static_cast<uint64_t>(dev->sectorCount()) * gBlockSize;
  const uint64_t start = static_cast<uint64_t>(lba) * gBlockSize + offset;
  const uint64_t end = start + bufsize;
  return end >= start && end <= totalBytes;
}

int32_t mscRead(uint32_t lba, uint32_t offset, void* buffer, uint32_t bufsize) {
  std::lock_guard<std::mutex> lock(gIoMutex);
  if (!gAccepting.load()) return -1;
  auto* const dev = gDev.load();
  auto* const owner = gOwner.load();
  if (!buffer || !isRangeValid(dev, lba, offset, bufsize)) {
    if (owner) owner->markIoError();
    return -1;
  }

  const uint64_t start = static_cast<uint64_t>(lba) * gBlockSize + offset;
  auto* output = static_cast<uint8_t*>(buffer);
  uint32_t remaining = bufsize;
  uint64_t cursor = start;

  if ((offset % gBlockSize) == 0 && (bufsize % gBlockSize) == 0) {
    const size_t sectors = bufsize / gBlockSize;
    if (!dev->readSectors(static_cast<Sector_t>(start / gBlockSize), output, sectors)) {
      if (owner) owner->markIoError();
      return -1;
    }
  } else {
    while (remaining > 0) {
      const auto sector = static_cast<Sector_t>(cursor / gBlockSize);
      const size_t within = static_cast<size_t>(cursor % gBlockSize);
      const size_t count = std::min<size_t>(gBlockSize - within, remaining);
      if (!dev->readSector(sector, gSectorScratch)) {
        if (owner) owner->markIoError();
        return -1;
      }
      memcpy(output, gSectorScratch + within, count);
      output += count;
      cursor += count;
      remaining -= count;
    }
  }

  if (owner) owner->markAccessed();
  return static_cast<int32_t>(bufsize);
}

int32_t mscWrite(uint32_t lba, uint32_t offset, uint8_t* buffer, uint32_t bufsize) {
  std::lock_guard<std::mutex> lock(gIoMutex);
  if (!gAccepting.load()) return -1;
  auto* const dev = gDev.load();
  auto* const owner = gOwner.load();
  if (!buffer || !isRangeValid(dev, lba, offset, bufsize)) {
    if (owner) owner->markIoError();
    return -1;
  }

  const uint64_t start = static_cast<uint64_t>(lba) * gBlockSize + offset;
  auto* input = buffer;
  uint32_t remaining = bufsize;
  uint64_t cursor = start;

  if ((offset % gBlockSize) == 0 && (bufsize % gBlockSize) == 0) {
    const size_t sectors = bufsize / gBlockSize;
    if (!dev->writeSectors(static_cast<Sector_t>(start / gBlockSize), input, sectors)) {
      if (owner) owner->markIoError();
      return -1;
    }
  } else {
    while (remaining > 0) {
      const auto sector = static_cast<Sector_t>(cursor / gBlockSize);
      const size_t within = static_cast<size_t>(cursor % gBlockSize);
      const size_t count = std::min<size_t>(gBlockSize - within, remaining);
      if (!dev->readSector(sector, gSectorScratch)) {
        if (owner) owner->markIoError();
        return -1;
      }
      memcpy(gSectorScratch + within, input, count);
      if (!dev->writeSector(sector, gSectorScratch)) {
        if (owner) owner->markIoError();
        return -1;
      }
      input += count;
      cursor += count;
      remaining -= count;
    }
  }

  if (!dev->syncDevice()) {
    owner->markIoError();
    return -1;
  }
  if (owner) owner->markAccessed();
  return static_cast<int32_t>(bufsize);
}

bool mscStartStop(uint8_t /*power_condition*/, bool start, bool load_eject) {
  std::lock_guard<std::mutex> lock(gIoMutex);
  if (!gAccepting.load()) return false;
  if (load_eject && !start) {
    if (auto* const dev = gDev.load(); dev && !dev->syncDevice()) {
      if (auto* const owner = gOwner.load()) owner->markIoError();
      return false;
    }
    gAccepting.store(false);
    if (auto* const owner = gOwner.load()) owner->markEjected();
  }
  return true;
}

// Arduino's SCSI dispatcher reads LUN fields outside gIoMutex. Change them on
// the USB task while detached, and wait there for previously dispatched work.
struct MediaChange {
  uint32_t sectors;
  uint16_t size;
  std::mutex mutex;
  std::condition_variable done;
  bool applied = false;
  bool ok = false;
};

void applyMedia(void* arg) {
  auto& change = *static_cast<MediaChange*>(arg);
  std::lock_guard<std::mutex> lock(change.mutex);
  static bool installed = false;
  if (!installed) {
    gMsc.vendorID("FreeInk");
    gMsc.productID("PicoInk Storage");
    gMsc.productRevision("1.0");
    gMsc.isWritable(true);
    gMsc.onStartStop(mscStartStop);
    gMsc.onRead(mscRead);
    gMsc.onWrite(mscWrite);
    installed = true;
  }
  change.ok = !change.sectors || gMsc.begin(change.sectors, change.size);
  gMsc.mediaPresent(change.sectors && change.ok);
  change.applied = true;
  change.done.notify_one();
}

bool setMedia(uint32_t sectors, uint16_t size) {
  MediaChange change{};
  change.sectors = sectors;
  change.size = size;
  std::unique_lock<std::mutex> lock(change.mutex);
  usbd_defer_func(applyMedia, &change, false);
  change.done.wait(lock, [&] { return change.applied; });
  return change.ok;
}
}  // namespace

bool UsbMassStorage::begin(FsBlockDeviceInterface* dev, uint16_t sectorSize) {
  std::lock_guard<std::mutex> session(gSessionMutex);
  if (_active || gOwner.load() || !dev || (sectorSize != 512 && sectorSize != 4096)) return false;
  const uint32_t sectors = dev->sectorCount();
  if (!sectors) return false;
  auto* scratch = static_cast<uint8_t*>(heap_caps_malloc(sectorSize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  if (!scratch) return false;
  if (!gEventsRegistered) {
    USB.onEvent(ARDUINO_USB_STARTED_EVENT, mountedEvent);
    gEventsRegistered = true;
  }
  if (!USB.begin()) {
    routeStorage(false);
    heap_caps_free(scratch);
    return false;
  }
  tud_disconnect();
  if (!setMedia(sectors, sectorSize)) {
    routeStorage(false);
    heap_caps_free(scratch);
    return false;
  }
  routeStorage(true);
  {
    std::lock_guard<std::mutex> lock(gIoMutex);
    gSectorScratch = scratch;
    gBlockSize = sectorSize;
    gDev.store(dev);
    gOwner.store(this);
    _state.store(UsbMassStorageState::WaitingForHost);
    _hostSeen.store(false);
    _active = true;
    gAccepting.store(true);
  }
  if (tud_connect()) return true;
  gAccepting.store(false);
  setMedia(0, 0);
  {
    std::lock_guard<std::mutex> lock(gIoMutex);
    gOwner.store(nullptr);
    gDev.store(nullptr);
    _active = false;
    heap_caps_free(gSectorScratch);
    gSectorScratch = nullptr;
  }
  routeStorage(false);
  return false;
}

bool UsbMassStorage::end() {
  std::lock_guard<std::mutex> session(gSessionMutex);
  if (!_active) return true;
  gAccepting.store(false);
  tud_disconnect();
  {
    std::lock_guard<std::mutex> lock(gIoMutex);
    if (!gDev.load()->syncDevice()) {
      markIoError();
      return false;
    }
  }
  setMedia(0, 0);
  {
    std::lock_guard<std::mutex> lock(gIoMutex);
    _active = false;
    gOwner.store(nullptr);
    gDev.store(nullptr);
    heap_caps_free(gSectorScratch);
    gSectorScratch = nullptr;
    _state.store(UsbMassStorageState::Idle);
    _hostSeen.store(false);
  }
  routeStorage(false);
  return true;
}

UsbMassStorageState UsbMassStorage::state() const {
  if (!_active) return UsbMassStorageState::Idle;
  const auto current = _state.load();
  if (current == UsbMassStorageState::Ejected) return current;

  if (!tud_mounted()) {
    return _hostSeen.load() ? UsbMassStorageState::Disconnected : UsbMassStorageState::WaitingForHost;
  }

  // Keep the error visible while the host is mounted, but report a later cable
  // removal so the application can safely reclaim its raw storage session.
  if (current == UsbMassStorageState::IoError) return current;

  // A soft disconnect does not immediately clear TinyUSB's old configured
  // flag. Only a fresh mount callback or real I/O establishes this session.
  if (!_hostSeen.load()) return UsbMassStorageState::WaitingForHost;
  auto expected = UsbMassStorageState::WaitingForHost;
  _state.compare_exchange_strong(expected, UsbMassStorageState::Connected);
  return _state.load();
}

bool UsbMassStorage::hostConnected() const {
  const auto current = state();
  return current == UsbMassStorageState::Connected || current == UsbMassStorageState::Accessed;
}

bool UsbMassStorage::disconnectHost() const {
  std::lock_guard<std::mutex> session(gSessionMutex);
  if (!_active) return false;
  gAccepting.store(false);
  return tud_disconnect();
}

bool UsbMassStorage::hostSuspended() const { return _active && tud_mounted() && tud_suspended(); }

void UsbMassStorage::markConnected() const {
  _hostSeen.store(true);
  auto expected=UsbMassStorageState::WaitingForHost;
  _state.compare_exchange_strong(expected,UsbMassStorageState::Connected);
}

void UsbMassStorage::markAccessed() const {
  _hostSeen.store(true);
  auto current = _state.load();
  while (current != UsbMassStorageState::Ejected && current != UsbMassStorageState::IoError) {
    if (_state.compare_exchange_weak(current, UsbMassStorageState::Accessed)) return;
  }
}

void UsbMassStorage::markEjected() const { _state.store(UsbMassStorageState::Ejected); }

void UsbMassStorage::markIoError() const {
  gAccepting.store(false);
  _hostSeen.store(true);
  _state.store(UsbMassStorageState::IoError);
}

}  // namespace freeink

#endif  // FREEINK_CAP_USB_MSC
