# lag.py RUN: from a GSHELL run of follow.ps1 with "sweep" steps, how long the square trailed the mouse.
# Each saved frame (LSW_TEST_FRAMES, named <µs>-<window>-<how>.bmp) shows the square somewhere; the step log says
# when the mouse was where. A frame's delay: its time minus the last time the mouse was at the square's centre.
import os, sys, statistics
from PIL import Image
C = os.path.expanduser('~/.cache/lsw-lab'); F = f'{C}/frames/{sys.argv[1]}'
log = [l.split() for l in open(f'{F}/steps.log')]
path, sweeps, start, origin = [], [], None, None
for l in log:
    if l[1] == 'sweep':
        start = int(l[0]); origin = tuple(int(v) for v in l[-1].split(',')[:2])
    elif l[1] == 'at':
        path.append((int(l[0]), int(l[2]) - origin[0], int(l[3]) - origin[1]))
    elif l[1] == 'after' and start:
        sweeps.append((start, int(l[0]))); start = None
frames = sorted(f for f in os.listdir(F) if f.endswith('.bmp'))
times = [int(f.split('-')[0]) for f in frames]
rates = []
for a, b in sweeps:
    inside = [t for t in times if a + 300000 <= t <= b - 80000]
    if len(inside) > 1:
        rates.append((len(inside) - 1) / ((inside[-1] - inside[0]) / 1e6))
lags = []
for f, t in zip(frames, times):
    if not any(a <= t <= b for a, b in sweeps):
        continue
    im = Image.open(f'{F}/{f}').convert('L'); w, h = im.size; px = im.load()
    dark = [(x, y) for y in range(40, h, 2) for x in range(0, w, 2) if px[x, y] < 40]
    if not dark or len(dark) > 200:
        continue
    cx = sum(p[0] for p in dark) / len(dark); cy = sum(p[1] for p in dark) / len(dark)
    for pt in reversed([p for p in path if p[0] <= t]):
        if (pt[1] - cx) ** 2 + (pt[2] - cy) ** 2 < 36:
            lags.append((t - pt[0]) / 1000)
            break
print('frames a second while moving:', ', '.join(f'{r:.0f}' for r in rates) or 'none')
if lags:
    lags.sort(); print(f'delay ms: median {statistics.median(lags):.0f}, best {lags[0]:.0f}, 90% under {lags[int(len(lags) * .9)]:.0f}, worst {lags[-1]:.0f}, from {len(lags)} frames')
