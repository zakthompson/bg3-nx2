#!/usr/bin/env python3
# The programs' icon in the homebrew menu, launcher/icon.jpg: a twenty-sided die, drawn here. Needs Pillow.
import math, os
from PIL import Image, ImageDraw, ImageFont
S = 1024
im = Image.new("RGB", (S, S), (24, 20, 30))
d = ImageDraw.Draw(im)
for i in range(S // 2, 0, -4):  # a glow behind the die
    t = 1 - i / (S / 2)
    d.ellipse([S / 2 - i * 1.3, S / 2 - i * 1.3, S / 2 + i * 1.3, S / 2 + i * 1.3], fill=(int(24 + 70 * t), int(20 + 14 * t), int(30 + 22 * t)))
at = lambda r, a: (S / 2 + r * math.sin(math.radians(a)), S / 2 - r * math.cos(math.radians(a)))
outer = [at(420, a) for a in range(0, 360, 60)]
inner = [at(250, a) for a in (0, 120, 240)]
faces = [((inner[0], inner[1], inner[2]), (196, 62, 48))]
for k in range(3):
    a, b = inner[k], inner[(k + 1) % 3]
    corner, side, other = outer[2 * k], outer[2 * k + 1], outer[(2 * k + 2) % 6]
    faces += [((a, side, b), (158, 44, 40)), ((a, corner, side), (124, 32, 36)), ((b, side, other), (102, 26, 34))]
for f, c in faces: d.polygon(f, fill=c)
for f, _ in faces: d.line([*f, f[0]], fill=(240, 200, 130), width=12, joint="curve")
for path in ("/System/Library/Fonts/Supplemental/Georgia Bold.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf"):
    if os.path.exists(path):
        d.text((S / 2, S / 2 + 6), "20", font=ImageFont.truetype(path, 190), fill=(250, 226, 170), anchor="mm")
        break
im.resize((256, 256), Image.LANCZOS).save(os.path.join(os.path.dirname(os.path.abspath(__file__)), "icon.jpg"), quality=92)
