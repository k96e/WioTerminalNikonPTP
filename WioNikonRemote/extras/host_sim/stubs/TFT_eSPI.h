// Framebuffer stand-in for TFT_eSPI / TFT_eSprite (host simulation).
// Mirrors the text placement rules of Seeed_Arduino_LCD (datum, free-font
// baseline, edge clamping) so screenshots match the device layout.
#pragma once
#include <Arduino.h>
#include <vector>
#define LOAD_GFXFF
#ifndef PROGMEM
#define PROGMEM
#endif
#include <Fonts/GFXFF/gfxfont.h>
#include <Fonts/GFXFF/FreeSans9pt7b.h>
#include <Fonts/GFXFF/FreeSans12pt7b.h>
#include <Fonts/GFXFF/FreeSansBold9pt7b.h>
#include <Fonts/GFXFF/FreeSansBold12pt7b.h>
#include <Fonts/GFXFF/FreeSansBold18pt7b.h>

#define TL_DATUM 0
#define TC_DATUM 1
#define TR_DATUM 2
#define ML_DATUM 3
#define MC_DATUM 4
#define MR_DATUM 5
#define BL_DATUM 6
#define BC_DATUM 7
#define BR_DATUM 8
#define TFT_BLACK 0x0000
#define TFT_WHITE 0xFFFF

class TFT_eSPI {
 public:
  TFT_eSPI(int16_t w = 320, int16_t h = 240) : w_(w), h_(h) {}
  virtual ~TFT_eSPI() {}
  void begin() { fb.assign(w_ * h_, 0); }
  void setRotation(uint8_t) {}
  int16_t width() const { return w_; }
  int16_t height() const { return h_; }
  void invertDisplay(bool) {}
  void setSwapBytes(bool s) { swap = s; }
  bool getSwapBytes() const { return swap; }

  void drawPixel(int32_t x, int32_t y, uint16_t c);
  void fillScreen(uint16_t c) { fillRect(0, 0, w_, h_, c); }
  void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c);
  void drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c);
  void drawFastHLine(int32_t x, int32_t y, int32_t w, uint16_t c) { fillRect(x, y, w, 1, c); }
  void drawFastVLine(int32_t x, int32_t y, int32_t h, uint16_t c) { fillRect(x, y, 1, h, c); }
  void drawCircle(int32_t x0, int32_t y0, int32_t r, uint16_t c);
  void fillCircle(int32_t x0, int32_t y0, int32_t r, uint16_t c);
  void drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t c);
  void fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t c);
  void pushImage(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t *data);

  void setTextColor(uint16_t c) { textcolor = c; }
  void setTextDatum(uint8_t d) { datum = d; }
  void setTextSize(uint8_t) {}
  void setTextFont(uint8_t) { gfx = nullptr; }
  void setFreeFont(const GFXfont *f);
  int16_t textWidth(const char *s);
  int16_t drawString(const char *s, int32_t x, int32_t y);
  int16_t drawString(const String &s, int32_t x, int32_t y) { return drawString(s.c_str(), x, y); }

  std::vector<uint16_t> fb;
  bool savePPM(const char *path) const;

 protected:
  void circleHelper(int32_t x0, int32_t y0, int32_t r, uint8_t corner, uint16_t c);
  void fillCircleHelper(int32_t x0, int32_t y0, int32_t r, uint8_t corner, int32_t delta, uint16_t c);
  int16_t w_, h_;
  bool swap = false;
  uint16_t textcolor = 0xFFFF;
  uint8_t datum = 0;
  const GFXfont *gfx = nullptr;
  int8_t glyph_ab = 0, glyph_bb = 0;
};

class TFT_eSprite : public TFT_eSPI {
 public:
  explicit TFT_eSprite(TFT_eSPI *parent) : TFT_eSPI(0, 0), p(parent) {}
  void setColorDepth(uint8_t) {}
  void *createSprite(int16_t w, int16_t h) {
    w_ = w;
    h_ = h;
    fb.assign(w * h, 0);
    return fb.data();
  }
  void deleteSprite() { fb.clear(); }
  void fillSprite(uint16_t c) { fillScreen(c); }
  void pushSprite(int32_t x, int32_t y);

 private:
  TFT_eSPI *p;
};
