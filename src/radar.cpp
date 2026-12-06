#include "radar.h"
#include <Preferences.h>
#include <math.h>

Radar radar;
static Preferences prefs;

static const uint8_t HDR[4] = {0xAA, 0xFF, 0x03, 0x00};
static const uint32_t BAUDS[] = {9600, 256000, 115200, 57600, 38400, 19200, 230400, 460800};

void Radar::begin() {
  buildCandidates();
  openCandidate();
}

void Radar::buildCandidates() {
  ncand = 0;
  prefs.begin("radar", true);
  uint32_t rb = prefs.getUInt("baud", 0);
  int rp = prefs.getInt("pin", 0);
  prefs.end();
  if (rb && rp) cands[ncand++] = {rb, rp};
  for (uint32_t b : BAUDS)
    for (int p : {RADAR_PIN_A, RADAR_PIN_B})
      if (ncand < 24 && !(b == rb && p == rp)) cands[ncand++] = {b, p};
  cidx = 0;
}

void Radar::openCandidate() {
  Cand c = cands[cidx];
  Serial1.end();
  Serial1.setRxBufferSize(1024);
  // TX pin = -1: this firmware never transmits to the radar.
  Serial1.begin(c.baud, SERIAL_8N1, c.pin, -1);
  baud = c.baud;
  rxPin = c.pin;
  pos = 0;
  streak = 0;
  candStart = millis();
}

void Radar::rescan() {
  link = LINK_SEARCHING;
  for (auto& x : t) x = Target();
  buildCandidates();
  openCandidate();
}

void Radar::save() {
  prefs.begin("radar", false);
  prefs.putUInt("baud", baud);
  prefs.putInt("pin", rxPin);
  prefs.end();
}

static int16_t signMag(uint16_t raw) {
  int v = raw & 0x7FFF;
  return (raw & 0x8000) ? v : -v;  // bit15 set = positive
}

bool Radar::decode() {
  Target n[3];
  uint32_t now = millis();
  for (int i = 0; i < 3; i++) {
    const uint8_t* s = buf + 4 + i * 8;
    uint16_t rx = s[0] | (s[1] << 8), ry = s[2] | (s[3] << 8);
    uint16_t rs = s[4] | (s[5] << 8), rr = s[6] | (s[7] << 8);
    if (!(rx | ry | rs | rr)) continue;  // empty slot
    int16_t x = signMag(rx), y = signMag(ry), sp = signMag(rs);
    if (abs(x) > 8000 || y <= 0 || y > 8000 || abs(sp) > 1000 || rr > 2000) return false;
    n[i].active = true;
    n[i].x = x;
    n[i].y = y;
    n[i].speed = sp;
    n[i].res = rr;
    n[i].dist = sqrtf((float)x * x + (float)y * y);
    n[i].angle = atan2f(x, y) * 57.29578f;
  }
  for (int i = 0; i < 3; i++) {
    bool same = t[i].active && n[i].active && t[i].x == n[i].x && t[i].y == n[i].y &&
                t[i].speed == n[i].speed;
    n[i].lastChange = same ? t[i].lastChange : now;
    t[i] = n[i];
  }
  return true;
}

void Radar::feed(uint8_t b) {
  if (pos < 4) {
    if (b == HDR[pos]) {
      buf[pos++] = b;
    } else {
      pos = (b == HDR[0]) ? 1 : 0;
      if (pos) buf[0] = b;
    }
    return;
  }
  buf[pos++] = b;
  if (pos < 30) return;
  pos = 0;
  bool ok = buf[28] == 0x55 && buf[29] == 0xCC && decode();
  if (!ok) {
    bad++;
    streak = 0;
    return;
  }
  memcpy(raw, buf, 30);
  good++;
  fpsN++;
  frameSeq++;
  lastFrameMs = millis();
  if (link == LINK_SEARCHING && ++streak >= SCAN_NEED_FRAMES) {
    link = LINK_FOUND;
    save();
  }
}

void Radar::poll() {
  while (Serial1.available()) {
    uint8_t b = Serial1.read();
    rxBytes++;
    memmove(lastBytes, lastBytes + 1, 11);
    lastBytes[11] = b;
    feed(b);
  }
  uint32_t now = millis();

  if (now - fpsT >= 1000) {
    fps = fpsN * 1000.0f / (now - fpsT);
    fpsN = 0;
    fpsT = now;
  }

  if (link == LINK_SEARCHING) {
    if (now - candStart > SCAN_DWELL_MS) {
      cidx = (cidx + 1) % ncand;
      openCandidate();
    }
  } else if (now - lastFrameMs > SILENT_MS) {
    rescan();  // link lost
  }
}
