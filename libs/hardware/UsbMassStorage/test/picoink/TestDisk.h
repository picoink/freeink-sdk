#pragma once

#include <SdFat.h>

#include <array>
#include <condition_variable>
#include <cstring>
#include <mutex>

class Disk : public FsBlockDeviceInterface {
 public:
  std::array<uint8_t, 4*4096> bytes{};
  size_t sectorSize = 512;
  std::mutex mutex;
  std::condition_variable cv;
  bool block = false, entered = false, fail = false, syncOk = true;
  int syncs = 0;
  Sector_t sectorCount() override { return 4; }
  bool syncDevice() override { ++syncs; return syncOk; }
  bool readSectors(Sector_t sector, uint8_t* data, size_t count) override {
    std::unique_lock<std::mutex> lock(mutex);
    entered = true; cv.notify_all(); cv.wait(lock, [&] { return !block; });
    if (fail || sector + count > 4) return false;
    memcpy(data, bytes.data() + sector * sectorSize, count * sectorSize); return true;
  }
  bool writeSectors(Sector_t sector, const uint8_t* data, size_t count) override {
    if (fail || sector + count > 4) return false;
    memcpy(bytes.data() + sector * sectorSize, data, count * sectorSize); return true;
  }
};
