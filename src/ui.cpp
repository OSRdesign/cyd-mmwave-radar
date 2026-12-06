#include "ui.h"
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>
#include <SPI.h>
#include <Preferences.h>
#include <math.h>
#include "config.h"
#include "radar.h"
#include "ble_bridge.h"

static TFT_eSPI tft;
static TFT_eSprite spr(&tft);
static SPIClass touchSPI(VSPI);
static XPT2046_Touchscreen ts(TP_CS, 36);
static Preferences prefs;

// ---- palette (RGB565) ---------------------------------------------------
#define C_BG 0x0841
#define C_GRID 0x2965
#define C_TXT 0xDEFB
#define C_DIM 0x7BEF
#define C_ACC 0x2DFF
#define C_OK 0x3E8A
#define C_WARN 0xFD20
#define C_BAD 0xF9A6
static const uint16_t TCOL[3] = {0x3D7F /*blue*/, 0xFD20 /*amber*/, 0xBDF7 /*light grey*/};

// Logical screen size follows the rotation setting (landscape 320x240, portrait 240x320).
static int SCR_W = SCR_LONG, SCR_H = SCR_SHORT, AREA_H = SCR_SHORT - TAB_H;
static bool portrait() { return SCR_W < SCR_H; }

enum Page { P_RADAR, P_TABLE, P_GRAPH, P_SENSOR, P_COUNT };
static const char* PAGE_NAMES[] = {"Radar", "Table", "Graph", "Sensor"};
static Page page = P_RADAR;

// ---- settings -----------------------------------------------------------
static int rangeMode = 0;  // 0 auto, 1=2m, 2=4m, 3=6m
static int orient = 0;     // 0 normal, 1 mirror, 2 rotate180 (radar view)
static int rotIdx = 0;     // screen rotation, 0..3 = 0/90/180/270 degrees
static bool trails = true, hideHeld = false, paused = false;

// ---- runtime state ------------------------------------------------------
struct Pt { int16_t x, y; };
static Pt trail[3][TRAIL_LEN];
static uint8_t trailN[3], trailHead[3];
static uint32_t trailT = 0;
static int16_t gDist[3][GRAPH_LEN], gSpd[3][GRAPH_LEN];  // INT16_MIN = no data
static int gHead = 0;
static uint32_t gT = 0;
static float autoRange = 2;
static uint32_t autoShrinkT = 0;
static Target snap[3];  // what we draw (frozen while paused)

// ---- helpers ------------------------------------------------------------
static void loadSettings() {
  prefs.begin("ui", true);
  rangeMode = prefs.getInt("range", 0);
  orient = prefs.getInt("orient", 0);
  rotIdx = constrain(prefs.getInt("rot", 0), 0, 3);
  trails = prefs.getBool("trails", true);
  hideHeld = prefs.getBool("hide", false);
  prefs.end();
}
static void saveSettings() {
  prefs.begin("ui", false);
  prefs.putInt("range", rangeMode);
  prefs.putInt("orient", orient);
  prefs.putInt("rot", rotIdx);
  prefs.putBool("trails", trails);
  prefs.putBool("hide", hideHeld);
  prefs.end();
}

static float currentRange() {
  if (rangeMode) return rangeMode * 2.0f;
  return autoRange;
}

static void updateAutoRange() {
  float need = 2;
  for (auto& t : radar.t)
    if (t.active) {
      float m = t.dist / 1000.0f * 1.15f;
      if (m > need) need = m;
    }
  float step = need <= 2 ? 2 : need <= 4 ? 4 : need <= 6 ? 6 : 8;
  if (step > autoRange) {
    autoRange = step;
    autoShrinkT = millis();
  } else if (step < autoRange) {
    if (millis() - autoShrinkT > 3000) autoRange = step;
  } else {
    autoShrinkT = millis();
  }
}

static void sample() {
  uint32_t now = millis();
  if (now - trailT >= TRAIL_STEP_MS) {
    trailT = now;
    for (int i = 0; i < 3; i++) {
      if (radar.t[i].active) {
        trail[i][trailHead[i]] = {radar.t[i].x, radar.t[i].y};
        trailHead[i] = (trailHead[i] + 1) % TRAIL_LEN;
        if (trailN[i] < TRAIL_LEN) trailN[i]++;
      } else {
        trailN[i] = 0;
      }
    }
  }
  if (now - gT >= GRAPH_STEP_MS) {
    gT = now;
    gHead = (gHead + 1) % GRAPH_LEN;
    for (int i = 0; i < 3; i++) {
      bool a = radar.t[i].active;
      gDist[i][gHead] = a ? (int16_t)radar.t[i].dist : INT16_MIN;
      gSpd[i][gHead] = a ? radar.t[i].speed : INT16_MIN;
    }
  }
}

static const char* dirStr(const Target& t) {
  return t.speed < 0 ? "Approach" : t.speed > 0 ? "Recede" : "Still";
}

// ---- Radar page ---------------------------------------------------------
static const float FOV = 60.0f * DEG_TO_RAD;

struct Geo { int cx, oy; float sx, sy, rpx; };
static Geo geo() {
  Geo g;
  g.cx = SCR_W / 2;
  g.rpx = portrait() ? 128 : 168;
  bool rot = orient == 2;
  g.sx = (orient == 0) ? 1 : -1;
  g.sy = rot ? -1 : 1;
  g.oy = rot ? 30 : AREA_H - 8;
  return g;
}
static void toScr(const Geo& g, float xm, float ym, float range, int& px, int& py) {
  float s = g.rpx / range;
  px = g.cx + (int)lroundf(g.sx * xm * s);
  py = g.oy - (int)lroundf(g.sy * ym * s);
}

static void drawArc(const Geo& g, float r, uint16_t col) {
  int lx = 0, ly = 0;
  for (int i = 0; i <= 20; i++) {
    float a = -FOV + (2 * FOV) * i / 20.0f;
    int px = g.cx + (int)(g.sx * r * sinf(a));
    int py = g.oy - (int)(g.sy * r * cosf(a));
    if (i) spr.drawLine(lx, ly, px, py, col);
    lx = px;
    ly = py;
  }
}

static void drawRadar() {
  Geo g = geo();
  float range = currentRange();
  float spacing = range <= 4 ? 1 : 2;
  for (float m = spacing; m <= range + 0.01f; m += spacing) {
    float r = g.rpx * m / range;
    drawArc(g, r, C_GRID);
    char b[8];
    snprintf(b, sizeof(b), "%.0fm", m);
    spr.setTextColor(C_DIM, C_BG);
    spr.setTextDatum(TL_DATUM);
    spr.drawString(b, g.cx + 3, g.oy - (int)(g.sy * r) - (g.sy > 0 ? 0 : 8), 1);
  }
  for (int s = -1; s <= 1; s += 2) {
    int px = g.cx + (int)(g.sx * g.rpx * sinf(s * FOV));
    int py = g.oy - (int)(g.sy * g.rpx * cosf(s * FOV));
    spr.drawLine(g.cx, g.oy, px, py, C_GRID);
  }
  spr.drawLine(g.cx, g.oy, g.cx, g.oy - (int)(g.sy * g.rpx), C_GRID);
  spr.fillTriangle(g.cx - 5, g.oy, g.cx + 5, g.oy, g.cx, g.oy - (int)(g.sy * 6), C_DIM);

  for (int i = 0; i < 3; i++) {
    const Target& t = snap[i];
    if (!t.active) continue;
    bool held = t.held();
    if (held && hideHeld) continue;
    uint16_t col = held ? C_DIM : TCOL[i];
    if (trails && !held) {
      int n = trailN[i], px0 = 0, py0 = 0;
      for (int k = 0; k < n; k++) {
        int idx = (trailHead[i] + TRAIL_LEN - n + k) % TRAIL_LEN;
        int px, py;
        toScr(g, trail[i][idx].x / 1000.0f, trail[i][idx].y / 1000.0f, range, px, py);
        if (k) spr.drawLine(px0, py0, px, py, (k > n / 2) ? col : C_GRID);
        px0 = px;
        py0 = py;
      }
    }
    int px, py;
    toScr(g, t.x / 1000.0f, t.y / 1000.0f, range, px, py);
    // speed arrow along the line of sight (speed is radial)
    if (t.speed != 0 && !held) {
      float ux = t.x / t.dist, uy = t.y / t.dist;
      float dir = t.speed < 0 ? -1.0f : 1.0f;  // approaching -> towards sensor
      float len = constrain(fabsf((float)t.speed) * 0.12f, 6.0f, 40.0f);
      int ax = px + (int)(g.sx * ux * dir * len), ay = py - (int)(g.sy * uy * dir * len);
      spr.drawLine(px, py, ax, ay, col);
      spr.fillCircle(ax, ay, 2, col);
    }
    spr.fillCircle(px, py, 6, col);
    spr.drawCircle(px, py, 8, col);
    char b[24];
    snprintf(b, sizeof(b), "T%d %.1fm%s", i + 1, t.dist / 1000.0f, held ? " held" : "");
    spr.setTextColor(col, C_BG);
    spr.setTextDatum(TL_DATUM);
    int lx = constrain(px + 11, 0, SCR_W - 70);
    spr.drawString(b, lx, constrain(py - 6, 14, AREA_H - 10), 1);
  }

  // status chips
  char b[32];
  uint16_t lc = radar.link == LINK_FOUND ? C_OK : C_WARN;
  if (paused) snprintf(b, sizeof(b), "PAUSED");
  else if (radar.link == LINK_FOUND) snprintf(b, sizeof(b), "Found %.0f fps", radar.fps);
  else snprintf(b, sizeof(b), "Searching...");
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(paused ? C_ACC : lc, C_BG);
  spr.drawString(b, 4, 3, 2);
  spr.setTextDatum(TR_DATUM);
  spr.setTextColor(ble.connected() ? C_OK : C_DIM, C_BG);
  spr.drawString(ble.connected() ? "BLE linked" : "BLE adv", SCR_W - 4, 3, 2);
  spr.setTextDatum(BR_DATUM);
  spr.setTextColor(C_DIM, C_BG);
  snprintf(b, sizeof(b), "%s %.0fm", rangeMode ? "Fix" : "Auto", range);
  spr.drawString(b, SCR_W - 4, AREA_H - 2, 1);
}

// ---- Table page ---------------------------------------------------------
static void drawTablePortrait() {
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(C_DIM, C_BG);
  spr.drawString("X m", 26, 6, 2);
  spr.drawString("Y m", 86, 6, 2);
  spr.drawString("Dist", 146, 6, 2);
  for (int i = 0; i < 3; i++) {
    int y = 32 + i * 88;
    const Target& t = snap[i];
    spr.fillCircle(10, y + 8, 5, TCOL[i]);
    spr.setTextColor(t.active ? C_TXT : C_DIM, C_BG);
    char b[24];
    if (!t.active) {
      spr.drawString("-- no target --", 26, y, 2);
      continue;
    }
    snprintf(b, sizeof(b), "%+.2f", t.x / 1000.0f); spr.drawString(b, 26, y, 2);
    snprintf(b, sizeof(b), "%.2f", t.y / 1000.0f); spr.drawString(b, 86, y, 2);
    snprintf(b, sizeof(b), "%.2f", t.dist / 1000.0f); spr.drawString(b, 146, y, 2);
    snprintf(b, sizeof(b), "Ang %+.0f", t.angle); spr.drawString(b, 26, y + 20, 2);
    snprintf(b, sizeof(b), "%+d cm/s", t.speed); spr.drawString(b, 100, y + 20, 2);
    spr.setTextColor(t.speed < 0 ? C_WARN : C_DIM, C_BG);
    snprintf(b, sizeof(b), "%s%s", dirStr(t), t.held() ? " (held)" : "");
    spr.drawString(b, 26, y + 40, 2);
    spr.setTextColor(C_DIM, C_BG);
    snprintf(b, sizeof(b), "res %umm", t.res);
    spr.drawString(b, 150, y + 40, 2);
  }
}

static void drawTable() {
  if (portrait()) { drawTablePortrait(); return; }
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(C_DIM, C_BG);
  spr.drawString("X m", 26, 6, 2);
  spr.drawString("Y m", 86, 6, 2);
  spr.drawString("Dist", 146, 6, 2);
  spr.drawString("Ang", 206, 6, 2);
  spr.drawString("cm/s", 256, 6, 2);
  for (int i = 0; i < 3; i++) {
    int y = 32 + i * 56;
    const Target& t = snap[i];
    spr.fillCircle(10, y + 8, 5, TCOL[i]);
    spr.setTextColor(t.active ? C_TXT : C_DIM, C_BG);
    char b[16];
    if (!t.active) {
      spr.drawString("-- no target --", 26, y, 2);
      continue;
    }
    snprintf(b, sizeof(b), "%+.2f", t.x / 1000.0f); spr.drawString(b, 26, y, 2);
    snprintf(b, sizeof(b), "%.2f", t.y / 1000.0f); spr.drawString(b, 86, y, 2);
    snprintf(b, sizeof(b), "%.2f", t.dist / 1000.0f); spr.drawString(b, 146, y, 2);
    snprintf(b, sizeof(b), "%+.0f", t.angle); spr.drawString(b, 206, y, 2);
    snprintf(b, sizeof(b), "%+d", t.speed); spr.drawString(b, 256, y, 2);
    spr.setTextColor(t.speed < 0 ? C_WARN : C_DIM, C_BG);
    snprintf(b, sizeof(b), "%s%s", dirStr(t), t.held() ? " (held)" : "");
    spr.drawString(b, 26, y + 20, 2);
    spr.setTextColor(C_DIM, C_BG);
    snprintf(b, sizeof(b), "res %umm", t.res);
    spr.drawString(b, 150, y + 20, 2);
  }
}

// ---- Graph page ---------------------------------------------------------
static void plot(int y0, int h, const char* title, int16_t (*data)[GRAPH_LEN], float vmin, float vmax,
                 float scale, const char* fmt) {
  const int x0 = 34, w = SCR_W - x0 - 4;
  spr.drawRect(x0, y0, w, h, C_GRID);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(C_DIM, C_BG);
  spr.drawString(title, x0 + 3, y0 + 2, 1);
  char b[12];
  snprintf(b, sizeof(b), fmt, vmax * scale);
  spr.setTextDatum(TR_DATUM);
  spr.drawString(b, x0 - 2, y0, 1);
  snprintf(b, sizeof(b), fmt, vmin * scale);
  spr.setTextDatum(BR_DATUM);
  spr.drawString(b, x0 - 2, y0 + h, 1);
  if (vmin < 0) spr.drawFastHLine(x0, y0 + (int)(h * vmax / (vmax - vmin)), w, C_GRID);
  for (int i = 0; i < 3; i++) {
    int px = -1, py = 0;
    for (int k = 0; k < GRAPH_LEN; k++) {
      int16_t v = data[i][(gHead + 1 + k) % GRAPH_LEN];
      if (v == INT16_MIN) { px = -1; continue; }
      int x = x0 + 1 + k * (w - 2) / (GRAPH_LEN - 1);
      int y = y0 + h - 1 - (int)((v - vmin) / (vmax - vmin) * (h - 2));
      y = constrain(y, y0 + 1, y0 + h - 2);
      if (px >= 0) spr.drawLine(px, py, x, y, TCOL[i]);
      px = x;
      py = y;
    }
  }
}

static void drawGraph() {
  float dmax = 2000;
  float smax = 100;
  for (int i = 0; i < 3; i++)
    for (int k = 0; k < GRAPH_LEN; k++) {
      if (gDist[i][k] != INT16_MIN) {
        dmax = max(dmax, (float)gDist[i][k]);
        smax = max(smax, (float)abs(gSpd[i][k]));
      }
    }
  dmax = ceilf(dmax / 2000.0f) * 2000.0f;
  smax = ceilf(smax / 100.0f) * 100.0f;
  int h = portrait() ? 140 : 0;
  plot(4, h ? h : 96, "Distance (m) - last 30 s", gDist, 0, dmax, 0.001f, "%.0f");
  plot(h ? h + 12 : 108, h ? h : 100, "Speed (cm/s)", gSpd, -smax, smax, 1.0f, "%.0f");
}

// ---- Sensor page --------------------------------------------------------
struct Btn { int x, y, w, h; };
static Btn BTN[4];

static void layoutButtons() {
  if (portrait()) {
    for (int i = 0; i < 4; i++) BTN[i] = {6, 124 + i * 40, SCR_W - 12, 34};
  } else {
    BTN[0] = {6, 128, 150, 36};
    BTN[1] = {164, 128, 150, 36};
    BTN[2] = {6, 170, 150, 36};
    BTN[3] = {164, 170, 150, 36};
  }
}

static void drawBtn(int i, const char* label) {
  const Btn& b = BTN[i];
  spr.fillRoundRect(b.x, b.y, b.w, b.h, 6, 0x2104);
  spr.drawRoundRect(b.x, b.y, b.w, b.h, 6, C_ACC);
  spr.setTextColor(C_TXT, 0x2104);
  spr.setTextDatum(MC_DATUM);
  spr.drawString(label, b.x + b.w / 2, b.y + b.h / 2, 2);
}

static void drawSensor() {
  char b[48];
  spr.setTextDatum(TL_DATUM);
  int y = 4;
  auto line = [&](uint16_t c, const char* s) {
    spr.setTextColor(c, C_BG);
    spr.drawString(s, 6, y, 2);
    y += 18;
  };
  if (radar.link == LINK_FOUND) line(C_OK, "Link: Found (LD2452/LD2450)");
  else line(C_WARN, "Link: Searching...");
  snprintf(b, sizeof(b), "RX: IO%d   Baud: %lu", radar.rxPin, (unsigned long)radar.baud);
  line(C_TXT, b);
  snprintf(b, sizeof(b), "Frames/s: %.1f  Age: %lums", radar.fps,
           radar.lastFrameMs ? (unsigned long)(millis() - radar.lastFrameMs) : 0UL);
  line(C_TXT, b);
  snprintf(b, sizeof(b), "Good:%lu Bad:%lu Bytes:%lu", (unsigned long)radar.good, (unsigned long)radar.bad,
           (unsigned long)radar.rxBytes);
  line(C_TXT, b);
  snprintf(b, sizeof(b), "BLE: %s", ble.name());
  line(C_TXT, b);
  line(ble.connected() ? C_OK : C_DIM, ble.connected() ? "BLE: client connected, streaming" : "BLE: advertising");
  static const char* R[] = {"0", "90", "180", "270"};
  snprintf(b, sizeof(b), "Screen: %s deg", R[rotIdx]);
  drawBtn(0, b);
  static const char* O[] = {"Normal", "Mirror", "Rotate 180"};
  snprintf(b, sizeof(b), "Orient: %s", O[orient]);
  drawBtn(1, b);
  drawBtn(2, trails ? "Trails: on" : "Trails: off");
  drawBtn(3, hideHeld ? "Hide held: on" : "Hide held: off");
}

// ---- tab strip + touch --------------------------------------------------
static void drawTabs() {
  int w = SCR_W / P_COUNT;
  for (int i = 0; i < P_COUNT; i++) {
    bool a = i == page;
    spr.fillRect(i * w, AREA_H, w, TAB_H, a ? 0x1A6F : 0x1082);
    spr.drawFastVLine(i * w, AREA_H, TAB_H, C_BG);
    spr.setTextColor(a ? TFT_WHITE : C_DIM, a ? 0x1A6F : 0x1082);
    spr.setTextDatum(MC_DATUM);
    spr.drawString(PAGE_NAMES[i], i * w + w / 2, AREA_H + TAB_H / 2, 2);
  }
}

static void applyRotation() {
  tft.setRotation((1 + rotIdx) % 4);  // 1,2,3,0: consecutive quarter turns, 0 = original landscape
  bool land = rotIdx % 2 == 0;
  SCR_W = land ? SCR_LONG : SCR_SHORT;
  SCR_H = land ? SCR_SHORT : SCR_LONG;
  AREA_H = SCR_H - TAB_H;
  layoutButtons();
  spr.deleteSprite();
  tft.fillScreen(C_BG);
  spr.setColorDepth(8);  // 8-bit keeps the sprite at 77 KB so BLE still fits in RAM
  if (!spr.createSprite(SCR_W, SCR_H)) {
    tft.setTextColor(TFT_RED);
    tft.drawString("Sprite alloc failed", 10, 10, 2);
    while (true) delay(1000);
  }
}

static void onTap(int x, int y) {
  if (y >= AREA_H) {
    page = (Page)constrain(x / (SCR_W / P_COUNT), 0, P_COUNT - 1);
    return;
  }
  if (page == P_RADAR) {
    if (y < 22 && x < 120) {
      paused = !paused;
    } else {
      rangeMode = (rangeMode + 1) % 4;
      saveSettings();
    }
  } else if (page == P_SENSOR) {
    for (int i = 0; i < 4; i++) {
      const Btn& b = BTN[i];
      if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) {
        if (i == 0) {
          rotIdx = (rotIdx + 1) % 4;
          applyRotation();
          saveSettings();
          return;
        }
        if (i == 1) orient = (orient + 1) % 3;
        if (i == 2) trails = !trails;
        if (i == 3) hideHeld = !hideHeld;
        saveSettings();
      }
    }
  }
}

static void handleTouch() {
  static bool down = false;
  static uint32_t lastTap = 0;
  bool t = ts.tirqTouched() && ts.touched();
  if (t && !down && millis() - lastTap > 200) {
    TS_Point p = ts.getPoint();
    // calibrated for the original landscape view (320x240), then turned to the current rotation
    int lx = constrain(map(p.x, 3700, 200, 0, SCR_LONG), 0, SCR_LONG - 1);
    int ly = constrain(map(p.y, 3800, 240, 0, SCR_SHORT), 0, SCR_SHORT - 1);
    int x, y;
    switch (rotIdx) {
      case 0: x = lx; y = ly; break;
      case 1: x = ly; y = SCR_LONG - 1 - lx; break;
      case 2: x = SCR_LONG - 1 - lx; y = SCR_SHORT - 1 - ly; break;
      default: x = SCR_SHORT - 1 - ly; y = lx; break;
    }
    onTap(x, y);
    lastTap = millis();
  }
  down = t;
}

void uiBegin() {
  loadSettings();
  tft.init();
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  touchSPI.begin(TP_CLK, TP_MISO, TP_MOSI, TP_CS);
  ts.begin(touchSPI);
  ts.setRotation(1);  // raw touch stays in landscape; handleTouch() rotates the point
  applyRotation();
  for (auto& a : gDist) for (auto& v : a) v = INT16_MIN;
  for (auto& a : gSpd) for (auto& v : a) v = INT16_MIN;
}

void uiLoop() {
  static uint32_t lastDraw = 0;
  handleTouch();
  sample();
  updateAutoRange();
  if (millis() - lastDraw < 66) return;
  lastDraw = millis();

  if (!paused) for (int i = 0; i < 3; i++) snap[i] = radar.t[i];
  spr.fillSprite(C_BG);
  switch (page) {
    case P_RADAR: drawRadar(); break;
    case P_TABLE: drawTable(); break;
    case P_GRAPH: drawGraph(); break;
    case P_SENSOR: drawSensor(); break;
    default: break;
  }
  drawTabs();
  spr.pushSprite(0, 0);
}
