/* Doze: the chips that an operating system wants to see, for the whole 386: two 8259, the 8254, the 8042 with a PS/2 mouse, the clock, DMA registers, an IDE disk.
   DOS and the DPMI host get along with the simple ones in pc.c.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "pm.h"
#include "sys.h"
#include <string.h>

/* ---- time, in units of 1193182 Hz ---- */
static u32 now, ran, last_u = 65536UL, last_n = 20000, seen;
static u32 time_is(void)         /* between two calls of hw_time, instructions are the clock */
{
    u32 t = last_n ? ran >= last_n ? last_u - 1 : last_u > 65535UL ? ran * (last_u >> 8) / last_n << 8 : ran * last_u / last_n : 0;
    if (t >= last_u) t = last_u - 1;
    return t + now;
}
u32 hw_now(void)                /* for a program that looks: it is never the same twice */
{
    u32 t = time_is(); if ((s32)(t - seen) <= 0) t = seen + 1;
    seen = t; return t;
}
static void poll(void);
void hw_ran(int n) { ran += (u32)n; poll(); if (snd_kind) pcis_time(); else snd_time(); }
void hw_time(u32 u)
{
    /* a PC that is slower than 1 MIPS gets a slower clock too: an operating system would do nothing else than count its ticks */
    if (!halted && ran < 1000000UL && u > ran + (ran >> 2)) u = ran + (ran >> 2);
    if (!u) return;
    now += u; if ((s32)(seen - now) > 0) seen = now; if (ran > 100) { last_u = u; last_n = ran; }
    ran = 0; poll(); if (snd_kind) pcis_time(); else snd_time();
}

/* ---- the interrupt controllers ---- */
static struct { u8 irr, imr, isr, base, step, icw4, isrd, smm, autoe; } pic[2];
u8 hw_poke = 1;                 /* something has changed: ask hw_int. No use asking when it is 0 */
void hw_raise(int n) { hw_poke = 1; if (n < 8) pic[0].irr |= (u8)(1 << n); else pic[1].irr |= (u8)(1 << (n - 8)); }
static void lower(int n) { hw_poke = 1; if (n < 8) pic[0].irr &= (u8)~(1 << n); else pic[1].irr &= (u8)~(1 << (n - 8)); }
static int first(int k)         /* the line that may interrupt now, or -1 */
{
    int i, w = pic[k].irr & ~pic[k].imr, busy = pic[k].isr; if (pic[k].smm) busy &= ~pic[k].imr;
    for (i = 0; i < 8; i++) { if (busy >> i & 1 && !pic[k].smm && !(k == 0 && i == 2 && pic[1].isr && w >> 2 & 1)) return -1; if (w >> i & 1 && !(busy >> i & 1 && pic[k].smm)) return i; }
    return -1;
}
static void cascade(void) { if (first(1) >= 0) pic[0].irr |= 4; else pic[0].irr &= ~4; }
int hw_ready(void) { if (!hw_poke) return 0; cascade(); return first(0) >= 0; }
int hw_int(void)                /* the number of the interrupt, or -1 */
{
    int i, j;
    cascade(); i = first(0); if (i < 0) { hw_poke = 0; return -1; }
    if (i != 2) pic[0].irr &= (u8)~(1 << i);
    if (!pic[0].autoe) pic[0].isr |= (u8)(1 << i);
    if (i != 2) return pic[0].base + i;
    j = first(1); if (j < 0) return pic[1].base + 7;
    pic[1].irr &= (u8)~(1 << j); if (!pic[1].autoe) pic[1].isr |= (u8)(1 << j); cascade(); return pic[1].base + j;
}
static void pic_out(int k, int a, int v)
{
    int i; hw_poke = 1;
    if (!a && v & 0x10) { pic[k].step = 1; pic[k].icw4 = (u8)(v & 1); pic[k].imr = pic[k].isr = pic[k].irr = 0; pic[k].smm = pic[k].isrd = pic[k].autoe = 0; return; }
    if (a)
    {
        switch (pic[k].step)
        {
        case 1: pic[k].base = (u8)(v & 0xf8); pic[k].step = 2; return;
        case 2: pic[k].step = pic[k].icw4 ? 3 : 0; return;
        case 3: pic[k].autoe = (u8)(v >> 1 & 1); pic[k].step = 0; return;
        }
        pic[k].imr = (u8)v; return;
    }
    if (v & 8) { if (v & 2) pic[k].isrd = (u8)(v & 1); if (v & 0x40) pic[k].smm = (u8)(v >> 5 & 1); return; }
    if (!(v & 0x20)) return;
    if (v & 0x40) pic[k].isr &= (u8)~(1 << (v & 7)); else for (i = 0; i < 8; i++) if (pic[k].isr >> i & 1) { pic[k].isr &= (u8)~(1 << i); break; }
}

/* ---- the timer ---- */
static struct { u32 n, start, count; u16 latch; u8 mode, rw, flip, wflip, held, low, done, gate; } pit[3];
static u32 pit_count(int c)
{
    u32 e = hw_now() - pit[c].start, n = pit[c].n; int m = pit[c].mode;
    if (m == 2) return n - e % n; if (m == 3) return n - e * 2 % n;
    return e > n ? (n - e) & 0xffff : n - e;
}
static int pit_line(int c)      /* its output */
{
    u32 e = hw_now() - pit[c].start, n = pit[c].n;
    switch (pit[c].mode) { case 2: return e % n != n - 1; case 3: return e % n < n / 2; default: return e >= n; }
}
static void poll(void)
{
    u32 e, k, n = pit[0].n; if (!n) return;
    e = time_is() - pit[0].start; if ((s32)e < 0) return;       /* somebody has looked often, and was told a later time */
    if (pit[0].mode == 2 || pit[0].mode == 3) { k = e / n; if (k > 64) pit[0].start += (k - 64) * n; if (k && !(pic[0].irr & 1)) { pit[0].start += n; hw_raise(0); } }        /* late ones come one after another */
    else if (e >= n && !pit[0].done) { pit[0].done = 1; hw_raise(0); }
}
static void pit_set(int c, u32 n) { pit[c].n = n ? n : 65536UL; pit[c].start = hw_now(); pit[c].done = 0; }
static void pit_out(int p, int v)
{
    int c = p & 3, r;
    if (c < 3)
    {
        r = pit[c].rw;
        if (r == 3) { if (!pit[c].wflip) { pit[c].low = (u8)v; pit[c].wflip = 1; } else { pit[c].wflip = 0; pit_set(c, (u32)(v << 8 | pit[c].low)); } } else pit_set(c, r == 2 ? (u32)v << 8 : (u32)v);
        return;
    }
    c = v >> 6; if (c == 3) { for (c = 0; c < 3; c++) if (v >> (c + 1) & 1) { if (!(v & 0x20) && !pit[c].held) { pit[c].latch = (u16)pit_count(c); pit[c].held = 1; pit[c].flip = 0; } } return; }
    r = v >> 4 & 3; if (!r) { if (!pit[c].held) { pit[c].latch = (u16)pit_count(c); pit[c].held = 1; pit[c].flip = 0; } return; }
    pit[c].rw = (u8)r; pit[c].mode = (u8)((v >> 1 & 7) > 5 ? (v >> 1 & 3) : v >> 1 & 7); pit[c].flip = pit[c].wflip = pit[c].held = 0; pit[c].done = 1;
}
static int pit_in(int c)
{
    int v, r = pit[c].rw; if (!pit[c].n) pit[c].n = 65536UL;
    v = pit[c].held ? pit[c].latch : (int)(pit_count(c) & 0xffff);
    if (r == 1 || (r == 3 && !pit[c].flip)) { if (r == 3) { pit[c].flip = 1; if (!pit[c].held) { pit[c].latch = (u16)v; pit[c].held = 1; } } else pit[c].held = 0; return v & 255; }
    pit[c].flip = pit[c].held = 0; return v >> 8 & 255;
}
long hw_speaker(void) { return (port61 & 3) == 3 && pit[2].n ? (long)pit[2].n : 0; }

/* ---- the 8042: keyboard, mouse, A20 and reset ---- */
static u16 q[128]; static u8 qh, qt, ob, ofull, oaux, cbyte, want8042, kwant, mwant, aux_on, aux_rate, aux_scale, aux_res; u8 hw_ascii;    /* q: bit 8 the mouse, 9-15 a character */
static void give8042(int v) { int n = (qh + 1) & 127; if (n != qt) { q[qh] = (u16)v; qh = (u8)n; } }
static void pump(void)          /* the next byte into the buffer */
{
    int v; if (ofull || qh == qt) return;
    v = q[qt]; if (v & 0x100 ? cbyte & 0x20 : cbyte & 0x10) return;
    qt = (qt + 1) & 127; ob = (u8)v; oaux = (u8)(v >> 8 & 1); hw_ascii = (u8)(v >> 9); ofull = 1;
    if (oaux ? cbyte & 2 : cbyte & 1) hw_raise(oaux ? 12 : 1);
}
void hw_key(int scan, int ascii) { if (((qh - qt) & 127) < 100) give8042((scan & 255) | (ascii & 127) << 9); pump(); }
void hw_aux(int on) { aux_on = (u8)on; if (on) { cbyte |= 2; cbyte &= ~0x20; } }     /* the BIOS does it */
int hw_mouse(int dx, int dy, int b)             /* 1: a driver of its own has the mouse */
{
    if (!aux_on) return 0;
    if (((qh - qt) & 127) > 90) return 1;
    if (dx > 255) dx = 255; if (dx < -255) dx = -255; if (dy > 255) dy = 255; if (dy < -255) dy = -255; dy = -dy;
    give8042(0x100 | 8 | (b & 7) | (dx < 0 ? 16 : 0) | (dy < 0 ? 32 : 0)); give8042(0x100 | (dx & 255)); give8042(0x100 | (dy & 255)); pump(); return 1;
}
#define AUX(v) give8042(0x100 | (v))
static void to_mouse(int v)
{
    if (mwant) { if (mwant == 0xf3) aux_rate = (u8)v; else aux_res = (u8)v; mwant = 0; AUX(0xfa); return; }
    AUX(0xfa);
    switch (v)
    {
    case 0xff: AUX(0xaa); AUX(0); aux_on = 0; aux_rate = 100; aux_res = 2; aux_scale = 0; break;
    case 0xf6: case 0xf5: aux_on = 0; break; case 0xf4: aux_on = 1; break; case 0xf2: AUX(0); break; case 0xf3: case 0xe8: mwant = (u8)v; break;
    case 0xe6: aux_scale = 0; break; case 0xe7: aux_scale = 1; break; case 0xe9: AUX(aux_on << 5 | aux_scale << 4); AUX(aux_res); AUX(aux_rate); break; case 0xeb: AUX(8); AUX(0); AUX(0); break;
    }
}
static void to_keyboard(int v)
{
    if (kwant) { kwant = 0; give8042(0xfa); return; }
    if (v == 0xee) { give8042(0xee); return; }
    give8042(0xfa);
    switch (v) { case 0xff: give8042(0xaa); break; case 0xf2: give8042(0xab); give8042(cbyte & 0x40 ? 0x41 : 0x83); break; case 0xed: case 0xf3: case 0xf0: kwant = (u8)v; break; }
}
static void out60(int v)
{
    int w = want8042; want8042 = 0;
    switch (w)
    {
    case 0x60: cbyte = (u8)v; break; case 0xd1: a20 = (u8)(v >> 1 & 1); if (!(v & 1)) sys_again = 2; break;
    case 0xd2: give8042(v); break; case 0xd3: AUX(v); break; case 0xd4: to_mouse(v); break;
    default: cbyte &= ~0x10; to_keyboard(v);
    }
    pump();
}
static void now8042(int v) { ob = (u8)v; oaux = 0; ofull = 1; }         /* the controller's own answers go first */
static void out64(int v)
{
    want8042 = 0;
    switch (v)
    {
    case 0x20: now8042(cbyte); break; case 0xa7: cbyte |= 0x20; break; case 0xa8: cbyte &= ~0x20; break; case 0xa9: case 0xab: now8042(0); break; case 0xaa: now8042(0x55); break;
    case 0xad: cbyte |= 0x10; break; case 0xae: cbyte &= ~0x10; break; case 0xc0: now8042(0x80); break; case 0xd0: now8042(0xcd | a20 << 1); break;
    case 0x60: case 0xd1: case 0xd2: case 0xd3: case 0xd4: want8042 = (u8)v; break;
    case 0xdd: a20 = 0; break; case 0xdf: a20 = 1; break; default: if (v >= 0xf0 && !(v & 1)) sys_again = 2;
    }
    pump();
}
static int in60(void) { int v = ob; if (ofull) { ofull = 0; lower(oaux ? 12 : 1); pump(); } return v; }

/* ---- the IDE disks ---- */
static struct { u8 feat, count, sec, cl, ch, dh, status, err, ctl, wr, multi; u16 pos, len; int left; u32 lba; u8 buf[512]; } ide;
static int ide_d(void) { return ide.dh & 16 ? 0x81 : 0x80; }
static void idew(int i, int v) { ide.buf[i * 2] = (u8)v; ide.buf[i * 2 + 1] = (u8)(v >> 8); }
static void ides(int i, int n, const char *s) { int k, e = 0; for (k = 0; k < n; k++) { int c = e || !s[k] ? (e = 1, ' ') : s[k]; ide.buf[i * 2 + (k ^ 1)] = (u8)c; } }
static void ide_done(int err) { ide.err = (u8)err; ide.status = (u8)(0x50 | (err ? 1 : 0)); ide.pos = ide.len = 0; ide.left = 0; if (!(ide.ctl & 2)) hw_raise(14); }
static void ide_get(void)       /* the next sector for the program */
{
    if (dsk_io(ide_d(), 0, ide.lba, 1, ide.buf)) { ide_done(0x10); return; }
    ide.pos = 0; ide.len = 512; ide.status = 0x58; if (!(ide.ctl & 2)) hw_raise(14);
}
static void ide_next(void)
{
    u32 c; ide.lba++; ide.left--;
    if (ide.dh & 0x40) { ide.sec = (u8)ide.lba; ide.cl = (u8)(ide.lba >> 8); ide.ch = (u8)(ide.lba >> 16); ide.dh = (u8)((ide.dh & 0xf0) | (ide.lba >> 24 & 15)); }
    else { ide.sec = (u8)(ide.lba % 63 + 1); c = ide.lba / 63; ide.dh = (u8)((ide.dh & 0xf0) | (c & 15)); c >>= 4; ide.cl = (u8)c; ide.ch = (u8)(c >> 8); }
}
static void ide_cmd(int v)
{
    u32 n = dsk_size(ide_d()), c; int i;
    if (!n) return;
    ide.err = 0; ide.wr = 0;
    ide.lba = ide.dh & 0x40 ? (u32)ide.sec | (u32)ide.cl << 8 | (u32)ide.ch << 16 | (u32)(ide.dh & 15) << 24 : (((u32)ide.cl | (u32)ide.ch << 8) * 16 + (ide.dh & 15)) * 63 + ide.sec - 1;
    ide.left = ide.count ? ide.count : 256;
    switch (v)
    {
    case 0xec:
        memset(ide.buf, 0, 512); c = n / 1008; if (c > 16383) c = 16383; idew(0, 0x0040); idew(1, (int)c); idew(3, 16); idew(4, 63 * 512); idew(5, 512); idew(6, 63); ides(10, 20, "1"); idew(20, 1); idew(21, 16); ides(23, 8, "1.0"); ides(27, 40, "DOZE DISK");
        idew(47, 1); idew(49, 0x0200); idew(51, 0x200); idew(53, 1); idew(54, (int)c); idew(55, 16); idew(56, 63); c *= 1008; idew(57, (int)(c & 0xffff)); idew(58, (int)(c >> 16)); idew(60, (int)(n & 0xffff)); idew(61, (int)(n >> 16));
        ide.left = 0; ide.pos = 0; ide.len = 512; ide.status = 0x58; if (!(ide.ctl & 2)) hw_raise(14); return;
    case 0x20: case 0x21: case 0xc4: if (ide.lba + ide.left > n) { ide_done(0x10); return; } ide_get(); return;
    case 0x30: case 0x31: case 0xc5: if (ide.lba + ide.left > n) { ide_done(0x10); return; } ide.wr = 1; ide.pos = 0; ide.len = 512; ide.status = 0x58; return;
    case 0x40: case 0x41: case 0x91: case 0xc6: case 0xe0: case 0xe1: case 0xe2: case 0xe3: case 0xef: ide_done(0); return; case 0xe5: ide.count = 255; ide_done(0); return;
    case 0x90: ide.err = 1; ide.status = 0x50; hw_raise(14); return;
    }
    i = v >> 4; if (i == 1 || i == 7) { ide_done(0); return; }
    ide_done(4);
}
static u32 ide_data_in(int z) { u32 v = 0; int i; for (i = 0; i < 1 << z; i++) if (ide.pos < ide.len) v |= (u32)ide.buf[ide.pos++] << (8 * i); if (ide.len && ide.pos >= ide.len && !ide.wr) { ide.len = 0; ide.status = 0x50; if (ide.left) { ide_next(); if (ide.left) ide_get(); } } return v; }
static void ide_data_out(u32 v, int z)
{
    int i; for (i = 0; i < 1 << z; i++) if (ide.wr && ide.pos < 512) ide.buf[ide.pos++] = (u8)(v >> (8 * i));
    if (ide.wr && ide.pos >= 512) { if (dsk_io(ide_d(), 1, ide.lba, 1, ide.buf)) { ide_done(0x10); return; } ide_next(); ide.pos = 0; if (!ide.left) { ide.wr = 0; ide_done(0); } else { ide.status = 0x58; if (!(ide.ctl & 2)) hw_raise(14); } }
}

/* ---- the clock's memory, DMA ---- */
static u8 creg, cm[128];
static int bcd(int v) { return v / 10 << 4 | v % 10; }
static int cmos_in(void)
{
    int t[6], b = !(cm[11] & 4);
    if (creg < 10 || creg == 0x32) clock_now(t);
#define NUM(v) (b ? bcd(v) : (v))
    switch (creg)
    {
    case 0: return NUM(t[5]); case 2: return NUM(t[4]); case 4: return NUM(t[3]); case 7: return NUM(t[2]); case 8: return NUM(t[1]); case 9: return NUM(t[0] % 100); case 0x32: return bcd(t[0] / 100);
    case 6: { static const u8 o[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 }; int y = t[0] - (t[1] < 3); return (y + y / 4 - y / 100 + y / 400 + o[t[1] - 1] + t[2]) % 7 + 1; }
    case 10: return cm[10] & 0x7f; case 12: return 0; case 13: return 0x80;
    }
    return cm[creg];
}
void hw_reset(void)
{
    int i; u32 k = (ramsize - vesa_frame - 0x100000UL) >> 10, h; u16 sum = 0;
    snd_reset(); pcis_reset(); memset(pic, 0, sizeof pic); pic[0].base = 8; pic[1].base = 0x70; pic[0].imr = 0; pic[1].imr = 0;
    hw_poke = 1; memset(pit, 0, sizeof pit); pit[0].n = 65536UL; pit[0].mode = 3; pit[0].rw = 3; pit[1].n = 18; pit[1].mode = 2; pit[1].rw = 1; pit[2].n = 65536UL; pit[2].mode = 3; pit[2].rw = 3; pit[0].start = hw_now();
    qh = qt = ofull = want8042 = kwant = mwant = aux_on = 0; cbyte = 0x47; aux_rate = 100; aux_res = 2; memset(&ide, 0, sizeof ide); ide.status = 0x50; ide.sec = ide.count = 1;
    if (cm[13] == 0) memset(cm, 0, sizeof cm);
    cm[10] = 0x26; cm[11] = 2; cm[13] = 0x80; cm[0x10] = (u8)(dsk_size(0) ? 0x40 : 0); if (dsk_size(1)) cm[0x10] |= 4; cm[0x12] = (u8)((dsk_size(0x80) ? 0xf0 : 0) | (dsk_size(0x81) ? 15 : 0)); cm[0x14] = (u8)(0x26 | (dsk_size(0) ? 1 : 0)); cm[0x15] = (u8)conv_kb; cm[0x16] = (u8)(conv_kb >> 8);
    h = k > 0xffff ? 0xffff : k; cm[0x17] = cm[0x30] = (u8)h; cm[0x18] = cm[0x31] = (u8)(h >> 8); h = k > 15360 ? (k - 15360) >> 6 : 0; cm[0x34] = (u8)h; cm[0x35] = (u8)(h >> 8); cm[0x19] = cm[0x1a] = 47; cm[0x32] = 0x20;
    for (i = 0x10; i < 0x2e; i++) sum += cm[i]; cm[0x2e] = (u8)(sum >> 8); cm[0x2f] = (u8)sum;
}
int hw_shutdown(void) { int v = cm[15]; cm[15] = 0; return v == 5 || v == 9 || v == 10; }       /* a reset that only leaves protected mode, as a 286 has to */

/* ---- ports. hw_in: -1: not here ---- */
int hw_in(int p)
{
    int k;
    switch (p)
    {
    case 0x20: case 0xa0: k = p >> 7; return pic[k].isrd ? pic[k].isr : pic[k].irr; case 0x21: return pic[0].imr; case 0xa1: return pic[1].imr;
    case 0x40: case 0x41: case 0x42: return pit_in(p & 3); case 0x60: return in60(); case 0x64: pump(); return 0x14 | ofull | (ofull && oaux ? 0x20 : 0);
    case 0x61: port61 ^= 0x10; return (port61 & 0x1f) | (pit_line(2) ? 0x20 : 0);
    case 0x71: return cmos_in(); case 0x92: return a20 ? 2 : 0; case 0x70: return 0xff;
    case 0x1f1: return ide.err; case 0x1f2: return ide.count; case 0x1f3: return ide.sec; case 0x1f4: return ide.cl; case 0x1f5: return ide.ch; case 0x1f6: return ide.dh | 0xa0;
    case 0x1f7: lower(14); return dsk_size(ide_d()) ? ide.status : 0; case 0x3f6: return dsk_size(ide_d()) ? ide.status : 0;
    }
    k = pcis_in(p); if (k >= 0) return k;
    k = dma_in(p); return k >= 0 ? k : snd_kind ? -1 : snd_in(p);
}
int hw_out(int p, int v)
{
    switch (p)
    {
    case 0x20: pic_out(0, 0, v); return 1; case 0x21: pic_out(0, 1, v); return 1; case 0xa0: pic_out(1, 0, v); return 1; case 0xa1: pic_out(1, 1, v); return 1;
    case 0x40: case 0x41: case 0x42: case 0x43: pit_out(p, v); return 1; case 0x60: out60(v); return 1; case 0x64: out64(v); return 1; case 0x61: if (v & 1 && !(port61 & 1)) pit[2].start = hw_now(); port61 = (u8)v; return 1;
    case 0x70: creg = v & 127; return 1; case 0x71: cm[creg] = (u8)v; return 1; case 0x92: a20 = (u8)(v >> 1 & 1); if (v & 1) sys_again = 2; return 1;
    case 0x1f1: ide.feat = (u8)v; return 1; case 0x1f2: ide.count = (u8)v; return 1; case 0x1f3: ide.sec = (u8)v; return 1; case 0x1f4: ide.cl = (u8)v; return 1; case 0x1f5: ide.ch = (u8)v; return 1; case 0x1f6: ide.dh = (u8)v; return 1;
    case 0x1f7: lower(14); ide_cmd(v); return 1; case 0x3f6: if (ide.ctl & 4 && !(v & 4)) { ide.status = 0x50; ide.err = 1; ide.count = ide.sec = 1; ide.cl = ide.ch = ide.dh = 0; ide.wr = 0; ide.len = 0; } ide.ctl = (u8)v; return 1;
    }
    return pcis_out(p, v) || dma_out(p, v) || (!snd_kind && snd_out(p, v));
}
u32 sys_in(int p, int z)
{
    u32 v = 0; int i;
    if (p == 0x1f0) return ide_data_in(z);
    for (i = 0; i < 1 << z; i++) v |= (u32)pc_in(p + i) << (8 * i);
    return v;
}
void sys_out(int p, u32 v, int z)
{
    int i;
    if (p == 0x1f0) { ide_data_out(v, z); return; }
    for (i = 0; i < 1 << z; i++) pc_out(p + i, (int)(v >> (8 * i) & 255));
}
