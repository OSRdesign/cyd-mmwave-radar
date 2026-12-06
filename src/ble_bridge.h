#pragma once
#include <Arduino.h>
#include "radar.h"

// Presents the CYD as an "HLK-LD2451_xxxx" BLE radar (service 0xFFF0,
// notify 0xFFF1) and streams LD2451-format frames converted from the
// LD2452 targets, so the cyberdeck mmwave-radar app can connect unchanged.
class BleBridge {
 public:
  void begin();
  void update(const Radar& r);   // call every loop
  bool connected() const { return _connected; }
  const char* name() const { return _name; }

  volatile bool _connected = false;

 private:
  char _name[24] = "";
  uint32_t _lastSeq = 0, _lastSend = 0, _rawSeq = 0;
  static size_t buildFrame(const Radar& r, uint8_t* out);
};

extern BleBridge ble;
