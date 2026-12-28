#!/usr/bin/env python3
"""compare.py A.rgba B.rgba WIDTH HEIGHT [MAX_MEAN [MAX_BAD_FRACTION]]

Two pictures of the same scene from two renderers: the mean difference of
a channel, and the fraction of pixels that differ by more than 24 (edges
land a pixel apart between rasterizers; flat areas must agree)."""
import sys
a = open(sys.argv[1], 'rb').read()
b = open(sys.argv[2], 'rb').read()
w, h = int(sys.argv[3]), int(sys.argv[4])
max_mean = float(sys.argv[5]) if len(sys.argv) > 5 else 1.5
max_bad = float(sys.argv[6]) if len(sys.argv) > 6 else 0.02
if len(a) != w * h * 4 or len(b) != w * h * 4:
    sys.exit('compare: a picture is not %dx%d' % (w, h))
total = bad = 0
for y in range(h):
    p, q = a[y * w * 4:(y + 1) * w * 4], b[y * w * 4:(y + 1) * w * 4]
    if p == q: # most of them
        continue
    r, g, l = ([abs(i - j) for i, j in zip(p[c::4], q[c::4])] for c in range(3))
    total += sum(r) + sum(g) + sum(l)
    bad += sum(d > 24 for d in map(max, r, g, l))
mean = total / (w * h * 3.0)
frac = bad / float(w * h)
print('compare: mean difference %.3f, %.2f%% of pixels apart' % (mean, frac * 100))
sys.exit(0 if mean <= max_mean and frac <= max_bad else 1)
