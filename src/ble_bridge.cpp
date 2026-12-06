#include "ble_bridge.h"
#include <NimBLEDevice.h>
#include <math.h>
#include <esp_mac.h>

BleBridge ble;
static NimBLECharacteristic* chNotify = nullptr;
static NimBLECharacteristic* chRaw = nullptr;  // 0xFFF3: raw LD2450-format frames, full resolution
static NimBLEServer* server = nullptr;

class SrvCb : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*) override {
    ble._connected = true;
    NimBLEDevice::getAdvertising()->stop();
  }
  void onDisconnect(NimBLEServer*) override {
    ble._connected = false;
    NimBLEDevice::getAdvertising()->start();
  }
};

void BleBridge::begin() {
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_BT);
  snprintf(_name, sizeof(_name), BLE_NAME_PREFIX "%02X%02X", mac[4], mac[5]);

  NimBLEDevice::init(_name);
  NimBLEDevice::setMTU(185);  // a frame is at most 27 bytes; default MTU (20 B payload) is too small
  server = NimBLEDevice::createServer();
  server->setCallbacks(new SrvCb());

  NimBLEService* svc = server->createService("FFF0");
  chNotify = svc->createCharacteristic("FFF1", NIMBLE_PROPERTY::NOTIFY);
  chRaw = svc->createCharacteristic("FFF3", NIMBLE_PROPERTY::NOTIFY);  // extension, ignored by stock apps
  svc->createCharacteristic("FFF2", NIMBLE_PROPERTY::WRITE_NR);  // present like the real module, ignored
  svc->start();

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(NimBLEUUID((uint16_t)0xAF30));  // same service the real module advertises
  adv->setScanResponse(true);
  adv->start();
}

// LD2451 frame: F4F3F2F1 | len(2,LE) | count | alarm | n x {angle,dist,dir,speed,snr} | F8F7F6F5
size_t BleBridge::buildFrame(const Radar& r, uint8_t* o) {
  uint8_t rec[15];
  int n = 0;
  for (int i = 0; i < 3; i++) {
    const Target& t = r.t[i];
    if (!t.active) continue;
    int ang = lroundf(t.angle);
    ang = constrain(ang, -90, 90);
    int dist = constrain((int)lroundf(t.dist / 1000.0f), 1, 255);       // whole metres
    int kmh = constrain((int)lroundf(fabsf((float)t.speed) * 0.036f), 0, 255);
    uint8_t* q = rec + n * 5;
    q[0] = (uint8_t)(ang + 0x80);
    q[1] = (uint8_t)dist;
    q[2] = t.speed < 0 ? 1 : (t.speed > 0 ? 0 : 2);  // 1 approaching, 0 receding, 2 still
    q[3] = (uint8_t)kmh;
    q[4] = 0x80;                                      // SNR unknown
    n++;
  }
  size_t k = 0;
  o[k++] = 0xF4; o[k++] = 0xF3; o[k++] = 0xF2; o[k++] = 0xF1;
  if (n == 0) {
    o[k++] = 0; o[k++] = 0;  // length 0 = empty frame
  } else {
    uint16_t len = 2 + 5 * n;
    o[k++] = len & 0xFF; o[k++] = len >> 8;
    o[k++] = n;
    o[k++] = 0;              // alarm
    memcpy(o + k, rec, n * 5);
    k += n * 5;
  }
  o[k++] = 0xF8; o[k++] = 0xF7; o[k++] = 0xF6; o[k++] = 0xF5;
  return k;
}

void BleBridge::update(const Radar& r) {
  if (!_connected || r.link != LINK_FOUND) return;
  uint32_t now = millis();

  // Full-resolution stream: every raw frame, unchanged (a stack skips it if nobody subscribed to 0xFFF3).
  if (r.frameSeq != _rawSeq) {
    _rawSeq = r.frameSeq;
    chRaw->setValue(r.raw, sizeof(r.raw));
    chRaw->notify();
  }

  bool any = r.t[0].active || r.t[1].active || r.t[2].active;
  bool newFrame = r.frameSeq != _lastSeq;
  bool due = any ? (newFrame && now - _lastSend >= BLE_FRAME_MS) : (now - _lastSend >= BLE_EMPTY_MS);
  if (!due) return;
  _lastSeq = r.frameSeq;
  _lastSend = now;
  uint8_t f[32];
  size_t n = buildFrame(r, f);
  chNotify->setValue(f, n);
  chNotify->notify();
}
