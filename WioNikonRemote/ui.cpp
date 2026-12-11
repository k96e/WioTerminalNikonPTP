#include "ui.h"
#include "jpeg_view.h"

// ---------------------------------------------------------------------------
// Palette (RGB565)
// ---------------------------------------------------------------------------
static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
static constexpr uint16_t C_BG = rgb(11, 12, 14);
static constexpr uint16_t C_SURF = rgb(27, 29, 33);
static constexpr uint16_t C_SURF_SEL = rgb(40, 43, 50);
static constexpr uint16_t C_LINE = rgb(56, 60, 68);
static constexpr uint16_t C_TXT = rgb(240, 240, 236);
static constexpr uint16_t C_TXT2 = rgb(142, 148, 158);
static constexpr uint16_t C_TXT3 = rgb(86, 91, 100);
static constexpr uint16_t C_ACC = rgb(255, 186, 32);  // warm amber accent
static constexpr uint16_t C_OK = rgb(61, 220, 132);
static constexpr uint16_t C_ERR = rgb(255, 92, 96);

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------
static const int16_t SCR_W = 320, SCR_H = 240;
static const int16_t STATUS_H = 26;
static const int16_t ROW0_Y = 32, ROW0_H = 84;
static const int16_t ROW1_Y = 124, ROW1_H = 62;
static const int16_t BOTTOM_Y = 192, BOTTOM_H = 48;
static const int16_t MARGIN = 8, GAP = 6;

static const GFXfont *const kBigFonts[] = {&FreeSansBold18pt7b, &FreeSansBold12pt7b,
                                           &FreeSansBold9pt7b};
static const GFXfont *const kMidFonts[] = {&FreeSansBold12pt7b, &FreeSansBold9pt7b,
                                           &FreeSans9pt7b};
static const GFXfont *const kWheelSide[] = {&FreeSans12pt7b, &FreeSans9pt7b};

namespace {
// RAII sprite: allocate, draw, push, free.
struct Canvas {
  TFT_eSprite s;
  bool ok;
  int16_t x, y;
  Canvas(TFT_eSPI *t, int16_t x_, int16_t y_, int16_t w, int16_t h, uint16_t bg)
      : s(t), x(x_), y(y_) {
    s.setColorDepth(16);
    ok = s.createSprite(w, h) != nullptr;
    if (ok) s.fillSprite(bg);
  }
  ~Canvas() {
    if (ok) {
      s.pushSprite(x, y);
      s.deleteSprite();
    }
  }
};

void smallText(TFT_eSprite &s, const char *t, int16_t x, int16_t y, uint16_t col, uint8_t datum) {
  s.setTextFont(1);
  s.setTextSize(1);
  s.setTextColor(col);
  s.setTextDatum(datum);
  s.drawString(t, x, y);
}
}  // namespace

void Ui::begin() {
  tft.begin();
  tft.setRotation(3);  // keys on top, 5-way switch bottom right
  tft.fillScreen(C_BG);
}

void Ui::tileRect(ParamId id, int16_t &x, int16_t &y, int16_t &w, int16_t &h) const {
  const int16_t span = SCR_W - 2 * MARGIN + GAP;  // 310
  const uint8_t n = 4, i = id % 4;
  x = MARGIN + (i * span) / n;
  int16_t nx = MARGIN + ((i + 1) * span) / n;
  w = nx - GAP - x;
  if (tileRow(id) == 0) {
    y = ROW0_Y;
    h = ROW0_H;
  } else {
    y = ROW1_Y;
    h = ROW1_H;
  }
}

void Ui::fitFont(TFT_eSprite &s, const char *txt, int16_t maxW, const GFXfont *const *fonts,
                 uint8_t n) {
  for (uint8_t i = 0; i < n; i++) {
    s.setFreeFont(fonts[i]);
    if (s.textWidth(txt) <= maxW) return;
  }
}

// ---------------------------------------------------------------------------
// Waiting / connecting screen
// ---------------------------------------------------------------------------
void Ui::drawCameraGlyph(int16_t cx, int16_t cy, uint16_t col) {
  // Minimal outline camera: body, viewfinder hump, lens rings.
  tft.fillRoundRect(cx - 50, cy - 30, 100, 64, 12, C_SURF);
  tft.drawRoundRect(cx - 50, cy - 30, 100, 64, 12, col);
  tft.fillRoundRect(cx - 18, cy - 40, 36, 14, 4, C_SURF);
  tft.drawRoundRect(cx - 18, cy - 40, 36, 14, 4, col);
  tft.fillRect(cx - 17, cy - 30, 34, 2, C_SURF);
  tft.drawCircle(cx, cy + 2, 22, col);
  tft.drawCircle(cx, cy + 2, 15, C_TXT3);
  tft.fillCircle(cx, cy + 2, 6, col);
  tft.fillCircle(cx + 36, cy - 18, 3, C_ACC);
}

void Ui::drawWaiting(const NikonCamera &cam, uint8_t anim, bool full) {
  const bool failed = cam.state() == CamState::Failed;
  const bool connecting = cam.state() == CamState::Connecting;
  if (full) {
    tft.fillScreen(C_BG);
    drawCameraGlyph(SCR_W / 2, 84, failed ? C_ERR : (connecting ? C_ACC : C_TXT2));
    tft.setTextColor(C_TXT);
    tft.setTextDatum(MC_DATUM);
    tft.setFreeFont(&FreeSansBold12pt7b);
    tft.drawString(failed ? "Camera not responding" : "Connect your camera", SCR_W / 2, 150);
    tft.setFreeFont(&FreeSans9pt7b);
    tft.setTextColor(C_TXT2);
    tft.drawString(failed ? "Replug the USB cable to retry" : "USB-C OTG  /  camera in PTP mode",
                   SCR_W / 2, 176);
  }
  Canvas c(&tft, 0, 196, SCR_W, 36, C_BG);
  if (!c.ok) return;
  TFT_eSprite &s = c.s;
  s.setFreeFont(&FreeSans9pt7b);
  s.setTextDatum(MC_DATUM);
  s.setTextColor(failed ? C_ERR : C_TXT2);
  s.drawString(cam.statusText(), SCR_W / 2, 10);
  // Three-dot activity indicator.
  if (!failed) {
    for (uint8_t i = 0; i < 3; i++) {
      uint16_t col = (anim % 3) == i ? C_ACC : C_TXT3;
      s.fillCircle(SCR_W / 2 - 10 + i * 10, 30, 2, col);
    }
  }
}

// ---------------------------------------------------------------------------
// Home
// ---------------------------------------------------------------------------
void Ui::drawHome(const NikonCamera &cam, uint8_t sel, bool af) {
  tft.fillScreen(C_BG);
  drawStatusBar(cam);
  drawTiles(cam, sel);
  drawBottom("Ready", ToastKind::Ok, af, cam.canCapture());
}

void Ui::drawTiles(const NikonCamera &cam, uint8_t sel) {
  tft.fillRect(0, STATUS_H, SCR_W, BOTTOM_Y - STATUS_H, C_BG);
  for (uint8_t i = 0; i < kTileCount; i++) drawTile(cam, (ParamId)i, i == sel);
}

void Ui::drawBattery(TFT_eSprite &s, int16_t x, int16_t y, int pct) {
  const int16_t w = 22, h = 11;
  uint16_t col = (pct >= 0 && pct < 20) ? C_ERR : C_TXT;
  s.drawRoundRect(x, y, w, h, 2, C_TXT2);
  s.fillRect(x + w, y + 3, 2, h - 6, C_TXT2);
  if (pct > 0) {
    int16_t fw = (int16_t)((w - 4) * (pct > 100 ? 100 : pct) / 100);
    if (fw < 1) fw = 1;
    s.fillRect(x + 2, y + 2, fw, h - 4, col);
  }
}

void Ui::drawStatusBar(const NikonCamera &cam) {
  Canvas c(&tft, 0, 0, SCR_W, STATUS_H, C_BG);
  if (!c.ok) return;
  TFT_eSprite &s = c.s;

  uint16_t dot = cam.state() == CamState::Ready ? C_OK
                 : cam.state() == CamState::Connecting ? C_ACC
                                                       : C_ERR;
  s.fillCircle(13, 14, 3, dot);
  s.setFreeFont(&FreeSansBold9pt7b);
  s.setTextDatum(ML_DATUM);
  int16_t nameX = 23;
  if (cam.available(P_MODE)) {  // exposure mode badge, e.g. [A]
    char mode[12];
    const PropState &m = cam.param(P_MODE);
    NikonCamera::formatValue(P_MODE, m.code, m.value, mode, sizeof mode);
    int16_t bw = s.textWidth(mode) + 12;
    if (bw < 22) bw = 22;
    s.fillRoundRect(nameX, 4, bw, 19, 5, C_ACC);
    s.setTextColor(C_BG);
    s.setTextDatum(MC_DATUM);
    s.drawString(mode, nameX + bw / 2, 13);
    s.setTextDatum(ML_DATUM);
    nameX += bw + 8;
  }
  s.setTextColor(C_TXT);
  const char *name = cam.model()[0] ? cam.model() : "Camera";
  s.drawString(name, nameX, 13);

  // Right side: battery, then remaining shots.
  int16_t x = SCR_W - 10 - 24;
  drawBattery(s, x, 8, cam.battery());
  char buf[16];
  s.setFreeFont(&FreeSans9pt7b);
  s.setTextDatum(MR_DATUM);
  s.setTextColor(C_TXT2);
  if (cam.battery() >= 0) {
    snprintf(buf, sizeof buf, "%d%%", cam.battery());
    s.drawString(buf, x - 5, 13);
    x -= 5 + s.textWidth(buf);
  }
  if (cam.shotsRemaining() >= 0) {
    int32_t r = cam.shotsRemaining();
    if (r >= 10000)
      snprintf(buf, sizeof buf, "%ld.%ldk", r / 1000, (r % 1000) / 100);
    else
      snprintf(buf, sizeof buf, "%ld", r);
    x -= 14;
    s.setTextColor(C_TXT);
    s.drawString(buf, x, 13);
    x -= s.textWidth(buf) + 6;
    // Small "frame" icon in front of the count.
    s.drawRect(x - 10, 9, 11, 9, C_TXT2);
    s.drawRect(x - 7, 11, 5, 5, C_TXT3);
  }
  s.drawFastHLine(MARGIN, STATUS_H - 1, SCR_W - 2 * MARGIN, C_SURF);
}

void Ui::drawEvScale(TFT_eSprite &s, int16_t cx, int16_t y, int32_t ev) {
  // -3 ... +3 EV in thirds, centre tick taller.
  const int16_t step = 7;
  for (int8_t i = -3; i <= 3; i++) {
    int16_t x = cx + i * step;
    s.drawFastVLine(x, y - (i == 0 ? 3 : 1), i == 0 ? 7 : 3, C_TXT3);
  }
  int32_t clamped = ev < -3000 ? -3000 : (ev > 3000 ? 3000 : ev);
  int16_t px = cx + (int16_t)(clamped * step / 1000);
  s.fillCircle(px, y, 2, ev == 0 ? C_TXT2 : C_ACC);
}

void Ui::drawTile(const NikonCamera &cam, ParamId id, bool selected) {
  int16_t x, y, w, h;
  tileRect(id, x, y, w, h);
  Canvas c(&tft, x, y, w, h, C_BG);
  if (!c.ok) return;
  TFT_eSprite &s = c.s;

  const PropState &ps = cam.param(id);
  const bool avail = cam.available(id);
  s.fillRoundRect(0, 0, w, h, 8, selected ? C_SURF_SEL : C_SURF);
  if (selected) {
    s.drawRoundRect(0, 0, w, h, 8, C_ACC);
    s.drawRoundRect(1, 1, w - 2, h - 2, 7, C_ACC);
  }
  smallText(s, NikonCamera::paramLabel(id), 8, 8, selected ? C_ACC : C_TXT2, TL_DATUM);

  if (avail && !ps.writable) {  // tiny padlock: value is set on the camera body
    s.drawRoundRect(w - 13, 5, 6, 7, 2, C_TXT3);
    s.fillRect(w - 14, 9, 8, 6, C_TXT3);
  }

  char val[20];
  if (avail)
    NikonCamera::formatValue(id, ps.code, ps.value, val, sizeof val);
  else
    snprintf(val, sizeof val, "--");

  s.setTextColor(avail ? C_TXT : C_TXT3);
  s.setTextDatum(MC_DATUM);
  if (tileRow(id) == 0) {
    fitFont(s, val, w - 10, kBigFonts, 3);
    s.drawString(val, w / 2, h / 2 + 4);
    if (id == P_ISO && avail && cam.isoAuto()) smallText(s, "AUTO", w / 2, h - 11, C_ACC, MC_DATUM);
    if (id == P_EV && avail) drawEvScale(s, w / 2, h - 11, (int32_t)ps.value);
  } else {
    fitFont(s, val, w - 10, kMidFonts, 3);
    s.drawString(val, w / 2, h / 2 + 7);
  }
}

void Ui::drawBottom(const char *msg, ToastKind kind, bool af, bool canShoot) {
  Canvas c(&tft, 0, BOTTOM_Y, SCR_W, BOTTOM_H, C_BG);
  if (!c.ok) return;
  TFT_eSprite &s = c.s;

  // Line 1: status message + AF chip.
  uint16_t dot = kind == ToastKind::Ok ? C_OK
                 : kind == ToastKind::Busy ? C_ACC
                 : kind == ToastKind::Error ? C_ERR
                                            : C_TXT2;
  s.fillCircle(MARGIN + 4, 9, 3, dot);
  s.setFreeFont(&FreeSans9pt7b);
  s.setTextDatum(ML_DATUM);
  s.setTextColor(kind == ToastKind::Error ? C_ERR : C_TXT);
  s.drawString(msg, MARGIN + 14, 8);

  const int16_t chipW = 52, chipX = SCR_W - MARGIN - chipW;
  s.fillRect(chipX - 8, 0, chipW + 8, 20, C_BG);  // clip long messages
  if (af) {
    s.fillRoundRect(chipX, 1, chipW, 16, 8, C_ACC);
    smallText(s, "AF  ON", chipX + chipW / 2, 9, C_BG, MC_DATUM);
  } else {
    s.drawRoundRect(chipX, 1, chipW, 16, 8, C_LINE);
    smallText(s, "AF OFF", chipX + chipW / 2, 9, C_TXT2, MC_DATUM);
  }

  // Line 2: key hints, ordered like the physical keys (C  B  A, left to right).
  const char *labels[3] = {"INFO", "AF", "SHOOT"};
  const char keys[3] = {'C', 'B', 'A'};
  const int16_t pillW = (SCR_W - 2 * MARGIN - 2 * GAP) / 3, pillY = 23, pillH = 21;
  for (uint8_t i = 0; i < 3; i++) {
    int16_t px = MARGIN + i * (pillW + GAP);
    bool hero = (i == 2) && canShoot;
    if (hero)
      s.fillRoundRect(px, pillY, pillW, pillH, 10, C_ACC);
    else
      s.drawRoundRect(px, pillY, pillW, pillH, 10, C_LINE);
    uint16_t kc = hero ? C_BG : C_TXT2;
    s.fillCircle(px + 12, pillY + pillH / 2, 7, hero ? C_BG : C_SURF_SEL);
    char k[2] = {keys[i], 0};
    smallText(s, k, px + 12, pillY + pillH / 2 + 1, hero ? C_ACC : C_TXT, MC_DATUM);
    smallText(s, labels[i], px + 24 + (pillW - 24) / 2, pillY + pillH / 2 + 1, kc, MC_DATUM);
  }
}

void Ui::shutterFlash() {
  tft.invertDisplay(true);
  delay(70);
  tft.invertDisplay(false);
}

// ---------------------------------------------------------------------------
// Value picker
// ---------------------------------------------------------------------------
static const int16_t PK_X = MARGIN, PK_Y = ROW0_Y, PK_W = SCR_W - 2 * MARGIN,
                     PK_H = ROW1_Y + ROW1_H - ROW0_Y;
static const int16_t WHEEL_X = PK_X + 2, WHEEL_Y = PK_Y + 24, WHEEL_W = PK_W - 4, WHEEL_H = 96;

void Ui::drawPickerFrame(const NikonCamera &cam, ParamId id) {
  tft.fillRect(0, ROW0_Y - 2, SCR_W, PK_H + 4, C_BG);
  tft.fillRoundRect(PK_X, PK_Y, PK_W, PK_H, 10, C_SURF_SEL);
  tft.drawRoundRect(PK_X, PK_Y, PK_W, PK_H, 10, C_LINE);
  tft.setTextFont(1);
  tft.setTextSize(1);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_ACC);
  tft.drawString(NikonCamera::paramLabel(id), PK_X + 14, PK_Y + 10);
  tft.setTextDatum(BC_DATUM);
  tft.setTextColor(C_TXT2);
  const PropState &ps = cam.param(id);
  if (cam.available(id) && !ps.writable)
    tft.drawString("READ ONLY - SET ON CAMERA        C  CLOSE", SCR_W / 2, PK_Y + PK_H - 8);
  else
    tft.drawString("<  >  CHOOSE      PRESS  APPLY      C  CANCEL", SCR_W / 2, PK_Y + PK_H - 8);
}

void Ui::drawPickerWheel(const NikonCamera &cam, ParamId id, int idx) {
  const PropState &ps = cam.param(id);
  Canvas c(&tft, WHEEL_X, WHEEL_Y, WHEEL_W, WHEEL_H, C_SURF_SEL);
  if (!c.ok) return;
  TFT_eSprite &s = c.s;
  const int16_t cx = WHEEL_W / 2;
  const int n = ps.optionCount();
  char buf[20];

  if (!cam.available(id) || n == 0) {
    NikonCamera::formatValue(id, ps.code, ps.value, buf, sizeof buf);
    s.setTextColor(cam.available(id) ? C_TXT : C_TXT3);
    s.setTextDatum(MC_DATUM);
    fitFont(s, cam.available(id) ? buf : "--", WHEEL_W - 20, kBigFonts, 3);
    s.drawString(cam.available(id) ? buf : "--", cx, 36);
    smallText(s, cam.available(id) ? "NO OPTIONS REPORTED" : "NOT AVAILABLE", cx, 74, C_TXT3,
              MC_DATUM);
    return;
  }

  const int cur = ps.indexOf(ps.value);
  snprintf(buf, sizeof buf, "%d / %d", idx + 1, n);
  smallText(s, buf, WHEEL_W - 12, 0, C_TXT3, TR_DATUM);

  // Centre value.
  NikonCamera::formatValue(id, ps.code, ps.optionAt(idx), buf, sizeof buf);
  s.setTextColor(C_TXT);
  s.setTextDatum(MC_DATUM);
  fitFont(s, buf, 120, kBigFonts, 3);
  const int16_t centreHalf = s.textWidth(buf) / 2;
  s.drawString(buf, cx, 34);

  // Neighbours placed by their measured width; dropped when they don't fit.
  for (int side = -1; side <= 1; side += 2) {
    int16_t edge = cx + side * (centreHalf + 16);  // inner edge of next label
    for (int d = 1; d <= 3; d++) {
      int i = idx + side * d;
      if (i < 0 || i >= n) break;
      NikonCamera::formatValue(id, ps.code, ps.optionAt(i), buf, sizeof buf);
      s.setFreeFont(kWheelSide[d == 1 ? 0 : 1]);
      int16_t tw = s.textWidth(buf);
      int16_t x0 = side > 0 ? edge : edge - tw;
      if (x0 < 4 || x0 + tw > WHEEL_W - 4) break;
      s.setTextColor(d == 1 ? C_TXT2 : C_TXT3);
      s.setTextDatum(ML_DATUM);
      s.drawString(buf, x0, 36);
      edge += side * (tw + 14);
    }
  }
  s.drawFastHLine(cx - 22, 56, 44, idx == cur ? C_TXT3 : C_ACC);
  smallText(s, idx == cur ? "CURRENT" : "PRESS TO SET", cx, 64, idx == cur ? C_TXT3 : C_ACC,
            MC_DATUM);

  // Position track.
  const int16_t tx0 = 24, tx1 = WHEEL_W - 24, ty = 86;
  s.drawFastHLine(tx0, ty, tx1 - tx0, C_LINE);
  auto posX = [&](int i) -> int16_t {
    return n > 1 ? tx0 + (int32_t)(tx1 - tx0) * i / (n - 1) : (tx0 + tx1) / 2;
  };
  if (cur >= 0) s.drawFastVLine(posX(cur), ty - 4, 9, C_TXT2);
  s.fillCircle(posX(idx), ty, 4, C_ACC);
}

// ---------------------------------------------------------------------------
// Info page
// ---------------------------------------------------------------------------
void Ui::drawInfo(const NikonCamera &cam, bool af) {
  tft.fillScreen(C_BG);
  tft.setTextFont(1);
  tft.setTextSize(1);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_ACC);
  tft.drawString("CAMERA", 16, 12);
  tft.setFreeFont(&FreeSansBold12pt7b);
  tft.setTextColor(C_TXT);
  tft.drawString(cam.model()[0] ? cam.model() : "No camera", 16, 26);

  char buf[40];
  struct Row {
    const char *k;
    String v;
  };
  snprintf(buf, sizeof buf, "%04X:%04X", cam.vid(), cam.pid());
  String usb = buf;
  snprintf(buf, sizeof buf, "%u ops / %u props", cam.opCount(), cam.propCount());
  String ptp = buf;
  String bat = cam.battery() >= 0 ? String(cam.battery()) + " %" : String("--");
  String shots = cam.shotsRemaining() >= 0 ? String(cam.shotsRemaining()) : String("--");
  Row rows[] = {{"Maker", cam.manufacturer()}, {"Firmware", cam.firmware()},
                {"Serial", cam.serial()},     {"USB ID", usb},
                {"PTP", ptp},                 {"Battery", bat},
                {"Shots left", shots},        {"Release AF", af ? "On" : "Off"}};
  int16_t y = 64;
  for (const Row &r : rows) {
    tft.setFreeFont(&FreeSans9pt7b);
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(C_TXT2);
    tft.drawString(r.k, 16, y);
    tft.setTextColor(C_TXT);
    tft.drawString(r.v.length() ? r.v.c_str() : "--", 120, y);
    tft.drawFastHLine(16, y + 10, SCR_W - 32, C_SURF);
    y += 20;
  }
  tft.setTextFont(1);
  tft.setTextDatum(BC_DATUM);
  tft.setTextColor(C_TXT3);
  tft.drawString("C / PRESS  BACK", SCR_W / 2, SCR_H - 6);
}

// ---------------------------------------------------------------------------
// Capture preview
// ---------------------------------------------------------------------------
static void captionBar(TFT_eSPI &tft, const char *caption) {
  tft.fillRect(0, SCR_H - 22, SCR_W, 22, C_BG);
  tft.setFreeFont(&FreeSans9pt7b);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_TXT);
  tft.drawString(caption, SCR_W / 2, SCR_H - 12);
}

bool Ui::drawPreview(const uint8_t *jpg, uint32_t len, const char *caption) {
  tft.fillScreen(TFT_BLACK);
  bool ok = jpegDraw(tft, jpg, len, 0, 0, SCR_W, SCR_H);  // 160x120 thumbs fill the screen
  captionBar(tft, caption);
  return ok;
}

void Ui::drawNoPreview(const char *caption, const char *reason) {
  tft.fillScreen(C_BG);
  drawCameraGlyph(SCR_W / 2, 90, C_OK);
  tft.setFreeFont(&FreeSansBold12pt7b);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_TXT);
  tft.drawString("Captured", SCR_W / 2, 158);
  tft.setFreeFont(&FreeSans9pt7b);
  tft.setTextColor(C_TXT2);
  tft.drawString(reason, SCR_W / 2, 184);
  captionBar(tft, caption);
}
