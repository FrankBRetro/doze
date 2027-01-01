/* Doze: the PC's display: CGA and VGA as far as programs under DOS need them, and INT 10
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "pm.h"
#include "sys.h"
#define M(a) (*(full386 ? sys_bios(a) : ram + (a)))
#include <string.h>

u8 vmode, vplanar, vdirty; u16 vstart; u8 vga_pal[16], dac[256][3]; u8 *vplane;
u8 vga_seq[8], vga_gc[16], v_dirty[256]; u32 v_latch;    /* v_dirty: which 256 bytes of the planes were written to */
u8 vga_si, vga_gi;
#define si vga_si
#define gi vga_gi
#define seq vga_seq
#define gc vga_gc
#define latch ((u8 *)&v_latch)
static u8 crtc[32], attr[32], ci, ai, aflip, misc; static u16 dr, dw; static u8 dpos, feat;
#define BDA 0x400L

/* ---- planes: what a byte that is read or written at A0000 does ----
   The four planes of a byte are one long of vplane. On the Atari vga.s does it, with the registers spread over longs. */
#ifndef HOST
u32 v_ne, v_sr, v_srf, v_m, v_nm, v_s; u16 v_mode, v_f, v_rot; short v_rp;
static u32 all4(int v) { u32 w = (u32)v & 255; w |= w << 8; return w | w << 16; }
static void regs(void)
{
    extern u32 v_exp[16]; u32 e = v_exp[gc[1] & 15];
    v_ne = ~e; v_srf = v_exp[gc[0] & 15]; v_sr = v_srf & e; v_m = all4(gc[8]); v_nm = ~v_m; v_s = v_exp[seq[2] & 15];
    v_mode = gc[5] & 3; v_f = gc[3] >> 3 & 3; v_rot = gc[3] & 7; v_rp = gc[5] & 8 ? -1 : gc[4] & 3;
}
/* read mode 1: which pixels have the colour? */
int vga_same(void)
{
    int i, v = 255; for (i = 0; i < 4; i++) if (gc[7] >> i & 1) v &= ~(latch[i] ^ (gc[2] >> i & 1 ? 255 : 0));
    return v & 255;
}
#else
static void regs(void) { }
int vga_rd(u32 a)
{
    u8 *p = vplane + ((a & 0xffff) << 2); int i, v;
    latch[0] = p[0]; latch[1] = p[1]; latch[2] = p[2]; latch[3] = p[3];
    if (!(gc[5] & 8)) return p[gc[4] & 3];
    for (v = 255, i = 0; i < 4; i++) if (gc[7] >> i & 1) v &= ~(p[i] ^ (gc[2] >> i & 1 ? 255 : 0));
    return v & 255;
}
void vga_wr(u32 a, int v)
{
    u8 *p = vplane + ((a & 0xffff) << 2); int i, m = gc[8], r = gc[3] & 7, f = gc[3] >> 3 & 3, w = gc[5] & 3, b;
    v &= 255; if (r && w != 2 && w != 1) v = (v >> r | v << (8 - r)) & 255;
    if (w == 3) { m &= v; f = 0; }
    for (i = 0; i < 4; i++) if (seq[2] >> i & 1)
    {
        if (w == 1) { p[i] = latch[i]; continue; }
        if (w == 0) b = gc[1] >> i & 1 ? (gc[0] >> i & 1 ? 255 : 0) : v;
        else if (w == 2) b = v >> i & 1 ? 255 : 0;
        else b = gc[0] >> i & 1 ? 255 : 0;
        if (f == 1) b &= latch[i]; else if (f == 2) b |= latch[i]; else if (f == 3) b ^= latch[i];
        p[i] = (u8)((b & m) | (latch[i] & ~m));
    }
}
#endif
int vga_in(int p)
{
    switch (p)
    {
    case 0x3c0: return ai; case 0x3c1: return attr[ai & 31]; case 0x3c2: return 0x10; case 0x3c4: return si; case 0x3c5: return seq[si & 7]; case 0x3c6: return 255; case 0x3c7: return 0;
    case 0x3c8: return dw; case 0x3c9: { int v = dac[dr & 255][dpos]; if (++dpos == 3) { dpos = 0; dr++; } return v; }
    case 0x3cc: return misc; case 0x3ce: return gi; case 0x3cf: return gc[gi & 15]; case 0x3b4: case 0x3d4: return ci; case 0x3b5: case 0x3d5: return crtc[ci & 31];
    case 0x3ba: case 0x3da: aflip = 0; feat ^= 9; return feat;
    }
    return 255;
}
void vga_out(int p, int v)
{
    switch (p)
    {
    case 0x3c0: if (!aflip) ai = (u8)v; else { attr[ai & 31] = (u8)v; if ((ai & 31) < 16) vga_pal[ai & 15] = v & 63; vdirty = 1; } aflip ^= 1; break;
    case 0x3c2: misc = (u8)v; break; case 0x3c4: si = (u8)v; break; case 0x3c5: seq[si & 7] = (u8)v; regs(); break;
    case 0x3c7: dr = (u16)v; dpos = 0; break; case 0x3c8: dw = (u16)v; dpos = 0; break;
    case 0x3c9: dac[dw & 255][dpos] = v & 63; if (++dpos == 3) { dpos = 0; dw++; } vdirty = 1; break;
    case 0x3ce: gi = (u8)v; break; case 0x3cf: gc[gi & 15] = (u8)v; regs(); break;
    case 0x3b4: case 0x3d4: ci = (u8)v; break;
    case 0x3b5: case 0x3d5: crtc[ci & 31] = (u8)v; if (ci == 12 || ci == 13) { vstart = (u16)(crtc[12] << 8 | crtc[13]); vdirty = 1; } break;
    case 0x3d9: vdirty = 1; break;
    }
}
void vsize(int *w, int *h, int *planes)
{
    static const short t[20][3] = { {320,400,4}, {320,400,4}, {640,400,4}, {640,400,4}, {320,200,2}, {320,200,2}, {640,200,1}, {640,400,4}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0}, {320,200,4}, {640,200,4}, {640,350,1}, {640,350,4}, {640,480,1}, {640,480,4}, {320,200,8} };
    int m; if (vesa_size(w, h)) { *planes = vesa_bits(); return; }
    m = vmode > 19 || !t[vmode][0] ? 3 : vmode; *w = t[m][0]; *h = t[m][1]; *planes = t[m][2];
}

/* ---- text ---- */
static u32 tpage(int p) { return (vmode == 7 ? 0xb0000L : 0xb8000L) + (u32)p * rdw(BDA + 0x4c); }
#define COLS M(BDA + 0x4a)
#define ROWS (M(BDA + 0x84) + 1)
#define TEXT (vmode < 4 || vmode == 7)
static void cursor(int p, int x, int y) { M(BDA + 0x50 + p * 2) = (u8)x; M(BDA + 0x51 + p * 2) = (u8)y; if (p == M(BDA + 0x62)) { u16 o = (u16)(rdw(BDA + 0x4e) / 2 + y * COLS + x); crtc[14] = (u8)(o >> 8); crtc[15] = (u8)o; } }
static void pixel(int x, int y, int c)
{
    u32 a;
    if (vplanar) { a = (u32)y * rdw(BDA + 0x4a) + (x >> 3); if (a < 65536L) { u8 *p = vplane + (a << 2); int m = 128 >> (x & 7), i; for (i = 0; i < 4; i++) if (c & 128) { if (c >> i & 1) p[i] ^= m; } else if (c >> i & 1) p[i] |= m; else p[i] &= ~m; } return; }
    if (vmode == 6) { a = 0xb8000L + (y & 1 ? 0x2000 : 0) + (y >> 1) * 80 + (x >> 3); if (c & 1) M(a) |= 128 >> (x & 7); else M(a) &= ~(128 >> (x & 7)); return; }
    if (vmode == 0x11) { a = 0xa0000L + (u32)y * 80 + (x >> 3); if (c & 1) M(a) |= 128 >> (x & 7); else M(a) &= ~(128 >> (x & 7)); return; }
    if (vmode >= VESA_MODE) { vesa_pixel(x, y, c); return; }
    if (vmode == 0x13) { M(0xa0000L + (u32)y * 320 + x) = (u8)c; return; }
    if (vmode == 4 || vmode == 5) { int s = 6 - (x & 3) * 2; a = 0xb8000L + (y & 1 ? 0x2000 : 0) + (y >> 1) * 80 + (x >> 2); M(a) = (u8)((M(a) & ~(3 << s)) | (c & 3) << s); }
}
static void glyph(int c, int x, int y, int col)
{
    int h = M(BDA + 0x85), i, k; const u8 *f = h == 8 ? font8[c & 255] : font16[c & 255];
    if (!col) col = 15;
    for (i = 0; i < h; i++) for (k = 0; k < 8; k++) if (f[i] >> (7 - k) & 1) pixel(x * 8 + k, y * h + i, col); else if (!(col & 128)) pixel(x * 8 + k, y * h + i, 0);
}
static void scroll(int n, int at, int x0, int y0, int x1, int y1, int up)
{
    int y, x, h = y1 - y0 + 1; u32 b;
    if (!TEXT)
    {
        if (n == 0 || n >= h) { int c = M(BDA + 0x85); int yy, xx; for (yy = y0 * c; yy < (y1 + 1) * c; yy++) for (xx = x0 * 8; xx < (x1 + 1) * 8; xx++) pixel(xx, yy, at & 15); }
        return;
    }
    if (x1 >= COLS) x1 = COLS - 1; if (y1 >= ROWS) y1 = ROWS - 1; h = y1 - y0 + 1;
    b = tpage(M(BDA + 0x62)); if (n == 0 || n > h) n = h;
    for (y = 0; y < h; y++)
    {
        int to = up ? y0 + y : y1 - y, from = up ? to + n : to - n; u8 *d = &M(b + ((u32)to * COLS + x0) * 2), *s = &M(b + ((u32)from * COLS + x0) * 2);
        if (y + n < h) memmove(d, s, (x1 - x0 + 1) * 2);
        else for (x = x0; x <= x1; x++) { *d++ = ' '; *d++ = (u8)at; }
    }
}
void tty(int c)
{
    int p = M(BDA + 0x62), x = M(BDA + 0x50 + p * 2), y = M(BDA + 0x51 + p * 2);
    if (c == 7) return; if (c == 8) { if (x) x--; } else if (c == 13) x = 0; else if (c == 10) y++;
    else
    {
        if (TEXT) M(tpage(p) + ((u32)y * COLS + x) * 2) = (u8)c; else glyph(c, x, y, (int)rBL);
        if (++x == COLS) { x = 0; y++; }
    }
    if (y >= ROWS) { y = ROWS - 1; scroll(1, TEXT ? M(tpage(p) + ((u32)y * COLS + x) * 2 + 1) : 0, 0, 0, COLS - 1, ROWS - 1, 1); }
    cursor(p, x, y);
}
static const u8 ega16[16][3] = { {0,0,0}, {0,0,42}, {0,42,0}, {0,42,42}, {42,0,0}, {42,0,42}, {42,21,0}, {42,42,42}, {21,21,21}, {21,21,63}, {21,63,21}, {21,63,63}, {63,21,21}, {63,21,63}, {63,63,21}, {63,63,63} };
static void colours(void)
{
    int i, k;
    for (i = 0; i < 64; i++) { dac[i][0] = (u8)((i >> 2 & 1) * 42 + (i >> 5 & 1) * 21); dac[i][1] = (u8)((i >> 1 & 1) * 42 + (i >> 4 & 1) * 21); dac[i][2] = (u8)((i & 1) * 42 + (i >> 3 & 1) * 21); }
    for (i = 0; i < 16; i++) vga_pal[i] = attr[i] = (u8)(i < 8 ? (i == 6 ? 0x14 : i) : 0x38 + i - 8);
    if (BYTES || DEEP) for (i = 0; i < 256; i++) for (k = 0; k < 3; k++) dac[i][k] = i < 16 ? ega16[i][k] : i < 32 ? (u8)((i - 16) * 4) : (u8)((k == 0 ? (i - 32) / 36 % 6 : k == 1 ? (i - 32) / 6 % 6 : (i - 32) % 6) * 12);
    if (vmode == 4 || vmode == 5 || vmode == 6 || vmode == 13 || vmode == 14) for (i = 0; i < 16; i++) vga_pal[i] = attr[i] = (u8)(i < 8 ? (i == 6 ? 0x14 : i) : 0x38 + i - 8);
    if (vmode == 0x11 || vmode == 6) { for (i = 1; i < 16; i++) vga_pal[i] = attr[i] = 0x3f; vga_pal[0] = attr[0] = 0; }
}
static void set_mode(int m)
{
    int keep = m & 128, i, v = m < VESA_MODE || m >= 0x80 ? 0 : m, w = 0, h = 0; m &= 127;
    if (v) keep = 1; else if (m > 0x13 || (m > 7 && m < 13)) return;
    vmode = (u8)m; if (v) vesa_size(&w, &h); vplanar = m == 13 || m == 14 || m == 15 || m == 16 || m == 18 || (v && vesa_bits() == 4); vstart = 0; vdirty = 1;
    for (i = 0; i < 16; i++) gc[i] = 0; gc[8] = 255; gc[7] = 15; seq[2] = 15; crtc[12] = crtc[13] = 0; seq[4] = 6; gc[6] = 5; regs();
    M(BDA + 0x49) = (u8)m; M(BDA + 0x4a) = m == 0 || m == 1 || m == 4 || m == 5 || m == 13 || m == 19 ? 40 : 80; M(BDA + 0x4b) = 0; wrw(BDA + 0x4c, m < 2 ? 2048 : m < 4 || m == 7 ? 4096 : 0x4000); wrw(BDA + 0x4e, 0); wrw(BDA + 0x60, 0x0607);
    for (i = 0; i < 16; i++) M(BDA + 0x50 + i) = 0;
    M(BDA + 0x62) = 0; wrw(BDA + 0x63, m == 7 ? 0x3b4 : 0x3d4); M(BDA + 0x84) = m == 17 || m == 18 ? 29 : 24; M(BDA + 0x85) = m >= 17 && m < 19 ? 16 : m >= 4 && m != 7 && m != 16 && m != 15 ? 8 : m < 16 && m != 15 ? 16 : 14; if (m == 15 || m == 16) M(BDA + 0x85) = 8;
    M(BDA + 0x87) = 0x60; M(BDA + 0x88) = 9; M(BDA + 0x89) = 0x11; M(BDA + 0x8a) = 8;
    if (v) { M(BDA + 0x4a) = (u8)(w >> 3); M(BDA + 0x84) = (u8)(h / 16 - 1); M(BDA + 0x85) = 16; }
    colours();
    if (keep) return;
    if (TEXT) { u32 b = m == 7 ? 0xb0000L : 0xb8000L; for (i = 0; i < 16384; i++) { M(b + i * 2UL) = ' '; M(b + i * 2UL + 1) = 7; } }
    else if (vplanar) memset(vplane, 0, 262144L); else if (m < 8) memset(ram + 0xb8000L, 0, 32768L); else memset(ram + 0xa0000L, 0, 65536L);
}
void video_reset(void) { set_mode(3); }
void video_mode(int m) { set_mode(m); }
void int10(void)
{
    int f = rAH, al = (int)rAL, p = (int)rBH & 7, i, x, y; u32 a;
    switch (f)
    {
    case 0: set_mode((al & 127) >= VESA_MODE ? 0x7f : al); break;
    case 0x4f: vesa_int(); break;
    case 1: wrw(BDA + 0x60, (int)rCX); vdirty = 1; break;
    case 2: cursor(p, (int)rDL, (int)rDH); break;
    case 3: rCX = rdw(BDA + 0x60); rDX = rdw(BDA + 0x50 + p * 2); break;
    case 5: M(BDA + 0x62) = (u8)(al & 7); wrw(BDA + 0x4e, (al & 7) * rdw(BDA + 0x4c)); vstart = (u16)(rdw(BDA + 0x4e) / 2); vdirty = 1; break;
    case 6: case 7: scroll(al, (int)rBH, (int)rCL, (int)rCH, (int)rDL, (int)rDH, f == 6); break;
    case 8: if (TEXT) rAX = rdw(tpage(p) + ((u32)M(BDA + 0x51 + p * 2) * COLS + M(BDA + 0x50 + p * 2)) * 2); else rAX = 0; break;
    case 9: case 10:
        x = M(BDA + 0x50 + p * 2); y = M(BDA + 0x51 + p * 2);
        for (i = 0; i < (int)rCX; i++)
        {
            if (TEXT) { a = tpage(p) + ((u32)y * COLS + x + i) * 2; if (a < 0xc0000L) { M(a) = (u8)al; if (f == 9) M(a + 1) = (u8)rBL; } }
            else if (x + i < COLS) glyph(al, x + i, y, (int)rBL);
        }
        break;
    case 11: vdirty = 1; break;
    case 12: pixel((int)rCX, (int)rDX, al); break;
    case 13: rAX = (rAX & 0xff00); break;
    case 14: tty(al); break;
    case 15: rAX = (u32)COLS << 8 | vmode; rBX = (rBX & 255) | (u32)M(BDA + 0x62) << 8; break;
    case 16:
        switch (al)
        {
        case 0: if (rBL < 16) vga_pal[rBL] = attr[rBL] = rBH & 63; break;
        case 2: a = LIN(sES, rDX); for (i = 0; i < 16; i++) vga_pal[i] = attr[i] = M(a + i) & 63; break;
        case 7: rBX = (rBX & 255) | (u32)attr[rBL & 31] << 8; break;
        case 0x10: dac[rBL][0] = rDH & 63; dac[rBL][1] = rCH & 63; dac[rBL][2] = rCL & 63; break;
        case 0x12: a = LIN(sES, rDX); for (i = 0; i < (int)rCX; i++) { dac[(rBX + i) & 255][0] = M(a++) & 63; dac[(rBX + i) & 255][1] = M(a++) & 63; dac[(rBX + i) & 255][2] = M(a++) & 63; } break;
        case 0x15: rDX = (u32)dac[rBL][0] << 8; rCX = (u32)dac[rBL][1] << 8 | dac[rBL][2]; break;
        case 0x17: a = LIN(sES, rDX); for (i = 0; i < (int)rCX; i++) { M(a++) = dac[(rBX + i) & 255][0]; M(a++) = dac[(rBX + i) & 255][1]; M(a++) = dac[(rBX + i) & 255][2]; } break;
        }
        vdirty = 1; break;
    case 17:
        if (al == 0x30) { sES = 0xf000; rBP = rBH == 3 ? 0x9000 : rBH == 1 || rBH == 0 ? rBH == 0 ? 0x9400 : 0xa000 : 0xa000; rCX = M(BDA + 0x85); rDX = (rDX & 0xff00) | M(BDA + 0x84); }
        break;
    case 18: if (rBL == 0x10) { rBX = 3; rCX = 9; } else if (rBL >= 0x30 && rBL <= 0x36) rAX = 0x1212; break;
    case 19:
        { int n = (int)rCX, x0, y0; a = LIN(sES, rBP); x0 = M(BDA + 0x50 + p * 2); y0 = M(BDA + 0x51 + p * 2); cursor(p, (int)rDL, (int)rDH);
          while (n--) { int c = M(a++), at = al & 2 ? M(a++) : (int)rBL; if (c > 13 || (c != 7 && c != 8 && c != 10 && c != 13)) if (TEXT) M(tpage(p) + ((u32)M(BDA + 0x51 + p * 2) * COLS + M(BDA + 0x50 + p * 2)) * 2 + 1) = (u8)at; tty(c); }
          if (!(al & 1)) cursor(p, x0, y0); break; }
    case 0x1a: if (al == 0) { rAX = 0x101a; rAX = 0x001a; rBX = 8; } else rAX = 0x001a; break;
    }
}
