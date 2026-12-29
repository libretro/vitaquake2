#!/usr/bin/env python3
"""state_diff.py CORE PREFIX [IGNORE]: the variables of CORE that are not the
same in the two dumps of host_state (RHITEST_DUMP=PREFIX), by name.  IGNORE is
a file of names that may differ, each with why."""
import bisect, re, struct, subprocess, sys

def parts(name):
    data, at, out = open(name, 'rb').read(), 0, []
    while at < len(data):
        lo, hi = struct.unpack_from('<QQ', data, at)
        out.append((lo, data[at + 16:at + 16 + hi - lo]))
        at += 16 + hi - lo
    return out

core, prefix = sys.argv[1:3]
fine = {line.split()[0] for line in open(sys.argv[3]) if line.strip() and line[0] != '#'} if len(sys.argv) > 3 else set()
names = sorted((int(a, 16), int(s, 16), n) for a, s, t, n in
               (l.split() for l in subprocess.run(['nm', '-S', core], capture_output=True, text=True).stdout.splitlines() if len(l.split()) == 4)
               if t in 'bBdD')
starts = [n[0] for n in names]
found = {}
for (lo, a), (_, b) in zip(parts(prefix + '.1'), parts(prefix + '.2')):
    if a == b:
        continue
    for at in range(0, len(a), 4096):
        if a[at:at + 4096] == b[at:at + 4096]:
            continue
        for i in range(at, min(at + 4096, len(a))):
            if a[i] != b[i]:
                k = bisect.bisect_right(starts, lo + i) - 1
                n = names[k] if k >= 0 and lo + i < names[k][0] + names[k][1] else (0, 0, '?%x' % (lo + i))
                found.setdefault(n[2], []).append(lo + i - n[0])
bad = 0
for name, where in sorted(found.items()):
    if re.sub('^(rogue|xatrix|zaero)_', '', name.split('.')[0]) in fine:
        continue
    bad += 1
    print('%s: %d bytes, from %d on' % (name, len(where), where[0]))
print('state: %d variables differ that should not' % bad)
sys.exit(bad != 0)
