#pragma once
#include <Arduino.h>
#include "config.h"

struct Target {
  bool active = false;
  int16_t x = 0, y = 0;     // mm, +x right, +y forward
  int16_t speed = 0;        // cm/s, negative = approaching
  uint16_t res = 0;         // mm
  float dist = 0;           // mm
  float angle = 0;          // deg, + right
  uint32_t lastChange = 0;  // millis() of last x/y/speed change
  bool held() const { return active && millis() - lastChange > HELD_MS; }
};

enum LinkState { LINK_SEARCHING, LINK_FOUND };

class Radar {
 public:
  void begin();
  void poll();             // call often: drains UART, runs the scanner
  void rescan();           // forget the link and scan again

  Target t[3];
  LinkState link = LINK_SEARCHING;
  uint32_t baud = 0;
  int rxPin = RADAR_PIN_A;
  uint32_t good = 0, bad = 0;
  uint32_t rxBytes = 0;     // raw bytes seen (diagnostics)
  uint8_t lastBytes[12] = {0};
  uint8_t raw[30] = {0};    // last valid raw LD2450-format frame (for the full-resolution BLE stream)
  uint32_t lastFrameMs = 0;
  uint32_t frameSeq = 0;   // increments on every valid frame
  float fps = 0;

 private:
  struct Cand { uint32_t baud; int pin; };
  Cand cands[24];
  int ncand = 0, cidx = 0;
  uint32_t candStart = 0;
  int streak = 0;
  uint8_t buf[30];
  int pos = 0;
  uint32_t fpsT = 0, fpsN = 0;

  void buildCandidates();
  void openCandidate();
  void feed(uint8_t b);
  bool decode();
  void save();
};

extern Radar radar;
