/* Doze: the PC's screen, in the format of the Atari's, and only what has changed
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE

   Colours: each of the PC's 16 becomes a pixel, or on a screen with 2 or 4 colours perhaps a pattern of two pixels.
   For each plane of the Atari there is a table of 16 bits: is it set for colour 0, 1 ...? Two of them, for even and odd
   columns; the odd lines change them round. */
#include "doze.h"
#include "app.h"
#include <tos.h>
#include <string.h>
#include <stdlib.h>

u8 *vbuf, vfull, vsmall, vown; int vplanes, pw = 640, ph = 400; long vline; short band[24][2]; int nbands;
u8 vpix[256]; short vrgb[256][3]; int vpens;
extern u8 v_dirty[256];
static u8 *shadow;                      /* what was drawn last: 256K */
static u8 row[1024];                    /* lines that are new */
static u8 fresh, simple; static u16 odd_start; static int cur_old = -1, cell_h = 16;
static u16 tab[2][8];                   /* even and odd columns, planes */
static u32 pix256[256];                 /* 256 colours, or the 16, for pixels that are numbers */
static u8 pair[16][2];
#define TEXT (vmode < 4 || vmode == 7)

/* 16 and 32 bits a pixel: a byte of a plane becomes 8 nibbles, 4 planes together 8 colours, and two colours at once pixels */
u32 nib[256]; static u32 two[512];
void deep_line(const u32 *s, u8 *d, int n, const u32 *t, int wide);     /* hw.s: n longs of planes */
/* hw.s: n bytes of two colours, given as 8 nibbles each; skip: from one to the next in d */
void deep_bits(const u8 *s, u8 *d, int n, const u32 *t, int wide, u32 fg, u32 bg, long skip);
#define EIGHT(c) ((u32)(c) * 0x11111111UL)
int view_init(void)
{
     int b, i;
    for (b = 0; b < 256; b++) { nib[b] = 0; for (i = 0; i < 8; i++) if (b >> (7 - i) & 1) nib[b] |= 15UL << (28 - 4 * i); }
    shadow = malloc(262144L); return shadow != 0; }
/* pictures of VESA's modes: is there memory to remember what was drawn? */
int view_room(long n)
{
    static long have = 262144L;
    u8 *p;
    if (n <= have)
    {
        return 1;
    }
    p = realloc(shadow, n);
    if (!p)
    {
        return 0;
    }
    shadow = p;
    have = n;
    fresh = 1;
    return 1;
}
void view_all(void) { fresh = 1; memset(v_dirty, 1, 256); cur_old = -1; }
int view_size(void)
{
    int w, h, p; vsize(&w, &h, &p); if (TEXT && vsmall) h >>= 1; cell_h = TEXT && vsmall ? 8 : 16;
    if (w == pw && h == ph) return 0; pw = w; ph = h; return 1;
}
static int light(const int *c) { return c[0] * 3 + c[1] * 6 + c[2]; }       /* 0-630 */
void pc_rgb(int c, int *rgb) { int i, d = vga_pal[c & 15]; for (i = 0; i < 3; i++) rgb[i] = dac[d][i]; }
static int nearest(const int *c)
{
    int i, best = 0; long d, m = 0x7fffffffL, r, g, b;
    for (i = 0; i < vpens; i++)
    {
        r = vrgb[i][0] - c[0] * 16; g = vrgb[i][1] - c[1] * 16; b = vrgb[i][2] - c[2] * 16; d = r * r * 2 + g * g * 3 + b * b;
        if (d < m) { m = d; best = i; }
    }
    return vpix[best];
}
static u32 number(const int *c) { return vplanes == 16 ? (u32)(c[0] >> 1) << 11 | (c[1] >> 1) << 6 | c[2] >> 1 : (u32)(c[0] << 2 | c[0] >> 4) << 16 | (u32)(c[1] << 2 | c[1] >> 4) << 8 | (c[2] << 2 | c[2] >> 4); }
void view_colours(void)
{
    int c, k, i, n = BYTES ? 256 : 16, rgb[3], l, deep = DEEP;
    if (deep && vplanes > 8) return;
    if (BYTES || deep)
    {
        for (c = 0; c < 256; c++)
        {
            for (i = 0; i < 3; i++) rgb[i] = dac[c][i];
            if (deep) { rgb[0] = c / 36 % 6 * 63 / 5; rgb[1] = c / 6 % 6 * 63 / 5; rgb[2] = c % 6 * 63 / 5; }        /* see deep_to() */
            if (vplanes > 8) pix256[c] = number(rgb); else if (vplanes > 2) pix256[c] = (u32)nearest(rgb);
            else { l = light(rgb); pix256[c] = vplanes == 1 ? l < 315 : (u32)(3 - l / 158); }
        }
        return;
    }
    for (k = 0; k < 8; k++) tab[0][k] = tab[1][k] = 0;
    for (c = 0; c < n; c++)
    {
        int a, b; pc_rgb(c, rgb); l = light(rgb);
        if (vplanes > 8) { pix256[c] = number(rgb); continue; }
        if (vplanes == 1) { a = l < 380; b = l < 190; if (TEXT) a = b = l < 250; }       /* 1 is black */
        else if (vplanes == 2 && vfull) a = b = l < 100 ? 3 : l < 300 ? 2 : l < 520 ? 1 : 0;
        else if ((vfull || vown) && vplanes >= 4) a = b = c;
        else a = b = nearest(rgb);
        pair[c][0] = (u8)a; pair[c][1] = (u8)b; pix256[c] = (u32)a;
        for (k = 0; k < vplanes; k++) { if (a >> k & 1) tab[0][k] |= (u16)(1 << c); if (b >> k & 1) tab[1][k] |= (u16)(1 << c); }
    }
    if (vplanes > 8) for (c = 0; c < 256; c++)
    {
        if (vplanes == 16) two[c] = pix256[c >> 4] << 16 | pix256[c & 15]; else { two[2 * c] = pix256[c >> 4]; two[2 * c + 1] = pix256[c & 15]; }
    }
    simple = vplanes == 4 && tab[0][0] == 0xaaaa && tab[0][1] == 0xcccc && tab[0][2] == 0xf0f0 && tab[0][3] == 0xff00;
}

/* ---- a line of planes ---- */
void plane_line(const u32 *s, u8 *d, int n);    /* hw.s: colour is colour, for 4 planes. n: words */
void plane_get(const u32 *s, u32 *p);           /* hw.s: 32 pixels, 4 planes to 4 longs */
static void planes_to(const u32 *s, u8 *d, int y, int w)
{
    u32 p[4], lo[16], hi[4], q, v[2]; int x, k, i, h, m; u16 t, *o; int same = 1;
    for (k = 0; k < vplanes; k++) if (tab[0][k] != tab[1][k]) same = 0;
    for (x = 0; x < w; x += 32)
    {
        plane_get(s, p); s += 4;
        lo[0] = 0; lo[1] = ~(p[0] | p[1]); lo[2] = p[0] & ~p[1]; lo[4] = p[1] & ~p[0]; lo[8] = p[0] & p[1];
        lo[3] = ~p[1]; lo[5] = ~p[0]; lo[6] = p[0] ^ p[1]; lo[7] = ~lo[8]; lo[9] = ~lo[6]; lo[10] = p[0]; lo[11] = ~lo[4]; lo[12] = p[1]; lo[13] = ~lo[2]; lo[14] = p[0] | p[1]; lo[15] = 0xffffffffUL;
        hi[0] = ~(p[2] | p[3]); hi[1] = p[2] & ~p[3]; hi[2] = p[3] & ~p[2]; hi[3] = p[2] & p[3];
        o = (u16 *)d;
        for (k = 0; k < vplanes; k++)
        {
            for (i = 0; i < (same ? 1 : 2); i++)
            {
                t = tab[i ^ (same ? 0 : y & 1)][k]; q = 0;
                for (h = 0; h < 4; h++, t >>= 4) { m = t & 15; if (m) q |= hi[h] & lo[m]; }
                v[i] = q;
            }
            q = same ? v[0] : (v[0] & 0xaaaaaaaaUL) | (v[1] & 0x55555555UL);
            o[k] = (u16)(q >> 16); o[k + vplanes] = (u16)q;
        }
        d += vplanes * 4;
    }
}
/* a line of two colours, 0 and c */
static void bits_to(const u8 *s, u8 *d, int w, int c)
{
    int x, k; u16 b, *o = (u16 *)d;
    if (vplanes > 8) { deep_bits(s, d, w >> 3, two, vplanes == 32, EIGHT(c), 0, vplanes); return; }
    for (x = 0; x < w; x += 16)
    {
        b = (u16)(s[0] << 8 | s[1]); s += 2;
        for (k = 0; k < vplanes; k++) { int on = tab[0][k] >> c & 1, off = tab[0][k] & 1; *o++ = on ? off ? 0xffff : b : off ? (u16)~b : 0; }
    }
}
/* a line of pixels that are numbers. y: for patterns */
static void bytes_to(const u8 *s, u8 *d, int w, int y)
{
    int x, i, k, numbers = BYTES || DEEP; u16 *o = (u16 *)d;
    if (vplanes == 16) { for (x = 0; x < w; x++) *o++ = (u16)pix256[*s++]; return; }
    if (vplanes == 32) { u32 *l = (u32 *)d; for (x = 0; x < w; x++) *l++ = pix256[*s++]; return; }
    for (x = 0; x < w; x += 16)
    {
        u16 q[8]; for (k = 0; k < vplanes; k++) q[k] = 0;
        for (i = 0; i < 16; i++)
        {
            int c = *s++, v = numbers ? (int)pix256[c] : pair[c & 15][(i ^ y) & 1];
            for (k = 0; v; k++, v >>= 1) if (v & 1) q[k] |= (u16)(0x8000U >> i);
        }
        for (k = 0; k < vplanes; k++) *o++ = q[k];
    }
}
/* a line of pixels that are colours, 15, 16 or 32 bits with the low byte first. On a screen with fewer colours each of these is one of
   6 x 6 x 6, and a pattern makes up for the rest */
static void deep_to(const u8 *s, u8 *d, int w, int y, int bits)
{
    static const u8 order[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    static u8 few[1280];
    const u8 *o = order[y & 3];
    int x, r, g, b;
    if (vplanes == 32)
    {
        u32 *l = (u32 *)d;
        if (bits == 32)
        {
            for (x = 0; x < w; x++, s += 4)
            {
                *l++ = (u32)s[2] << 16 | (u32)s[1] << 8 | s[0];
            }
            return;
        }
        for (x = 0; x < w; x++, s += 2)
        {
            u16 v = (u16)(s[1] << 8 | s[0]);
            if (bits == 15)
            {
                v = (u16)((v & 0x7fe0) << 1 | (v & 31));
            }
            r = v >> 11;
            g = v >> 5 & 63;
            b = v & 31;
            *l++ = (u32)(r << 3 | r >> 2) << 16 | (u32)(g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
        }
        return;
    }
    if (vplanes == 16)
    {
        u16 *q = (u16 *)d;
        for (x = 0; x < w; x++)
        {
            if (bits == 32)
            {
                *q++ = (u16)((s[2] & 0xf8) << 8 | (s[1] & 0xf8) << 3 | s[0] >> 3);
                s += 4;
                continue;
            }
            *q = (u16)(s[1] << 8 | s[0]);
            *q = bits == 15 ? (u16)((*q & 0x7fe0) << 1 | (*q & 31)) : (u16)(*q & 0xffdf);
            q++;
            s += 2;
        }
        return;
    }
    for (x = 0; x < w; x++)
    {
        int t = o[x & 3] * 16 + 8;                      /* 8 to 248: how much is rounded up */
        if (bits == 32)
        {
            r = s[2];
            g = s[1];
            b = s[0];
            s += 4;
        }
        else
        {
            u16 v = (u16)(s[1] << 8 | s[0]);
            if (bits == 15)
            {
                v = (u16)((v & 0x7fe0) << 1 | (v & 31));
            }
            r = v >> 8 & 0xf8;
            g = v >> 3 & 0xfc;
            b = v << 3 & 0xf8;
            s += 2;
        }
        r = (r * 5 + t) >> 8;
        g = (g * 5 + t) >> 8;
        b = (b * 5 + t) >> 8;
        few[x] = (u8)(r * 36 + g * 6 + b);
    }
    bytes_to(few, d, w, y);
}
static void mark(int y, int n) { while (n-- > 0 && y < (int)sizeof row) row[y++] = 1; }

/* ---- text ---- */
/* hw.s: a byte in each of h lines of a plane. how: 0 none, 1 the letter, 2 all but the letter, 3 all */
void cell_plane(u8 *d, const u8 *g, long line, int h, int how);
static void letter(int x, int y, int c, int a, int inv, int cur)
{
    const u8 *g = cell_h == 8 ? font8[c & 255] : font16[c & 255]; int fg = a & 15, bg = a >> 4 & 7, l, k, i; u8 *d = vbuf + (long)y * cell_h * vline;
    if (inv) { i = fg; fg = bg; bg = i; }
    if (cur)                                            /* a line under it, in the letter's colour */
    {
        static u8 g2[16]; for (l = 0; l < cell_h; l++) g2[l] = l >= cell_h - 2 ? 255 : g[l];
        g = g2;
    }
    if (vplanes > 8) { deep_bits(g, d + (long)x * vplanes, cell_h, two, vplanes == 32, EIGHT(fg), EIGHT(bg), vline); return; }
    if (fg != bg && pair[fg][0] == pair[bg][0] && vplanes < 4)          /* few colours: it must be possible to read it */
    {
        fg = 15; if (pair[15][0] == pair[bg][0]) fg = 0;
    }
    d += (long)(x >> 1) * vplanes * 2 + (x & 1);
    for (k = 0; k < vplanes; k++, d += 2) cell_plane(d, g, vline, cell_h, (tab[0][k] >> fg & 1) | (tab[0][k] >> bg & 1) << 1);
}
static void text(int cursor)
{
    int cols = pw >> 3, rows = 25, x, y, at = -1, mxc = -1, px, py; const u8 *s = ram + (vmode == 7 ? 0xb0000L : 0xb8000L); u16 *m = (u16 *)shadow, v; long i; u8 *b = ram + 0x400;
    s += (long)vstart * 2;
    if (cursor && !(b[0x61] & 0x20)) { at = b[0x51] * cols + b[0x50]; if (at >= cols * rows) at = -1; }
    if (vfull && pc_pointer(&px, &py)) { mxc = (py >> 3) * cols + (px >> (cols == 40 ? 4 : 3)); if (mxc >= cols * rows) mxc = -1; }
    if (at != cur_old) { if (cur_old >= 0) m[cur_old & 2047] ^= 0xffff; if (at >= 0) m[at] ^= 0xffff; cur_old = at; }
    { static int old = -1; if (mxc != old) { if (old >= 0) m[old] ^= 0xffff; if (mxc >= 0) m[mxc] ^= 0xffff; old = mxc; } }
    for (y = 0, i = 0; y < rows; y++) for (x = 0; x < cols; x++, i++, s += 2)
    {
        v = *(u16 *)s;
        if (v != m[i] || fresh) { m[i] = v; letter(x, y, s[0], s[1], i == mxc, i == at); row[y * cell_h] = 2; }
    }
    for (y = 0; y < rows; y++) if (row[y * cell_h] == 2) mark(y * cell_h, cell_h);
}

/* ---- all of it ---- */
static int differs(const u32 *a, const u32 *b, int n) { while (n--) if (*a++ != *b++) return 1; return 0; }
void view_draw(int cursor)
{
    int y, i, w8 = pw >> 3; u8 *d; static u8 num[640];
    if (vdirty || odd_start != vstart) { vdirty = 0; odd_start = vstart; view_colours(); view_all(); }
    memset(row, 0, sizeof row); nbands = 0;
    if (TEXT) text(cursor);
    else if (vplanar)
    {
        u8 *f = row;
        for (y = 0; y < ph; y++)                        /* which lines: 256 bytes are three or six of them */
        {
            u16 a = (u16)(vstart + y * w8), e = (u16)(a + w8 - 1); if (v_dirty[a >> 8] | v_dirty[e >> 8]) f[y] = 1;
        }
        memset(v_dirty, 0, 256);
        for (y = 0, d = vbuf; y < ph; y++, d += vline) if (row[y])
        {
            u16 a = (u16)(vstart + y * w8); u32 *s = (u32 *)(vplane + ((long)a << 2));
            u32 *m = (u32 *)(shadow + ((long)a << 2));
            if ((long)a + w8 > 65536L || (!fresh && !differs(s, m, w8))) { row[y] = 0; continue; }     /* written to, but not changed */
            memcpy(m, s, (long)w8 << 2);
            if (simple) plane_line(s, d, pw >> 4);
            else if (vplanes <= 8) planes_to(s, d, y, pw);
            else deep_line(s, d, w8, two, vplanes == 32);
        }
    }
    else if (vmode >= VESA_MODE)
    {
        static u8 piece[5120], now[128];
        u32 o = 0;
        int bits = vesa_bits(), n = pw * (bits == 32 ? 4 : bits > 8 ? 2 : 1);
        if (!vesa_seen(now, fresh))
        {
            return;
        }
        for (y = 0, d = vbuf; y < ph; y++, d += vline, o += n)
        {
            const u8 *s;
            if (!(now[o >> 16] | now[(o + n - 1) >> 16]))
            {
                continue;
            }
            s = vesa_line(o, n, piece);
            if (fresh || differs((const u32 *)s, (const u32 *)(shadow + o), n >> 2))
            {
                memcpy(shadow + o, s, n);
                if (bits > 8)
                {
                    deep_to(s, d, pw, y, bits);
                }
                else
                {
                    bytes_to(s, d, pw, y);
                }
                row[y] = 1;
            }
        }
    }
    else
    {
        int n = vmode == 0x13 ? 320 : 80; u8 *base = ram + (vmode > 7 ? 0xa0000L : 0xb8000L), *s, *m;
        for (y = 0, d = vbuf; y < ph; y++, d += vline)
        {
            long o = vmode > 7 ? (long)y * n : (y & 1) * 0x2000L + (y >> 1) * 80L;
            if (vmode > 7 && vstart) o += vmode == 0x13 ? vstart * 4L : vstart;
            s = base + (o & 0xffff); m = shadow + (o & 0xffff);
            if (!fresh && !differs((u32 *)s, (u32 *)m, n >> 2)) continue;
            memcpy(m, s, n); row[y] = 1;
            if (vmode == 0x13) bytes_to(s, d, 320, y); else if (vmode == 0x11 || vmode == 6) bits_to(s, d, 640, 15);
            else { static const u8 four[2][4] = { { 0, 11, 13, 15 }, { 0, 10, 12, 14 } }; u8 *q = num; for (i = 0; i < 80; i++) { int b = s[i]; *q++ = four[0][b >> 6]; *q++ = four[0][b >> 4 & 3]; *q++ = four[0][b >> 2 & 3]; *q++ = four[0][b & 3]; } bytes_to(num, d, 320, y); }
        }
    }
    fresh = 0;
    for (y = 0; y < ph; y++) if (row[y])                /* pieces with less than 8 lines between them are one */
    {
        if (nbands && (y - band[nbands - 1][1] < 8 || nbands == 24)) band[nbands - 1][1] = (short)y; else { band[nbands][0] = band[nbands][1] = (short)y; nbands++; }
    }
}
