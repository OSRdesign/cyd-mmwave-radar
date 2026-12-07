# CYD mmWave Radar

A pocket mmWave radar for the **ESP32-2432S028 "Cheap Yellow Display" (CYD)** and an
**HLK-LD2452** (LD2450 family) 24 GHz sensor. It shows up to three targets live on the CYD's
touch screen and streams the same data over Bluetooth LE to the
[`mmwave-radar` app](https://github.com/OSRdesign/cyberdeck-zero-apps/tree/main/apps/mmwave-radar)
running on a CyberdeckZero, with no changes to that app.

![The four screens](docs/img/screens-overview.png)

> The images are **renders**: `docs/render_ui.py` redraws the screens from sample data with the
> same geometry and palette as `src/ui.cpp`. They are not photos of the device.

## Features
- **Radar**: top-down ±60° view, range rings, three targets (T1 blue, T2 amber, T3 grey),
  2 s trails, speed arrows, "held" targets dimmed after 3 s without change.
- **Table**: x, y, distance, angle, speed (cm/s), direction, resolution.
- **Graph**: distance and speed of each target over the last 30 s.
- **Sensor**: link state, RX pin, baud, frames per second, good/bad frame counters, raw byte counter,
  screen rotation (0, 90, 180, 270), radar orientation (Normal, Mirror, Rotate 180), trails, hide held targets. Settings are saved.
- **Auto-detect**: scans bauds (9600, 256000, 115200, ...) on both CN1 data pins (IO22, IO27), needs three
  valid frames in a row, then remembers the working pair. Listen-only: the firmware never transmits to the radar.
- **Bluetooth LE bridge** (see below), one client at a time.

## Hardware
| Part | Notes |
|------|-------|
| ESP32-2432S028 (CYD) | ILI9341 320x240 touch, ESP32 |
| HLK-LD2452 (or LD2450) | UART, 9600 baud on the tested unit, ~19 frames/s |

![Wiring](docs/img/wiring.svg)

| Radar | CYD |
|-------|-----|
| 5V  | 5 V (VIN pad / USB 5 V) |
| GND | GND (CN1) |
| TX  | IO22 (CN1), or IO27 |
| RX  | not connected |

**Power the radar from 5 V.** CN1's 3V3 pin did not power the tested module: with it the radar sent nothing.
Mount the radar still; it detects motion.

## Build and flash
Requires [PlatformIO](https://platformio.org/) and git in your PATH (the touch library is fetched from GitHub).
```
pio run -t upload --upload-port COMx
pio device monitor
```
`platformio.ini` pins `espressif32@6.9.0` (Arduino core 2.x). Newer cores crash NimBLE-Arduino 1.4.3 at startup
(`esp_bt_controller_init` fails and the board reboot-loops with a white screen).
On Windows, if the upload crashes with a `UnicodeEncodeError` when output is redirected, set
`PYTHONIOENCODING=utf-8`.

### Display and touch notes (CYD revisions differ)
- Colours inverted: `-DTFT_INVERSION_ON=1` (enabled in `platformio.ini`; remove it if yours is normal).
- Panel is ST7789 (some 2-USB boards): use `-DST7789_DRIVER` instead of `-DILI9341_2_DRIVER`.
- Touch rotated or mirrored: edit the two `map(...)` calls in `handleTouch()` in `src/ui.cpp`.

## Bluetooth
The CYD advertises as **`HLK-LD2451_xxxx`** (service `0xAF30` in the advertisement, GATT service `0xFFF0`).
It exposes:

| Characteristic | Properties | Content |
|----------------|-----------|---------|
| `0xFFF1` | notify | LD2451-format frames converted from the LD2452 targets (one frame per notification) |
| `0xFFF3` | notify | the **raw** LD2450-family frames (`AA FF 03 00 ... 55 CC`), full resolution (mm, cm/s) |
| `0xFFF2` | write w/o response | present like the real module, ignored |

The cyberdeck app only talks Bluetooth to an LD2451, so the stock app works with `0xFFF1`:
set **Connection** to Bluetooth (or Auto) and pick `HLK-LD2451_xxxx`. The LD2451 format limits distance to whole
metres and speed to whole km/h.

### Full resolution (optional app patch)
[`patches/mmwave-radar-fullres-ble.patch`](patches/mmwave-radar-fullres-ble.patch) makes the app subscribe to
`0xFFF3` when a device offers it, otherwise `0xFFF1` (10 added lines in `ble_sys.hpp`, `bluez_backend.cpp`,
`CHANGELOG.md`; a real HLK-LD2451 is unaffected). From the root of the
`cyberdeck-zero-apps` checkout: `git apply mmwave-radar-fullres-ble.patch`, then rebuild the app.

Status: the firmware side is tested (a PC client received valid 30-byte frames on `0xFFF3` at ~19/s, and the
stock app connects over `0xFFF1`). The app patch has been applied and tested with the mmWave Radar app on the cyberdeck.

## Project layout
```
src/main.cpp         setup/loop and 2 s serial status line
src/radar.*          UART scanner + LD2450-family frame decoder
src/ble_bridge.*     NimBLE server: 0xFFF1 (LD2451 frames), 0xFFF3 (raw frames)
src/ui.*             touch UI, four pages, 8-bit sprite double buffer
docs/render_ui.py    regenerates docs/img/screen-*.png
patches/             optional patch for the cyberdeck app
```

## Protocol notes
- LD2450 family frame: `AA FF 03 00`, three 8-byte slots (x, y, speed, resolution; little-endian, sign-magnitude
  with bit 15 set meaning positive), `55 CC`. An empty slot is eight zero bytes.
- LD2451 frame: `F4 F3 F2 F1`, length (LE), count, alarm, per target `angle(+0x80) dist(m) dir speed(km/h) snr`,
  `F8 F7 F6 F5`; an empty frame has length 0 and is sent every 1.4 s.
- Serial debug (115200): `rxBytes=... last: ...` and `link= rx= baud= fps= good= bad= ble= heap=` every 2 s.

## Credits and license
MIT, see [LICENSE](LICENSE). The frame formats follow the decoders in the
[cyberdeck-zero-apps `mmwave-radar`](https://github.com/OSRdesign/cyberdeck-zero-apps/tree/main/apps/mmwave-radar) app.
