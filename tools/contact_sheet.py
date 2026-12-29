"""Puts PNGs side by side, two per row, so that figures can be checked at one look.

Usage: python3 tools/contact_sheet.py out.png a.png b.png ...
"""
import sys

from PIL import Image

if len(sys.argv) < 3:
    sys.exit(__doc__)
out, *files = sys.argv[1:]
WIDTH = 900
images = [Image.open(f).convert("RGB") for f in files]
images = [i.resize((WIDTH, i.height * WIDTH // i.width)) for i in images]
rows = [images[k:k + 2] for k in range(0, len(images), 2)]
sheet = Image.new("RGB", (WIDTH * 2, sum(max(i.height for i in r) for r in rows)), "white")
y = 0
for row in rows:
    for k, image in enumerate(row):
        sheet.paste(image, (k * WIDTH, y))
    y += max(i.height for i in row)
sheet.save(out)
