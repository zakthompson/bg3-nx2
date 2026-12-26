#!/usr/bin/env python3
# timeline.py <log with BG3_TURNS=2> <picture> [which frame, counted from the end]: draws one frame. A row per thread; ready but waiting is a thin line before a job
import sys, colorsys
from PIL import Image, ImageDraw, ImageFont
frames = []
for l in open(sys.argv[1], errors='replace'):
    if l.startswith('[line] frame'): frames.append((l, []))
    elif l.startswith('[line]') and frames:
        x = l.split()
        if len(x) == 10: frames[-1][1].append((x[1], float(x[2]), float(x[3]), None if x[4] == '-' else float(x[4]), int(x[5]), x[6], x[7], int(x[8]), x[9]))
head, jobs = frames[-int(sys.argv[3]) if len(sys.argv) > 3 else -1]
x = head.replace(',', '').split(); a, z = float(x[3]), float(x[5])
threads = sorted({j[0] for j in jobs}, key=lambda t: ('GameThread' not in t, 'main' != t, t))
W, ROW, LEFT = 2400, 74, 150
im = Image.new('RGB', (W, 60 + ROW * len(threads)), 'white'); d = ImageDraw.Draw(im)
font = ImageFont.truetype('/System/Library/Fonts/Menlo.ttc', 13)
at = lambda t: LEFT + (t - a) / (z - a) * (W - LEFT - 20)
for t in range(int(a), int(z) + 1): d.line((at(t), 30, at(t), im.height), fill='#dddddd' if t else '#ff0000', width=1 if t else 3); t % 2 or d.text((at(t) + 2, 12), str(t), fill='black', font=font)
colour = lambda run: tuple(int(c * 255) for c in colorsys.hls_to_rgb(int(run, 16) // 16 * 0.618034 % 1, .72, .7))
for i, t in enumerate(threads):
    y = 40 + i * ROW; d.text((4, y + 14), t, fill='black', font=font); d.line((0, y - 4, W, y - 4), fill='#999999')
    for _, b, e, r, depth, run, group, queue, by in sorted((j for j in jobs if j[0] == t), key=lambda j: j[4]):
        top = y + depth % 4 * 15; d.rectangle((at(max(a, b)), top, max(at(e), at(b) + 1), top + 26), fill=colour(run), outline='#555555')
        if at(e) - at(max(a, b)) > 48: d.text((at(max(a, b)) + 2, top + 5), run[-6:] + (' ' + group if group not in ('10002', '10000') else ''), fill='black', font=font)
im.save(sys.argv[2]); print(head.strip(), '| jobs', len(jobs))
late = sorted((j for j in jobs if j[3] is not None and j[1] - j[3] > .5 and j[1] > 0), key=lambda j: j[1])
for j in late[:60]: print('%-14s ready %6.2f began %6.2f ended %6.2f  %s group %s queue %d by %s' % (j[0], j[3], j[1], j[2], j[5], j[6], j[7], j[8]))
