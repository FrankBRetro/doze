#!/usr/bin/env python3
"""mkfont.py PSF-FILE > font.c: the PC's character sets from a PSF font of 8 x 16 (GPL, from OpenGEM). 8 x 8 is made from it."""
import sys
d = open(sys.argv[1], 'rb').read(); assert d[:2] == b'\x36\x04'; h = d[3]; g = [d[4 + i * h:4 + i * h + h] for i in range(256)]
print('/* made by tools/mkfont.py: do not edit */\n#include "doze.h"\nu8 font16[256][16] = {')
def fit(r, n):
    if len(r) == n: return list(r)
    return [r[i * len(r) // n] if n >= len(r) else r[i * len(r) // n] | (r[(i * len(r) + len(r) // 2) // n] if i % 3 == 1 else 0) for i in range(n)]
for x in g: print('    {' + ','.join(map(str, fit(x, 16))) + '},')
print('};\nu8 font8[256][8] = {')
for x in g: r = fit(x, 16); print('    {' + ','.join(str(r[i * 2] | r[i * 2 + 1]) for i in range(8)) + '},')
print('};')
