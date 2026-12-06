#include <Arduino.h>
#include "config.h"
#include "radar.h"
#include "ble_bridge.h"
#include "ui.h"

void setup() {
  Serial.begin(115200);
  uiBegin();      // allocate the sprite first, while the heap is unfragmented
  radar.begin();
  ble.begin();
  Serial.printf("BLE name: %s\n", ble.name());
}

void loop() {
  radar.poll();
  ble.update(radar);
  uiLoop();
  static uint32_t lastLog = 0;
  if (millis() - lastLog > 2000) {
    lastLog = millis();
    Serial.printf("rxBytes=%lu last:", (unsigned long)radar.rxBytes);
    for (uint8_t b : radar.lastBytes) Serial.printf(" %02X", b);
    Serial.println();
    Serial.printf("link=%d rx=IO%d baud=%lu fps=%.1f good=%lu bad=%lu ble=%d heap=%u\n", radar.link,
                  radar.rxPin, (unsigned long)radar.baud, radar.fps, (unsigned long)radar.good,
                  (unsigned long)radar.bad, ble.connected(), ESP.getFreeHeap());
  }
}
