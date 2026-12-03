#!/usr/bin/env python3
# makes the view of one mouse out of the view of another that has the same shell: cuts every picture in the folder
# (top, light masks, side pieces) down to the left WIDTH pixels and leaves the rest of the canvas as it is, so every
# x;y in the old view.ini still points at the same spot. the Tyon is the Leadr's left half (the right half is the
# Leadr from an angle, with LEADR printed on it)
# usage: tools/assets/crop-view.py FROM_DIR TO_DIR WIDTH
#   e.g. tools/assets/crop-view.py assets/free/views/2e4c assets/free/views/2e4a 335
# view.ini is not copied: which marker goes where differs (the thumb side markers sit on the cut off half), write it by hand
# needs python3-pil. webp pictures stay webp (quality 95, see-through part lossless, like to-webp.py), png stays png
import os, sys
from PIL import Image

if len(sys.argv) != 4:
    sys.exit('usage: crop-view.py FROM_DIR TO_DIR WIDTH')
src, dst, width = sys.argv[1], sys.argv[2], int(sys.argv[3])
os.makedirs(dst, exist_ok=True)
for name in sorted(os.listdir(src)):
    base, ext = os.path.splitext(name)
    if ext not in ('.png', '.webp'):
        continue
    im = Image.open(os.path.join(src, name)).convert('RGBA')
    im = im.crop((0, 0, min(width, im.width), im.height))
    out = os.path.join(dst, name)
    if ext == '.webp':
        im.save(out, 'WEBP', quality=95, method=6, alpha_quality=100)
    else:
        im.save(out, 'PNG', optimize=True)
    print(out, im.size)
