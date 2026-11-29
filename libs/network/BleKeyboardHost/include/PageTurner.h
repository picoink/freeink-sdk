#pragma once
#include <BleKeyboardHost.h>
namespace freeink {
// Small service around the HID central. Commands/status are safe from the UI
// task; a single worker owns Bluetooth, preferences and report consumption.
class PageTurner {
public:
  enum class Command : uint8_t {
    Enable,
    Scan,
    Connect,
    Disconnect,
    Forget,
    Reconnect,
    StopScan,
    Learn,
    CancelCapture,
    Save,
    Reset,
    Disable,
    Test
  };
  enum class Action : uint8_t { None, Previous, Next, Refresh };
  enum class Mode : uint8_t { Idle, Learn, Test };
  struct Request {
    uint32_t ticket = 0;
    Command command{};
    uint8_t value = 0;
    char address[18]{};
  };
  struct Snapshot {
    bool supported = false, enabled = false, running = false, stopping = false,
         scanning = false, connected = false, connecting = false;
    uint8_t deviceCount = 0, pairedCount = 0;
    uint32_t ticket = 0, bindings[3]{}, candidate = 0, lastKey = 0;
    Action slot{}, lastAction{}, conflict{};
    Mode mode{};
    BleKeyboardHost::LinkPhase phase{};
    bool recognizable = false;
    uint32_t passkey = 0;
    bool hasPasskey = false;
    char selected[18]{}, connectedVia[18]{}, connectedAddress[18]{},
        connectedName[32]{}, message[96]{};
    DiscoveredDevice devices[BleKeyboardHost::kMaxDiscovered]{};
    PairedHidDevice paired[BleKeyboardHost::kMaxBonds]{};
  };
  struct Event {
    uint32_t atMs{};
    Action action{};
    char address[18]{};
  };
  static PageTurner &instance();
  static bool supported();
  bool begin();
  bool request(const Request &, uint32_t *ticket = nullptr);
  Snapshot snapshot();
  bool pop(Event &);
  // Assert before sleep and poll until true. While suspended, commands and
  // input are discarded. resume() also restores the preference after refusal.
  bool suspend();
  void resume();

private:
  PageTurner() = default;
};
} // namespace freeink
