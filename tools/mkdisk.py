#!/usr/bin/env python3
"""mkdisk.py IMAGE MB MBR.BIN BOOTSECTOR FOLDER [LABEL [usb]]: a hard disk image with one FAT16 partition that holds the folder. KERNEL.SYS goes first. usb: as a BIOS sees a USB key,
with 255 heads, and a partition that is read by the number of its sectors.
Doze - GPL-2.0-or-later, (c) 2026 Francis C Bullen"""
import sys, os, struct, time
img, mb, mbr, boot, top = sys.argv[1:6]; label = (sys.argv[6] if len(sys.argv) > 6 else 'DOZE').ljust(11)[:11].encode()
usb = len(sys.argv) > 7 and sys.argv[7] == 'usb'; H, S = (255, 63) if usb else (16, 63); cyl = int(mb) * 2048 // (H * S); total = cyl * H * S; start = S; n = total - start
spc = 4 if n < 131072 else 8 if n < 524288 else 16; root = 512; res = 1; fat = 1
while True:
    cl = (n - res - 2 * fat - root // 16) // spc; need = ((cl + 2) * 2 + 511) // 512
    if need <= fat: break
    fat = need
assert 4085 <= cl < 65525
data = bytearray(n * 512); FAT = [0xfff8, 0xffff] + [0] * cl; nxt = 2; base = res + 2 * fat + root // 16
def put(b):
    global nxt
    if not b: return 0
    k = (len(b) + spc * 512 - 1) // (spc * 512); first = nxt; assert nxt + k <= cl + 2, 'the disk is full'
    o = (base + (first - 2) * spc) * 512; data[o:o + len(b)] = b
    for i in range(k): FAT[nxt] = nxt + 1 if i < k - 1 else 0xffff; nxt += 1
    return first
def when(p):
    t = time.localtime(os.path.getmtime(p)); y = max(t.tm_year, 1980)
    return t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec // 2, (y - 1980) << 9 | t.tm_mon << 5 | t.tm_mday
def short(x, had):                              # its name of 8.3, and whether it needs a long one beside it
    up = x.upper(); a, _, e = up.rpartition('.') if '.' in x else (up, '', '')
    if up.count('.') <= 1 and 0 < len(a) <= 8 and len(e) <= 3 and ' ' not in x and '+' not in x: return (a, e), False
    a = ''.join(c for c in a if c not in ' .+,;=[]') or 'X'; e = ''.join(c for c in e if c not in ' +,;=[]')[:3]; k = 1
    while (a[:7 - len(str(k))] + '~%d' % k, e) in had: k += 1
    return (a[:7 - len(str(k))] + '~%d' % k, e), True
def entry(name, attr, first, size, p, had):
    (a, e), long = short(name, had); had.add((a, e)); tm, d = when(p); out = b''; n = a.ljust(8).encode() + e.ljust(3).encode()
    if long:
        c = 0
        for v in n: c = ((c & 1) << 7 | c >> 1) + v & 255
        w = name.encode('utf-16le') + b'\0\0'; w = w[:-2] if len(name) % 13 == 0 else w; k = (len(name) + 12) // 13; w = w.ljust(k * 26, b'\xff')
        for i in range(k - 1, -1, -1):
            q = w[i * 26:i * 26 + 26]; out += bytes([i + 1 | (0x40 if i == k - 1 else 0)]) + q[:10] + b'\x0f\0' + bytes([c]) + q[10:22] + b'\0\0' + q[22:]
    return out + n + bytes([attr]) + bytes(10) + struct.pack('<HHHI', tm, d, first, size)
def folder(p, up):
    names = sorted((x for x in os.listdir(p) if not x.startswith('.')), key=lambda x: (x.upper() != 'KERNEL.SYS', x.upper() != 'COMMAND.COM', x.upper())); out = b''; subs = []
    if up is not None:
        k = (sum(1 + (len(x) + 12) // 13 for x in names) + 2) * 32; me = put(bytes(k)); out += b'.          \x10' + bytes(10) + struct.pack('<HHHI', *when(p), me, 0) + b'..         \x10' + bytes(10) + struct.pack('<HHHI', *when(p), up, 0)
    else: me = 0
    had = set()
    for x in names:
        q = os.path.join(p, x)
        if os.path.isdir(q): out += entry(x, 0x10, folder(q, me), 0, q, had)
        else: b = open(q, 'rb').read(); out += entry(x, 0x20, put(b), len(b), q, had)
    if up is None: out += label + b'\x08' + bytes(10) + struct.pack('<HHHI', *when(p), 0, 0); assert len(out) <= root * 32; o = (res + 2 * fat) * 512
    else: o = (base + (me - 2) * spc) * 512
    data[o:o + len(out)] = out; return me
folder(top, None)
f = struct.pack('<%dH' % len(FAT), *FAT)
for i in range(2): data[(res + i * fat) * 512:(res + i * fat) * 512 + len(f)] = f
b = bytearray(open(boot, 'rb').read()[:512]); b[3:11] = b'DOZE1.0 '
b[11:62] = struct.pack('<HBHBHHBHHHII', 512, spc, res, 2, root, n if n < 65536 else 0, 0xf8, fat, S, H, start, n if n >= 65536 else 0) + struct.pack('<BBBI', 0x80, 0, 0x29, 0x19861225) + label + b'FAT16   '
data[:512] = b
m = bytearray(open(mbr, 'rb').read().ljust(512, b'\0')); e = cyl - 1
m[446:462] = bytes([0x80, 1, 1, 0, 14 if usb else 6, H - 1, S | (e >> 2 & 0xc0), e & 255]) + struct.pack('<II', start, n); m[510:512] = b'\x55\xaa'
open(img, 'wb').write(bytes(m) + bytes((S - 1) * 512) + data); print('%s: %d of %d K used, C/H/S %d/%d/%d' % (img, (nxt - 2) * spc // 2, cl * spc // 2, cyl, H, S))
