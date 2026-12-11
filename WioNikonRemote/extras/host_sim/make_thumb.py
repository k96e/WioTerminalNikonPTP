# Creates a 160x120 baseline JPEG like a camera EXIF thumbnail (test asset).
import sys
from PIL import Image, ImageDraw

w, h = 160, 120
img = Image.new("RGB", (w, h))
d = ImageDraw.Draw(img)
for y in range(h):  # dusk sky gradient
    t = y / h
    d.line([(0, y), (w, y)], fill=(int(40 + 200 * t), int(60 + 90 * t), int(140 - 60 * t)))
d.ellipse([98, 52, 128, 82], fill=(255, 196, 90))           # sun
d.polygon([(0, 95), (40, 62), (75, 88), (110, 58), (160, 92), (160, 120), (0, 120)], fill=(28, 34, 44))
d.rectangle([0, 108, 160, 120], fill=(16, 20, 26))
img.save(sys.argv[1] if len(sys.argv) > 1 else "thumb.jpg", quality=85, subsampling=2)
