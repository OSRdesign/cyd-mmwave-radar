#pragma once
#include <Arduino.h>

// ---- Radar UART on the CN1 connector (GND, IO22, IO27, 3V3) -------------
// The radar's TX must go to one of these two pins. Firmware auto-detects
// which one (listen only: we never transmit to the radar).
#define RADAR_PIN_A 22
#define RADAR_PIN_B 27

// ---- Touch (XPT2046 on its own SPI bus) ---------------------------------
#define TP_CLK 25
#define TP_MISO 39
#define TP_MOSI 32
#define TP_CS 33

// ---- Screen -------------------------------------------------------------
#define SCR_LONG 320   // panel long side; the UI size is chosen at runtime by the rotation setting
#define SCR_SHORT 240
#define TAB_H 26

// ---- Timing -------------------------------------------------------------
#define SCAN_DWELL_MS 1500   // time spent on each baud/pin candidate
#define SCAN_NEED_FRAMES 3   // consecutive good frames to declare "found"
#define SILENT_MS 3000       // no frame for this long -> link lost, rescan
#define HELD_MS 3000         // unchanged target for this long -> "held"
#define TRAIL_LEN 20         // 2 s at 100 ms
#define TRAIL_STEP_MS 100
#define GRAPH_LEN 120        // 30 s at 250 ms
#define GRAPH_STEP_MS 250

// ---- Bluetooth (mimics an HLK-LD2451 so the cyberdeck app accepts it) ----
#define BLE_NAME_PREFIX "HLK-LD2451_"
#define BLE_FRAME_MS 100        // min spacing between target frames
#define BLE_EMPTY_MS 1400       // heartbeat "no target" frame period
