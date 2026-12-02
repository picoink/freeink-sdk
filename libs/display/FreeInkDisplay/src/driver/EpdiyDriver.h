#pragma once

// Raw-parallel EPD driver over EPDiy (libs/display/epdiy, LGPL-3.0 submodule).
//
// Same panel class as LgfxEpdDriver (no on-glass controller; the MCU clocks
// every row through its LCD peripheral and an external PMIC makes the rails),
// for chips LovyanGFX does not drive, such as the ESP32-S31.
//
// Selection: compiled when FREEINK_DRIVER_EPDIY=1 (derived from the device).
// The board must supply `const EpdiyConfig& yourConfig();` in namespace freeink
// and build with -DFREEINK_EPDIY_CONFIG=yourConfig.

#include <EpdiyConfig.h>
#include <DisplayCalibration.h>
#if FREEINK_E0470_PICKER
#include <E0470Preview.h>
#endif

#include "PanelDriver.h"

#if FREEINK_DRIVER_EPDIY
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace freeink {

class EpdiyDriver : public PanelDriver {
 public:
  explicit EpdiyDriver(const EpdiyConfig& cfg);
  ~EpdiyDriver() override;

  const char* controllerName() const override { return "EPDiy"; }
  uint32_t spiHz() const override { return 0; }  // EPDiy owns the LCD bus
  BusyPolarity busyPolarity() const override { return BusyPolarity::ActiveLow; }
  bool usesExternalBus() const override { return true; }
  PanelGeometry geometry() const override;

  void begin(EpdBus& bus) override;
  void deepSleep(EpdBus& bus) override;
  void display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;

  bool supportsGray8() const override { return true; }
  bool supportsCalibration() const override { return true; }
  bool setCalibration(const DisplayCalibration& value) override {
    if(_working.load() || !value.valid())return false;
    if(!(_calibration==value)){_calibration=value;_calibrationDirty=true;}
    return true;
  }
  bool displayGray8Start(EpdBus&, const uint8_t*, uint16_t, RefreshMode) override;
  bool supportsAsyncDisplay() const override { return _worker != nullptr; }
  bool refreshBusy(EpdBus&) const override { return _working.load(); }
  RefreshMetrics lastRefreshMetrics() const override;
  void requestResync(uint8_t = 0) override { if (!_working.load()) _faulted=false; }
  bool lastRefreshSucceeded() const override { return _success.load(); }
  bool displayStart(EpdBus&, const uint8_t*, const uint8_t*, RefreshMode, bool) override;
  void displayFinish(EpdBus&, const uint8_t*) override;

  // Overlay masks onto the B/W base the host displays first: LSB = dark gray,
  // MSB-only = light gray. Whole planes or strips.
  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const override {
    if (mode != GrayscaleMode::Overlay) return {};
    return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Separate, true, false, false};
  }
  void copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) override;
  void copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) override;
  void writeGrayscalePlaneStrip(EpdBus& bus, GrayPlane plane, const uint8_t* rows, uint16_t yStart,
                                uint16_t numRows) override;
  void displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut, bool factoryMode) override;

 private:
#if FREEINK_E0470_PICKER
  friend bool previewBusy();
  friend bool previewBegin(PreviewState&, EpdRect, PreviewMode, int);
  friend bool previewSubmit(PreviewState&, const uint8_t*, int);
  PreviewState* _previewJob=nullptr;
  EpdDrawError scanPreview(PreviewState&, int temperature);
#endif
  bool update(enum EpdDrawMode mode, bool full);
  bool ensureOverlayPlanes();
  void prepare(const uint8_t* fb, RefreshMode mode);
  static void runWorker(void* context);
  void stopWorker();
  TaskHandle_t _worker = nullptr;
  std::atomic<bool> _targetReady{true};
  std::atomic<bool> _working{false}, _stop{false}, _exited{true}, _success{true};
  RefreshMetrics _metrics{};
  uint32_t _queuedAt=0, _finishedAt=0;
  bool _jobFull = false, _jobReading=false, _jobGray4=false;
  uint8_t _readingTurns=0;
  bool _gray4Disabled=false;
  uint8_t* _rawTarget=nullptr;
  int temperature() const;

  const EpdiyConfig& _cfg;
  EpdiyHighlevelState _hl{};
  bool _railsHeld = false;  // Owned by the presentation worker.
  bool _ready = false;
  bool _faulted = false;
  bool _panelKnown = false;  // false until a clear has put the glass in a known state
  DisplayCalibration _calibration{};
  bool _calibrationDirty=false;
  uint8_t* _lsb = nullptr;
  uint8_t* _msb = nullptr;
  enum EpdDrawMode _lastBaseMode = MODE_GL16;
};

PanelDriver& epdiyDriver();

}  // namespace freeink

#endif  // FREEINK_DRIVER_EPDIY
