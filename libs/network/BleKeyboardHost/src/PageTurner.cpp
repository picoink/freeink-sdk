#include "PageTurner.h"
#include <BoardConfig.h>
#if FREEINK_CAP_BLE_HID_HOST && !defined(FREEINK_HOST)
#include <Preferences.h>
#include <algorithm>
#include <cstring>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mutex>
namespace freeink {
namespace turner {
using Command = PageTurner::Command;

using Snapshot = PageTurner::Snapshot;
struct Config {
  uint8_t enabled = 0;
  char selected[18]{};
};
std::mutex mutex;
TaskHandle_t task = nullptr;
PageTurner::Request requests[8]{};
PageTurner::Event events[16]{};
uint8_t requestHead = 0, requestTail = 0, eventHead = 0, eventTail = 0;
Snapshot published{}, current{};
Config config{};
bool suspended = false, initialized = false;
using Action = PageTurner::Action;
using Mode = PageTurner::Mode;
uint32_t captureAt = 0, captureBadReports = 0, issued = 0;
char bindingPeer[18]{};
uint32_t generation = 0, stoppedGeneration = UINT32_MAX;
uint32_t switchAt = 0, passkeySince = 0, retryAt = 0;
char nextPeer[18]{}, connectingPeer[18]{}, forgetting[18]{};
bool armSelected = false, scanRequested = false;
auto &host = BleKeyboardHost::getInstance();
void message(const char *value) {
  snprintf(current.message, sizeof(current.message), "%s", value);
}
bool save(const Config &value) {
  Preferences p;
  if (!p.begin("freeink-turner", false)) {
    message("无法保存翻页器设置");
    return false;
  }
  const bool ok = p.putBytes("link", &value, sizeof(value)) == sizeof(value);
  p.end();
  if (ok)
    config = value;
  else
    message("无法保存翻页器设置");
  return ok;
}
void load() {
  Preferences p;
  Config value{};
  if (p.begin("freeink-turner", true)) {
    // The connection preferences are the prefix of the original NVS record.
    uint8_t record[192];
    size_t size = p.getBytes("link", record, sizeof(record));
    if (!size)
      size = p.getBytes("config", record, sizeof(record));
    if (size >= sizeof(value) && size <= sizeof(record)) {
      memcpy(&value, record, sizeof(value));
      value.selected[17] = 0;
      if (value.enabled <= 1)
        config = value;
    }
    p.end();
  }
}
bool paired(const char *address) {
  for (unsigned i = 0; i < host.pairedCount(); ++i)
    if (!strcmp(host.paired(i).addr, address))
      return true;
  return false;
}
void resetCapture() {
  current.mode = Mode::Idle;
  current.slot = current.conflict = current.lastAction = Action::None;
  current.candidate = current.lastKey = 0;
  BleKeyboardHost::UsagePress ignored{};
  while (host.popUsage(ignored)) {
  }
  std::lock_guard<std::mutex> lock(mutex);
  eventTail = eventHead;
}
void bindingKey(const char *address, char (&out)[16]) {
  unsigned n = 0;
  out[n++] =
      'm'; // Semantic usage mappings, separate from the old raw byte format.
  for (const char *c = address; *c && n < 13; ++c)
    if (*c != ':')
      out[n++] = *c;
  out[n] = 0;
}
void syncPeer() {
  const char *peer = host.isConnected() ? host.connectedAddr() : "";
  if (!strcmp(peer, bindingPeer))
    return;
  if (current.mode != Mode::Idle)
    message("设备已断开，原设置已保留");
  resetCapture();
  snprintf(bindingPeer, sizeof(bindingPeer), "%s", peer);
  memset(current.bindings, 0, sizeof(current.bindings));
  if (!*peer)
    return;
  char key[16];
  bindingKey(peer, key);
  Preferences p;
  if (p.begin("freeink-turner", true)) {
    uint32_t saved[3]{};
    if (p.getBytes(key, saved, sizeof(saved)) == sizeof(saved))
      memcpy(current.bindings, saved, sizeof(saved));
    p.end();
  }
}
Action defaultAction(uint32_t key) {
  switch (key) {
  case 0x70050:
  case 0x70052:
  case 0x7004b:
    return Action::Previous;
  case 0x7004f:
  case 0x70051:
  case 0x7004e:
  case 0x7002c:
    return Action::Next;
  default:
    return Action::None;
  }
}
Action resolve(uint32_t key) {
  for (unsigned i = 0; i < 3; ++i)
    if (current.bindings[i] == key)
      return Action(i + 1);
  auto action = defaultAction(key);
  return action != Action::None && !current.bindings[unsigned(action) - 1]
             ? action
             : Action::None;
}
void processInput() {
  RawButtonEvent raw{};
  while (host.popRawButton(raw)) {
  }
  KeyEvent key{};
  while (host.popKey(key)) {
  }
  BleKeyboardHost::UsagePress press{};
  while (host.popUsage(press)) {
    if (!*bindingPeer || strcmp(bindingPeer, config.selected))
      continue;
    const auto action = resolve(press.key);
    if (current.mode != Mode::Idle) {
      if (current.mode == Mode::Learn && current.candidate)
        continue;
      current.message[0] = 0;
      current.lastKey = press.key;
      current.lastAction = action;
      current.conflict = Action::None;
      if (current.mode == Mode::Learn) {
        if (action != Action::None && action != current.slot)
          current.conflict = action;
        else
          current.candidate = press.key;
      }
      continue;
    }
    if (action == Action::None)
      continue;
    std::lock_guard<std::mutex> lock(mutex);
    const auto next = uint8_t((eventHead + 1) % 16);
    if (suspended || next == eventTail)
      continue;
    auto &event = events[eventHead];
    event.action = action;
    event.atMs = press.atMs;
    snprintf(event.address, sizeof(event.address), "%s", bindingPeer);
    eventHead = next;
  }
}
void captureCommand(const PageTurner::Request &r) {
  if (r.command == Command::CancelCapture) {
    resetCapture();
    return;
  }
  if (!config.enabled || !host.isConnected() ||
      strcmp(host.connectedAddr(), bindingPeer) || !*bindingPeer ||
      strcmp(bindingPeer, r.address) || strcmp(bindingPeer, config.selected)) {
    message("设备已断开，原设置已保留");
    return;
  }
  if (r.command == Command::Test || r.command == Command::Learn) {
    resetCapture();
    captureAt = millis();
    captureBadReports = host.invalidReports();
    current.mode = r.command == Command::Test ? Mode::Test : Mode::Learn;
    current.slot = Action(r.value);
    return;
  }
  if (current.mode != Mode::Learn || current.slot != Action(r.value))
    return;
  uint32_t value = 0;
  if (r.command == Command::Disable)
    value = UINT32_MAX;
  if (r.command == Command::Save) {
    value = current.candidate;
    if (!value)
      return;
  }
  if (r.command == Command::Reset) {
    for (unsigned i = 0; i < 3; ++i) {
      auto key = current.bindings[i];
      if (i + 1 != r.value && defaultAction(key) == current.slot) {
        current.candidate = 0;
        current.lastKey = key;
        current.conflict = Action(i + 1);
        return;
      }
    }
  }
  uint32_t updated[3];
  memcpy(updated, current.bindings, sizeof(updated));
  updated[r.value - 1] = value;
  Preferences p;
  char key[16];
  bindingKey(bindingPeer, key);
  if (!p.begin("freeink-turner", false) ||
      p.putBytes(key, updated, sizeof(updated)) != sizeof(updated)) {
    message("保存失败，请重试");
    return;
  }
  p.end();
  memcpy(current.bindings, updated, sizeof(updated));
  resetCapture();
}
void execute(const PageTurner::Request &r) {
  current.ticket = r.ticket;
  current.message[0] = 0;
  if (r.command >= Command::Learn) {
    captureCommand(r);
    return;
  }
  if (r.command == Command::Scan && !config.enabled) {
    Config value = config;
    value.enabled = 1;
    if (!save(value))
      return;
    retryAt = 0;
  }
  if (r.command == Command::Scan) {
    nextPeer[0] = connectingPeer[0] = 0;
    if (host.isRunning() && !host.isConnected())
      host.disconnect();
    armSelected = false;
    scanRequested = true;
    switchAt = millis();
    return;
  }
  if (r.command == Command::StopScan) {
    scanRequested = false;
    if (host.isRunning())
      host.stopScan();
    armSelected = !host.isConnected();
    return;
  }
  if (r.command == Command::Enable) {
    Config value = config;
    value.enabled = r.value ? 1 : 0;
    if (save(value)) {
      scanRequested = false;
      nextPeer[0] = connectingPeer[0] = 0;
      retryAt = 0;
      armSelected = value.enabled;
      if (!value.enabled) {
        resetCapture();
        host.stopScan();
      }
    }
    return;
  }
  if (!config.enabled || !host.isRunning() || host.isStopping()) {
    message("请先打开翻页器");
    return;
  }
  switch (r.command) {
  default:
    break;
  case Command::Connect: {
    scanRequested = false;
    host.stopScan();
    if (!paired(r.address) &&
        host.pairedCount() >= BleKeyboardHost::kMaxBonds) {
      message("配对列表已满，请先移除不用的设备");
      break;
    }
    if (host.isConnected() && !strcmp(host.connectedAddr(), r.address))
      break;
    armSelected = false;
    connectingPeer[0] = 0;
    switchAt = millis();
    snprintf(nextPeer, sizeof(nextPeer), "%s", r.address);
    host.disconnect();
    break;
  }
  case Command::Disconnect:
    scanRequested = false;
    nextPeer[0] = connectingPeer[0] = 0;
    armSelected = false;
    host.disconnect();
    break;
  case Command::Reconnect:
    scanRequested = false;
    nextPeer[0] = connectingPeer[0] = 0;
    host.stopScan();
    if (!host.isConnected() || strcmp(host.connectedAddr(), config.selected))
      host.disconnect();
    armSelected =
        !host.isConnected() || strcmp(host.connectedAddr(), config.selected);
    if (!config.selected[0]) {
      armSelected = false;
      message("请先选择一个翻页器");
    }
    break;
  case Command::Forget:
    scanRequested = false;
    nextPeer[0] = connectingPeer[0] = 0;
    host.forget(r.address);
    snprintf(forgetting, sizeof(forgetting), "%s", r.address);
    armSelected = false;
    break;
  }
}
void step() {
  if (!initialized) {
    load();
    if (!config.enabled)
      host.loadBonds();
    initialized = true;
    armSelected = config.enabled;
  }
  bool sleep;
  uint32_t sequence;
  {
    std::lock_guard<std::mutex> lock(mutex);
    sleep = suspended;
    sequence = generation;
  }
  if (sleep) {
    scanRequested = false;
    nextPeer[0] = connectingPeer[0] = 0;
    resetCapture();
    host.stopScan();
    host.end(0);
    RawButtonEvent raw;
    KeyEvent key;
    while (host.popRawButton(raw)) {
    }
    while (host.popKey(key)) {
    }
    std::lock_guard<std::mutex> lock(mutex);
    requestTail = requestHead;
    eventTail = eventHead;
    if (!host.isRunning() && !host.isStopping())
      stoppedGeneration = sequence;
  } else {
    PageTurner::Request r{};
    for (unsigned n = 0; n < 8; ++n) {
      {
        std::lock_guard<std::mutex> lock(mutex);
        if (requestTail == requestHead)
          break;
        r = requests[requestTail];
        requestTail = uint8_t((requestTail + 1) % 8);
      }
      execute(r);
    }
    if (!config.enabled || host.isStopping()) {
      scanRequested = false;
      nextPeer[0] = connectingPeer[0] = 0;
      host.end(0);
    } else if (!host.isRunning() && int32_t(millis() - retryAt) >= 0) {
      retryAt = millis() + 4000;
      if (host.begin("PicoInk")) {
        host.disconnect();
        armSelected = !scanRequested;
      } else
        message("无法启动翻页器，请重试");
    }
    if (config.enabled && host.isRunning() && !host.isStopping()) {
      host.poll();
      if (current.scanning && !host.isScanning() && !scanRequested &&
          !nextPeer[0] && !connectingPeer[0] && !host.isConnected())
        armSelected = true;
      if (!scanRequested && armSelected && config.selected[0] &&
          !host.isConnected() && !host.isConnecting() && !host.isScanning()) {
        armSelected = false;
        if (!host.armSelectedPeerReconnect(config.selected))
          message("无法重连，请重新选择设备");
      }
      if (scanRequested) {
        if (!host.isScanning() && !host.isConnecting())
          host.startScan(15000);
        if (host.isScanning())
          scanRequested = false;
        else if (millis() - switchAt >= 5000) {
          scanRequested = false;
          armSelected = true;
          message("搜索失败，请重试");
        }
      }
      if (nextPeer[0]) {
        if (!host.isConnected() && !host.isConnecting() &&
            host.connectOnly(nextPeer)) {
          memcpy(connectingPeer, nextPeer, sizeof(nextPeer));
          nextPeer[0] = 0;
        } else if (millis() - switchAt >= 5000) {
          nextPeer[0] = 0;
          armSelected = true;
          message("暂时无法连接，请重试");
        }
      }
      char error[48];
      if (host.takeConnectFailure(error, sizeof(error))) {
        if (connectingPeer[0]) {
          host.disconnect();
          connectingPeer[0] = 0;
          armSelected = true;
        }
        if (strstr(error, "airing") || strstr(error, "secure") ||
            strstr(error, "passkey"))
          message("配对失败，请重新进入配对模式");
        else if (strstr(error, "notif") || strstr(error, "subscri"))
          message("设备拒绝按键通知，请重新连接");
        else if (strstr(error, "report") || strstr(error, "service") ||
                 strstr(error, "Not a HID"))
          message("设备未提供可用的 HID 按键服务");
        else if (strstr(error, "timed out") || strstr(error, "timeout"))
          message("连接超时，请唤醒设备后重试");
        else
          message("连接失败，请检查翻页器后重试");
      }
      const char *expected =
          connectingPeer[0] ? connectingPeer : config.selected;
      if (host.isConnected() && expected[0] &&
          (!strcmp(host.connectedVia(), expected) ||
           !strcmp(host.connectedAddr(), expected)) &&
          (connectingPeer[0] ||
           strcmp(config.selected, host.connectedAddr()))) {
        Config value = config;
        snprintf(value.selected, sizeof(value.selected), "%s",
                 host.connectedAddr());
        if (!save(value)) {
          host.disconnect();
          armSelected = true;
        }
        connectingPeer[0] = 0;
      }
      syncPeer();
      if (current.mode == Mode::Learn && !current.candidate &&
          millis() - captureAt >= 30000) {
        resetCapture();
        message("学习超时，原设置已保留");
      }
      if (current.mode != Mode::Idle && !current.candidate &&
          host.invalidReports() != captureBadReports) {
        captureBadReports = host.invalidReports();
        message("按键报告与设备声明不符，请换一个键");
      }
      processInput();
      uint32_t passkey;
      if (host.takePairingPasskey(passkey)) {
        current.hasPasskey = true;
        current.passkey = passkey;
        passkeySince = millis();
      }
      if (current.hasPasskey &&
          (host.isConnected() || millis() - passkeySince >= 30000))
        current.hasPasskey = false;
      if (forgetting[0]) {
        bool found = false;
        for (uint8_t i = 0; i < host.pairedCount(); ++i)
          found |= !strcmp(host.paired(i).addr, forgetting);
        if (!found) {
          Config value = config;
          if (!strcmp(value.selected, forgetting))
            value.selected[0] = 0;
          char key[16];
          bindingKey(forgetting, key);
          Preferences p;
          if (p.begin("freeink-turner", false)) {
            p.remove(key);
            p.end();
          }
          if (save(value))
            message("已移除设备");
          forgetting[0] = 0;
        }
      }
    }
  }
  if (!host.isConnected() && *bindingPeer)
    syncPeer();
  current.recognizable = host.hasUsageMap();
  current.phase = host.linkPhase();
  current.supported = true;
  current.enabled = config.enabled;
  current.running = host.isRunning();
  current.stopping = host.isStopping();
  current.connected = host.isConnected();
  current.connecting = host.isConnecting() || nextPeer[0] || connectingPeer[0];
  current.scanning = host.isScanning() || scanRequested;
  snprintf(current.selected, sizeof(current.selected), "%s", config.selected);
  snprintf(current.connectedAddress, sizeof(current.connectedAddress), "%s",
           host.connectedAddr());
  snprintf(current.connectedVia, sizeof(current.connectedVia), "%s",
           host.connectedVia());
  snprintf(current.connectedName, sizeof(current.connectedName), "%s",
           host.connectedName());
  current.deviceCount = host.copyDiscovered(current.devices);
  std::sort(current.devices, current.devices + current.deviceCount,
            [](const auto &a, const auto &b) {
              return a.rssi != b.rssi ? a.rssi > b.rssi
                                      : strcmp(a.addr, b.addr) < 0;
            });
  current.pairedCount = host.pairedCount();
  for (uint8_t i = 0; i < current.pairedCount; ++i)
    current.paired[i] = host.paired(i);
  {
    std::lock_guard<std::mutex> lock(mutex);
    published = current;
  }
}
void worker(void *) {
  for (;;) {
    step();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
} // namespace turner
bool PageTurner::supported() { return true; }
bool PageTurner::begin() {
  std::lock_guard<std::mutex> lock(turner::mutex);
  if (turner::task)
    return true;
  return xTaskCreate(turner::worker, "page-turner", 6144, nullptr, 2,
                     &turner::task) == pdPASS;
}
bool PageTurner::request(const Request &r, uint32_t *ticket) {
  if (!begin() || r.command > Command::Test ||
      ((r.command == Command::Learn ||
        (r.command >= Command::Save && r.command <= Command::Disable)) &&
       (r.value < 1 || r.value > 3)) ||
      (r.command == Command::Enable && r.value > 1) ||
      !memchr(r.address, 0, sizeof(r.address)))
    return false;
  std::lock_guard<std::mutex> lock(turner::mutex);
  if (turner::suspended)
    return false;
  const auto next = uint8_t((turner::requestHead + 1) % 8);
  if (next == turner::requestTail)
    return false;
  auto &queued = turner::requests[turner::requestHead];
  queued = r;
  queued.ticket = ++turner::issued;
  if (ticket)
    *ticket = queued.ticket;
  for (char &c : queued.address) {
    if (c >= 'A' && c <= 'F')
      c += 'a' - 'A';
  }
  turner::requestHead = next;
  return true;
}
PageTurner::Snapshot PageTurner::snapshot() {
  std::lock_guard<std::mutex> lock(turner::mutex);
  auto s = turner::published;
  s.supported = true;
  return s;
}
bool PageTurner::pop(Event &e) {
  std::lock_guard<std::mutex> lock(turner::mutex);
  while (turner::eventTail != turner::eventHead) {
    const auto &event = turner::events[turner::eventTail];
    turner::eventTail = uint8_t((turner::eventTail + 1) % 16);
    if (!turner::suspended && turner::published.connected &&
        !strcmp(event.address, turner::published.connectedAddress)) {
      e = event;
      return true;
    }
  }
  return false;
}
bool PageTurner::suspend() {
  std::lock_guard<std::mutex> lock(turner::mutex);
  if (!turner::task)
    return true;
  if (!turner::suspended) {
    turner::suspended = true;
    ++turner::generation;
  }
  return turner::stoppedGeneration == turner::generation;
}
void PageTurner::resume() {
  std::lock_guard<std::mutex> lock(turner::mutex);
  if (turner::suspended) {
    turner::suspended = false;
    ++turner::generation;
  }
}
} // namespace freeink
#else
namespace freeink {
bool PageTurner::supported() { return false; }
bool PageTurner::begin() { return false; }
bool PageTurner::request(const Request &, uint32_t *) { return false; }
PageTurner::Snapshot PageTurner::snapshot() { return {}; }
bool PageTurner::pop(Event &) { return false; }
bool PageTurner::suspend() { return true; }
void PageTurner::resume() {}
} // namespace freeink
#endif
namespace freeink {
PageTurner &PageTurner::instance() {
  static PageTurner service;
  return service;
}
} // namespace freeink
