# Generates placeholder icon (48x48) and small icon (24x24) PNGs. Requires Pillow.
from PIL import Image, ImageDraw
import sys
out = sys.argv[1] if len(sys.argv) > 1 else "."
for size, name in ((48, "icon_large.png"), (24, "icon_small.png")):
    im = Image.new("RGBA", (size, size), (40, 90, 160, 255))
    d = ImageDraw.Draw(im)
    d.rectangle([size//4, size//4, size*3//4, size*3//4], outline=(255, 255, 255, 255), width=max(1, size//16))
    im.save(f"{out}/{name}")
