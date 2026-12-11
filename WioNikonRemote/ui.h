// Screen rendering for the 320x240 Wio Terminal LCD.
// Dark, card-based layout; each card is drawn into a sprite and pushed in one
// go, so updates never flicker.
#pragma once
#include <TFT_eSPI.h>
#include "nikon_camera.h"

enum class ToastKind : uint8_t { Info, Busy, Ok, Error };

class Ui {
 public:
  explicit Ui(TFT_eSPI &t) : tft(t) {}
  void begin();

  // ---- No camera / connecting ----
  void drawWaiting(const NikonCamera &cam, uint8_t anim, bool full);

  // ---- Home ----
  void drawHome(const NikonCamera &cam, uint8_t sel, bool af);
  void drawStatusBar(const NikonCamera &cam);
  void drawTile(const NikonCamera &cam, ParamId id, bool selected);
  void drawTiles(const NikonCamera &cam, uint8_t sel);  // clears the tile area first
  void drawBottom(const char *msg, ToastKind kind, bool af, bool canShoot);
  void shutterFlash();

  // ---- Value picker ----
  void drawPickerFrame(const NikonCamera &cam, ParamId id);
  void drawPickerWheel(const NikonCamera &cam, ParamId id, int idx);

  // ---- Info page ----
  void drawInfo(const NikonCamera &cam, bool af);

  // ---- Capture preview (JPEG thumbnail) ----
  bool drawPreview(const uint8_t *jpg, uint32_t len, const char *caption);
  void drawNoPreview(const char *caption, const char *reason);

  // Tile geometry, shared with navigation in the sketch.
  static uint8_t tileRow(ParamId id) { return id <= P_EV ? 0 : 1; }  // 2 rows x 4

 private:
  void tileRect(ParamId id, int16_t &x, int16_t &y, int16_t &w, int16_t &h) const;
  void fitFont(TFT_eSprite &s, const char *txt, int16_t maxW, const GFXfont *const *fonts,
               uint8_t n);
  void drawBattery(TFT_eSprite &s, int16_t x, int16_t y, int pct);
  void drawEvScale(TFT_eSprite &s, int16_t cx, int16_t y, int32_t ev);
  void drawCameraGlyph(int16_t cx, int16_t cy, uint16_t col);

  TFT_eSPI &tft;
};
