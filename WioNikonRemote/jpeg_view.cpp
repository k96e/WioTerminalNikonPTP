#include "jpeg_view.h"
#include "applog.h"
extern "C" {
#include "tjpgd.h"
}

namespace {
struct Ctx {
  const uint8_t *data;
  uint32_t len, pos;
  int16_t ox, oy;
  uint8_t up;  // 1 = native, 2 = pixel doubled
  int16_t clipW, clipH;
  TFT_eSPI *tft;
};

uint8_t work[TJPGD_WORKSPACE_SIZE] __attribute__((aligned(4)));
uint16_t upbuf[32 * 32];  // a 16x16 MCU doubled

size_t inFunc(JDEC *jd, uint8_t *buf, size_t n) {
  Ctx *c = (Ctx *)jd->device;
  uint32_t left = c->len - c->pos;
  if (n > left) n = left;
  if (buf) memcpy(buf, c->data + c->pos, n);
  c->pos += n;
  return n;
}

int outFunc(JDEC *jd, void *bitmap, JRECT *r) {
  Ctx *c = (Ctx *)jd->device;
  const uint16_t *src = (const uint16_t *)bitmap;
  int16_t w = r->right - r->left + 1, h = r->bottom - r->top + 1;
  if (c->up == 1) {
    c->tft->pushImage(c->ox + r->left, c->oy + r->top, w, h, (uint16_t *)src);
    return 1;
  }
  if (w > 16 || h > 16) return 0;
  for (int16_t y = 0; y < h; y++) {
    for (int16_t x = 0; x < w; x++) {
      uint16_t p = src[y * w + x];
      uint16_t *d = upbuf + (2 * y) * (2 * w) + 2 * x;
      d[0] = d[1] = p;
      d[2 * w] = d[2 * w + 1] = p;
    }
  }
  c->tft->pushImage(c->ox + 2 * r->left, c->oy + 2 * r->top, 2 * w, 2 * h, upbuf);
  return 1;
}
}  // namespace

bool jpegDraw(TFT_eSPI &tft, const uint8_t *data, uint32_t len, int16_t bx, int16_t by,
              int16_t bw, int16_t bh) {
  JDEC jd;
  Ctx c{data, len, 0, 0, 0, 1, bw, bh, &tft};
  jd.swap = 1;  // emit RGB565 in panel byte order, pushImage sends it as is
  JRESULT rc = jd_prepare(&jd, inFunc, work, sizeof work, &c);
  if (rc != JDR_OK) {
    LOGF("jpeg: prepare failed %d", rc);
    return false;
  }
  uint16_t w = jd.width, h = jd.height;
  uint8_t scale = 0;
  while (scale < 3 && ((w >> scale) > bw || (h >> scale) > bh)) scale++;
  uint16_t sw = w >> scale, sh = h >> scale;
  if (scale == 0 && sw * 2 <= bw && sh * 2 <= bh) {
    c.up = 2;
    sw *= 2;
    sh *= 2;
  }
  c.ox = bx + (bw - (int16_t)sw) / 2;
  c.oy = by + (bh - (int16_t)sh) / 2;
  LOGF("jpeg: %ux%u scale 1/%u up x%u", w, h, 1 << scale, c.up);
  bool oldSwap = tft.getSwapBytes();
  tft.setSwapBytes(false);
  rc = jd_decomp(&jd, outFunc, scale);
  tft.setSwapBytes(oldSwap);
  if (rc != JDR_OK) LOGF("jpeg: decomp failed %d", rc);
  return rc == JDR_OK;
}
