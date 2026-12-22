#!/usr/bin/env python3
"""colour.py A.rgba WIDTH HEIGHT R G B AT_LEAST [AT_MOST]

How many pixels of a picture are within 10 of a colour, and whether that
is as many as there should be: something in the scene has the colour it
is meant to have (AT_LEAST), or nothing has one it must not (AT_MOST 0)."""
import sys
a = open(sys.argv[1], 'rb').read()
w, h = int(sys.argv[2]), int(sys.argv[3])
r, g, b = int(sys.argv[4]), int(sys.argv[5]), int(sys.argv[6])
least = int(sys.argv[7])
most = int(sys.argv[8]) if len(sys.argv) > 8 else w * h
if len(a) != w * h * 4:
    sys.exit('colour: the picture is not %dx%d' % (w, h))
count = 0
for i in range(0, w * h * 4, 4):
    count += abs(a[i] - r) <= 10 and abs(a[i + 1] - g) <= 10 and abs(a[i + 2] - b) <= 10
print('colour: %d pixels of (%d, %d, %d)' % (count, r, g, b))
sys.exit(0 if least <= count <= most else 1)
