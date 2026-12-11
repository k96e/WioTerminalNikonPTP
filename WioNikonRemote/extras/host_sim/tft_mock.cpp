#include <TFT_eSPI.h>
#include <Fonts/glcdfont.c>

void TFT_eSPI::drawPixel(int32_t x, int32_t y, uint16_t c) {
  if (x < 0 || y < 0 || x >= w_ || y >= h_) return;
  fb[y * w_ + x] = c;
}

void TFT_eSPI::fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) {
  for (int32_t j = y; j < y + h; j++)
    for (int32_t i = x; i < x + w; i++) drawPixel(i, j, c);
}

void TFT_eSPI::drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) {
  drawFastHLine(x, y, w, c);
  drawFastHLine(x, y + h - 1, w, c);
  drawFastVLine(x, y, h, c);
  drawFastVLine(x + w - 1, y, h, c);
}

void TFT_eSPI::drawCircle(int32_t x0, int32_t y0, int32_t r, uint16_t c) {
  int32_t f = 1 - r, dx = 1, dy = -2 * r, x = 0, y = r;
  drawPixel(x0, y0 + r, c);
  drawPixel(x0, y0 - r, c);
  drawPixel(x0 + r, y0, c);
  drawPixel(x0 - r, y0, c);
  while (x < y) {
    if (f >= 0) {
      y--;
      dy += 2;
      f += dy;
    }
    x++;
    dx += 2;
    f += dx;
    drawPixel(x0 + x, y0 + y, c); drawPixel(x0 - x, y0 + y, c);
    drawPixel(x0 + x, y0 - y, c); drawPixel(x0 - x, y0 - y, c);
    drawPixel(x0 + y, y0 + x, c); drawPixel(x0 - y, y0 + x, c);
    drawPixel(x0 + y, y0 - x, c); drawPixel(x0 - y, y0 - x, c);
  }
}

void TFT_eSPI::fillCircle(int32_t x0, int32_t y0, int32_t r, uint16_t c) {
  drawFastHLine(x0 - r, y0, 2 * r + 1, c);
  fillCircleHelper(x0, y0, r, 3, 0, c);
}

void TFT_eSPI::circleHelper(int32_t x0, int32_t y0, int32_t r, uint8_t corner, uint16_t c) {
  int32_t f = 1 - r, dx = 1, dy = -2 * r, x = 0;
  while (x < r) {
    if (f >= 0) {
      r--;
      dy += 2;
      f += dy;
    }
    x++;
    dx += 2;
    f += dx;
    if (corner & 0x4) { drawPixel(x0 + x, y0 + r, c); drawPixel(x0 + r, y0 + x, c); }
    if (corner & 0x2) { drawPixel(x0 + x, y0 - r, c); drawPixel(x0 + r, y0 - x, c); }
    if (corner & 0x8) { drawPixel(x0 - r, y0 + x, c); drawPixel(x0 - x, y0 + r, c); }
    if (corner & 0x1) { drawPixel(x0 - r, y0 - x, c); drawPixel(x0 - x, y0 - r, c); }
  }
}

void TFT_eSPI::fillCircleHelper(int32_t x0, int32_t y0, int32_t r, uint8_t corner, int32_t delta, uint16_t c) {
  int32_t f = 1 - r, dx = 1, dy = -r - r, y = 0;
  delta++;
  while (y < r) {
    if (f >= 0) {
      r--;
      dy += 2;
      f += dy;
    }
    y++;
    dx += 2;
    f += dx;
    if (corner & 0x1) { drawFastHLine(x0 - r, y0 + y, r + r + delta, c); drawFastHLine(x0 - y, y0 + r, y + y + delta, c); }
    if (corner & 0x2) { drawFastHLine(x0 - r, y0 - y, r + r + delta, c); drawFastHLine(x0 - y, y0 - r, y + y + delta, c); }
  }
}

void TFT_eSPI::drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t c) {
  drawFastHLine(x + r, y, w - r - r, c);
  drawFastHLine(x + r, y + h - 1, w - r - r, c);
  drawFastVLine(x, y + r, h - r - r, c);
  drawFastVLine(x + w - 1, y + r, h - r - r, c);
  circleHelper(x + r, y + r, r, 1, c);
  circleHelper(x + w - r - 1, y + r, r, 2, c);
  circleHelper(x + w - r - 1, y + h - r - 1, r, 4, c);
  circleHelper(x + r, y + h - r - 1, r, 8, c);
}

void TFT_eSPI::fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t c) {
  fillRect(x, y + r, w, h - r - r, c);
  fillCircleHelper(x + r, y + h - r - 1, r, 1, w - r - r - 1, c);
  fillCircleHelper(x + r, y + r, r, 2, w - r - r - 1, c);
}

void TFT_eSPI::pushImage(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t *d) {
  for (int32_t j = 0; j < h; j++)
    for (int32_t i = 0; i < w; i++) {
      uint16_t v = d[j * w + i];
      if (!swap) v = (v >> 8) | (v << 8);  // data is in panel (big-endian) order
      drawPixel(x + i, y + j, v);
    }
}

void TFT_eSPI::setFreeFont(const GFXfont *f) {
  gfx = f;
  glyph_ab = glyph_bb = 0;
  if (!f) return;
  uint16_t n = f->last - f->first;
  for (uint16_t c = 0; c < n; c++) {
    const GFXglyph &g = f->glyph[c];
    int8_t ab = -g.yOffset;
    if (ab > glyph_ab) glyph_ab = ab;
    int8_t bb = g.height - ab;
    if (bb > glyph_bb) glyph_bb = bb;
  }
}

int16_t TFT_eSPI::textWidth(const char *s) {
  int32_t w = 0;
  if (!gfx) return 6 * strlen(s);
  while (*s) {
    uint8_t c = *s++;
    if (c < gfx->first || c > gfx->last) continue;
    const GFXglyph &g = gfx->glyph[c - gfx->first];
    if (*s) w += g.xAdvance;
    else w += g.xOffset + g.width;
  }
  return w;
}

int16_t TFT_eSPI::drawString(const char *s, int32_t x, int32_t y) {
  int16_t cw = textWidth(s);
  int16_t ch = 8, baseline = 0;
  if (gfx) {
    ch = glyph_ab;
    y += ch;
    baseline = ch;
    if (datum == BL_DATUM || datum == BC_DATUM || datum == BR_DATUM) ch += glyph_bb;
  }
  switch (datum) {
    case TC_DATUM: x -= cw / 2; break;
    case TR_DATUM: x -= cw; break;
    case ML_DATUM: y -= ch / 2; break;
    case MC_DATUM: x -= cw / 2; y -= ch / 2; break;
    case MR_DATUM: x -= cw; y -= ch / 2; break;
    case BL_DATUM: y -= ch; break;
    case BC_DATUM: x -= cw / 2; y -= ch; break;
    case BR_DATUM: x -= cw; y -= ch; break;
  }
  if (datum) {  // same edge clamping as the library
    if (x < 0) x = 0;
    if (x + cw > w_) x = w_ - cw;
    if (y < 0) y = 0;
    if (y + ch - baseline > h_) y = h_ - ch;
  }
  int32_t cx = x;
  for (const char *p = s; *p; p++) {
    uint8_t c = *p;
    if (gfx) {
      if (c < gfx->first || c > gfx->last) continue;
      const GFXglyph &g = gfx->glyph[c - gfx->first];
      const uint8_t *bm = gfx->bitmap + g.bitmapOffset;
      uint8_t bits = 0, bit = 0;
      for (uint8_t yy = 0; yy < g.height; yy++)
        for (uint8_t xx = 0; xx < g.width; xx++) {
          if (!(bit++ & 7)) bits = *bm++;
          if (bits & 0x80) drawPixel(cx + g.xOffset + xx, y + g.yOffset + yy, textcolor);
          bits <<= 1;
        }
      cx += g.xAdvance;
    } else {
      for (uint8_t i = 0; i < 5; i++) {
        uint8_t line = font[c * 5 + i];
        for (uint8_t j = 0; j < 8; j++, line >>= 1)
          if (line & 1) drawPixel(cx + i, y + j, textcolor);
      }
      cx += 6;
    }
  }
  return cw;
}

void TFT_eSprite::pushSprite(int32_t x, int32_t y) {
  for (int32_t j = 0; j < h_; j++)
    for (int32_t i = 0; i < w_; i++) p->drawPixel(x + i, y + j, fb[j * w_ + i]);
}

bool TFT_eSPI::savePPM(const char *path) const {
  FILE *f = fopen(path, "wb");
  if (!f) return false;
  fprintf(f, "P6\n%d %d\n255\n", w_, h_);
  for (uint16_t v : fb) {
    uint8_t rgb[3] = {(uint8_t)((v >> 11) << 3), (uint8_t)(((v >> 5) & 0x3F) << 2), (uint8_t)((v & 0x1F) << 3)};
    fwrite(rgb, 1, 3, f);
  }
  fclose(f);
  return true;
}
