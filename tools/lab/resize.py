# resize.py RUN: for each "edge" drag of a GSHELL run, what the window showed meanwhile and when it was right again.
# Frames are <µs>-<window>-<how>.bmp: "exact" is Windows' own picture at the window's size, "scaled"/"filled" a stretched one.
import os, sys, collections
F = os.path.expanduser(f'~/.cache/lsw-lab/frames/{sys.argv[1]}')
log = [l.split() for l in open(f'{F}/steps.log')]
frames = sorted((int(f.split('-')[0]), f.split('-')[2][:-4]) for f in os.listdir(F) if f.endswith('.bmp') and not f.split('-')[1] == '00000000')
for i, l in enumerate(log):
    if l[1] != 'edge':
        continue
    start = int(l[0]); end = next(int(m[0]) for m in log[i + 1:] if m[1] == 'after')
    during = [h for t, h in frames if start <= t <= end - 1500000]
    upto = next((int(m[0]) for m in log[i + 1:] if m[1] not in ('after',)), 10 ** 18)
    after = [t for t, h in frames if end - 1500000 < t < upto]
    kinds = collections.Counter(during)
    secs = (end - 1500000 - start) / 1e6
    print(f'drag {l[2]}: {len(during)} pictures in {secs:.1f} s ({len(during) / secs:.0f} a second): {dict(kinds)}; last picture {((after[-1] if after else end) - (end - 1500000)) / 1000:.0f} ms after letting go')
