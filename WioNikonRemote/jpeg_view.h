// Draws a JPEG held in RAM (e.g. a camera thumbnail) with TJpgDec,
// fitted and centred into a box; small images are pixel-doubled.
#pragma once
#include <TFT_eSPI.h>

bool jpegDraw(TFT_eSPI &tft, const uint8_t *data, uint32_t len, int16_t bx, int16_t by,
              int16_t bw, int16_t bh);
