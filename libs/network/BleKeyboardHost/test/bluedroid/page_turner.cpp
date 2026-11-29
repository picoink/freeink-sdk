#define main transportScenarios
#include "lifecycle.cpp"
#undef main
#include "../../src/PageTurner.cpp"
using Turner = freeink::PageTurner;
static auto &service = Turner::instance();
static auto &hid = BleKeyboardHost::getInstance();
static void command(Turner::Command c, unsigned value = 0) {
  Turner::Request r{};
  r.command = c;
  r.value = value;
  strcpy(r.address, service.snapshot().connectedAddress);
  assert(service.request(r));
  freeink::turner::step();
}
static void report(uint8_t usage) {
  uint8_t r[8] = {0, 0, usage, 0, 0, 0, 0, 0};
  esp_ble_gattc_cb_param_t n{};
  n.notify.conn_id = 7;
  n.notify.handle = 12;
  n.notify.value = r;
  n.notify.value_len = 8;
  event(ESP_GATTC_NOTIFY_EVT, n);
  freeink::turner::step();
}
int main() {
  assert(service.begin());
  freeink::turner::step();
  assert(!service.snapshot().enabled);
  command(Turner::Command::Enable, 1);
  registered();
  freeink::turner::step();
  Turner::Request select{};
  select.command = Turner::Command::Connect;
  strcpy(select.address, "01:02:03:04:05:06");
  assert(service.request(select));
  freeink::turner::step();
  // Only a completed link becomes the active device.
  assert(!service.snapshot().selected[0]);
  completeDiscovery(hid);
  freeink::turner::step();
  assert(!strcmp(service.snapshot().selected, select.address));
  Turner::Event e{};
  report(0x4f);
  report(0x4f);
  report(0);
  report(0x4f);
  report(0);
  assert(service.pop(e) && e.action == Turner::Action::Next &&
         !strcmp(e.address, select.address));
  assert(service.pop(e) && !service.pop(e));
  // An existing default binding conflicts, then the first valid press locks.
  command(Turner::Command::Learn, 2);
  report(0x50);
  report(0);
  assert(service.snapshot().conflict == Turner::Action::Previous &&
         !service.snapshot().candidate);
  static const uint8_t consumer[] = {0x85, 3,  5,    12, 0x19, 0, 0x2a, 0xff, 3,
                                     0x75, 16, 0x95, 1,  0x81, 0};
  hid.setUsageMap(consumer, sizeof(consumer));
  auto media = [&](uint8_t key) {
    uint8_t r[] = {key, 0};
    esp_ble_gattc_cb_param_t n{};
    n.notify.conn_id = 7;
    n.notify.handle = 12;
    n.notify.value = r;
    n.notify.value_len = 2;
    event(ESP_GATTC_NOTIFY_EVT, n);
    freeink::turner::step();
  };
  media(0xe9);
  media(0xe9);
  media(0);
  media(0xea);
  assert(service.snapshot().candidate == 0xc00e9 && !service.pop(e));
  Preferences::saveOk = false;
  command(Turner::Command::Save, 2);
  assert(service.snapshot().candidate == 0xc00e9 &&
         !service.snapshot().bindings[1]);
  Preferences::saveOk = true;
  command(Turner::Command::Save, 2);
  assert(service.snapshot().bindings[1] == 0xc00e9);
  command(Turner::Command::Test);
  media(0xe9);
  media(0);
  assert(service.snapshot().lastAction == Turner::Action::Next &&
         !service.pop(e));
  command(Turner::Command::CancelCapture);
  media(0xe9);
  media(0);
  assert(service.pop(e) && e.action == Turner::Action::Next && !service.pop(e));
  command(Turner::Command::Learn, 2);
  nowMs += 30001;
  freeink::turner::step();
  assert(service.snapshot().mode == Turner::Mode::Idle &&
         service.snapshot().bindings[1] == 0xc00e9);
  command(Turner::Command::Learn, 2);
  media(0xea);
  command(Turner::Command::CancelCapture);
  assert(service.snapshot().bindings[1] == 0xc00e9 &&
         !service.snapshot().candidate);
  command(Turner::Command::Scan);
  assert(hid.isConnected());
  command(Turner::Command::StopScan);
  assert(hid.isConnected());
  // Complete any outstanding scan controller acknowledgements.
  gap(ESP_GAP_BLE_SET_EXT_SCAN_PARAMS_COMPLETE_EVT);
  command(Turner::Command::Learn, 2);
  media(0xe9);
  // A second peer never removes the previous bond.
  strcpy(select.address, "11:12:13:14:15:16");
  assert(service.request(select));
  freeink::turner::step();
  assert(!strcmp(service.snapshot().selected, "01:02:03:04:05:06"));
  closed();
  freeink::turner::step();
  completeDiscovery(hid);
  freeink::turner::step();
  assert(service.snapshot().pairedCount == 2 &&
         !strcmp(service.snapshot().selected, select.address));
  assert(service.snapshot().mode == Turner::Mode::Idle &&
         !service.snapshot().bindings[1]);
  // Read back the first device's persisted binding after returning to it.
  strcpy(select.address, "01:02:03:04:05:06");
  assert(service.request(select));
  freeink::turner::step();
  closed();
  freeink::turner::step();
  completeDiscovery(hid);
  freeink::turner::step();
  assert(service.snapshot().bindings[1] == 0xc00e9);
  // A failed handoff returns to the selected radio peer and preserves both
  // bonds.
  Turner::Request missing = select;
  strcpy(missing.address, "aa:bb:cc:dd:ee:ff");
  assert(service.request(missing));
  freeink::turner::step();
  closed();
  freeink::turner::step();
  esp_ble_gattc_cb_param_t failure{};
  memcpy(failure.open.remote_bda, peer, 6);
  failure.open.status = 1;
  event(ESP_GATTC_OPEN_EVT, failure);
  freeink::turner::step();
  freeink::turner::step();
  freeink::turner::step();
  assert(!strcmp(peerText, select.address));
  completeDiscovery(hid);
  freeink::turner::step();
  assert(service.snapshot().pairedCount == 2 &&
         !strcmp(service.snapshot().connectedAddress, select.address));
  Preferences::saveOk = false;
  command(Turner::Command::Enable, 0);
  assert(service.snapshot().enabled);
  Preferences::saveOk = true;
  Turner::Request r{};
  // Sleep waits for the worker's current-generation acknowledgement and GATT.
  assert(!service.suspend());
  assert(!service.request(r));
  freeink::turner::step();
  assert(!service.suspend());
  closed();
  freeink::turner::step();
  event(ESP_GATTC_UNREG_EVT);
  freeink::turner::step();
  assert(service.suspend());
  assert(!service.pop(e));
  service.resume();
  nowMs += 4001;
  freeink::turner::step();
  assert(service.snapshot().enabled && hid.isRunning());
  registered();
  // Reconnect may already have issued an open. Shutdown waits for its
  // cancellation.
  assert(hid.isConnecting());
  // A second suspend cannot reuse the previous cycle's acknowledgement.
  assert(!service.suspend());
  freeink::turner::step();
  event(ESP_GATTC_CANCEL_OPEN_EVT);
  freeink::turner::step();
  event(ESP_GATTC_UNREG_EVT);
  freeink::turner::step();
  assert(service.suspend());
  service.resume();
  command(Turner::Command::Enable, 0);
  nowMs += 180000;
  freeink::turner::step();
  assert(!service.snapshot().enabled && !hid.isRunning() &&
         !hid.isConnecting());
  puts("Page turner exclusive connections, semantic capture, persistence "
       "failure, "
       "cancellation and sleep generation tests passed");
}
