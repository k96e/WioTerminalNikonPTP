#!/usr/bin/env bash
# Builds and runs the host simulation; screenshots land in ./shots (PNG).
# Needs g++, python3 + Pillow, and the Seeed SAMD core (for the LCD fonts).
set -euo pipefail
cd "$(dirname "$0")"
LCD="${SEEED_LCD:-$HOME/.arduino15/packages/Seeeduino/hardware/samd/1.8.6/libraries/Seeed_Arduino_LCD}"
SK=../..
mkdir -p build shots
python3 make_thumb.py build/thumb.jpg
CXXFLAGS="-std=c++17 -O1 -g -Wall -Wno-unused-function -Istubs -I$LCD -I$SK"
gcc -c -O1 -I$SK $SK/tjpgd.c -o build/tjpgd.o
g++ $CXXFLAGS -o build/sim sim_main.cpp sim_camera.cpp tft_mock.cpp \
  $SK/ptp_transport.cpp $SK/nikon_camera.cpp $SK/ui.cpp $SK/input.cpp $SK/jpeg_view.cpp build/tjpgd.o
rm -f shots/*.ppm shots/*.png
./build/sim build/thumb.jpg
python3 - <<'PY'
import glob
from PIL import Image
for p in sorted(glob.glob("shots/*.ppm")):
    im = Image.open(p)
    im.resize((im.width * 2, im.height * 2), Image.NEAREST).save(p[:-4] + ".png")
PY
rm -f shots/*.ppm
