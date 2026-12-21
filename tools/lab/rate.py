# rate.py RUN: pictures a second shown for each window that got many (the LSW_TEST_FRAMES of a run).
import os, sys
F = os.path.expanduser(f'~/.cache/lsw-lab/frames/{sys.argv[1]}'); by = {}
for f in sorted(os.listdir(F)):
    if f.endswith(('exact.bmp', 'scaled.bmp')):
        by.setdefault(f.split('-')[1], []).append(int(f.split('-')[0]))
for k, t in by.items():
    t = t[len(t) // 5:]  # Once it is going.
    if len(t) > 30:
        print(k, len(t), 'frames,', round((len(t) - 1) / ((t[-1] - t[0]) / 1e6)), 'a second shown')
