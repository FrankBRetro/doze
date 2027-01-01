/* Doze: the PC around the processor: its BIOS, disks, keyboard, mouse, timer and interrupt controller. No ROM is needed.
   The interrupts of the BIOS lead to F000, where 0F FF n, an instruction that no 286 has, calls pc_trap.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#ifdef HOST
#include <stdlib.h>
#endif
#include "pm.h"
#include "sys.h"
#include "cores.h"
#include <string.h>
#ifdef HOST
#include <stdio.h>
#endif

CPU cpu;
u8 *ram;
u16 conv_kb = 640;
u8 halted, quit_pc, irqs;
long idles;
static u8 busy_irq, mask_irq;
static u8 kq[64], kh, kt, kport, kasc;          /* bytes from the keyboard on their way */
static u8 pit_mode, pit_flip, pit_flop; static u16 pit_two; static u16 pit_latch, pit_n;
static u8 cmos_reg, cmos[64]; u8 port61, a20;
static long ticks;

#define BDA 0x400L
/* a byte of memory for the BIOS */
#define M(a) (*(full386 ? sys_bios(a) : ram + (a)))
int rdw(u32 a) { return M(a) | M(a + 1) << 8; }
void wrw(u32 a, int v)
{
    M(a) = (u8)v; M(a + 1) = (u8)(v >> 8);
}

/* ---- the flags that a BIOS call gives back: those that IRET will take from the stack ---- */
static void give(int flag, int on)
{
    u32 a = LIN(sSS, rSP + 4);
    if (on) wrw(a, rdw(a) | flag); else wrw(a, rdw(a) & ~flag);
}
void pc_carry(int on) { give(F_C, on); }
int pc_peek(u32 a) { return M(a); }
void pc_poke(u32 a, int v) { M(a) = (u8)v; }
void pc_from(u8 *to, u32 a, int n) { if (!full386) { memcpy(to, ram + a, n); return; } while (n--) *to++ = M(a++); }
void pc_to(u32 a, const u8 *p, int n) { u32 a0 = a; int k = n; if (!full386) memcpy(ram + a, p, n); else while (k--) M(a++) = *p++; ram_changed(a0, n); }
static u8 shared;               /* how many ticks until DOS is looked at again, for the folder */
static void ah(int v) { rAX = (rAX & 255) | (u32)(v & 255) << 8; }
static void al(int v) { rAX = (rAX & 0xff00) | (v & 255); }
void int_to(int n)
{
    static const u8 sh[3] = { 0, 2, 4 }; (void)sh;
    rSP = (rSP - 6) & 0xffff;
    wrw(LIN(sSS, rSP + 4), cpu.fl); wrw(LIN(sSS, rSP + 2), sCS); wrw(LIN(sSS, rSP), cpu.ip);
    cpu.fl &= ~(F_I | F_T); cpu.ip = (u16)rdw((u32)n * 4); sCS = (u16)rdw((u32)n * 4 + 2);
}

/* ---- interrupts from outside ---- */
int pc_int(void)
{
    int w; if (full386) { if (*core_poke && (w = apic_int()) >= 0) return w; return hw_int(); }
    w = irqs & ~busy_irq & ~mask_irq;
    if (!w) return -1;
    if (w & 1) { irqs &= ~1; busy_irq |= 1; return 8; }
    if (busy_irq & 1) return -1;
    if (w & 2) { irqs &= ~2; busy_irq |= 2; return 9; }
    if (busy_irq & 2 || !(w & 48)) return -1;
    if (w & 16) { irqs &= ~16; busy_irq |= 16; return 0x74; }
    irqs &= ~32; busy_irq |= 32; return 13;
}
int pc_ready(void)
{
    int w; if (full386) return *core_poke || hw_ready();
    w = irqs & ~busy_irq & ~mask_irq;
    return (w & 1) || (w & 2 && !(busy_irq & 1)) || (w & 48 && !(busy_irq & 3));
}
/* the Sound Blaster's clock and interrupt */
u32 snd_clock;
u32 snd_now(void) { return full386 ? hw_now() : snd_clock; }
void snd_irq(int line) { if (full386) hw_raise(line); else if (line == 5) irqs |= 32; }
static void eoi(void)
{
    if (busy_irq & 1) busy_irq &= ~1; else if (busy_irq & 2) busy_irq &= ~2; else busy_irq = 0;
    if (kh != kt) irqs |= 2;
}
static int mlook;               /* the mouse was asked for not long ago */
void pc_tick(void) {
    if (shared) shared--; if (full386) { if (mlook) mlook--; ticks++; return; }           /* the time comes with hw_time */ irqs |= 1; ticks++; if (mlook) mlook--; }

/* ---- the keyboard ---- */
void pc_key(int scan)
{
    int n = (kh + 1) & 63; if (full386) { hw_key(scan, 0); return; }
    if (n == kt) return;
    kq[kh] = (u8)scan; kh = (u8)n; if (!(busy_irq & 2)) irqs |= 2;
}
/* a key together with its character, for keyboards that are not American. 0: work it out */
static u8 aq[64];
void pc_type(int scan, int ascii) { if (full386) { hw_key(scan, ascii); return; } aq[kh] = (u8)ascii; pc_key(scan); }
static const char low[90] = "\0\0331234567890-=\010\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
static const char upp[90] = "\0\033!@#$%^&*()_+\010\0QWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
static void stuff(int scan, int c)              /* into the BIOS's buffer */
{
    int h = rdw(BDA + 0x1c), n = h + 2;
    if (n >= rdw(BDA + 0x82)) n = rdw(BDA + 0x80);
    if (n == rdw(BDA + 0x1a)) return;
    wrw(BDA + h, scan << 8 | c); wrw(BDA + 0x1c, n);
}
static u8 e0;
static void key9(int s, int a);
static void int9(void)
{
    int s, a; if (kh == kt) return;
    s = kq[kt]; a = aq[kt]; aq[kt] = 0; kt = (kt + 1) & 63; kport = (u8)s; key9(s, a);
}
static void key9(int s, int a)                  /* a scan code, and its character or 0 */
{
    int c, up, f = M(BDA + 0x17), bit = 0, x = e0; e0 = 0;
    if (s == 0xe0) { e0 = 1; return; }
    up = s & 0x80; s &= 0x7f;
    switch (s)
    {
    case 0x2a: bit = 2; break; case 0x36: bit = 1; break; case 0x1d: bit = 4; break; case 0x38: bit = 8; break;
    }
    if (bit)
    {
        if (x && bit < 4) return;
        if (up) f &= ~bit; else f |= bit;
        M(BDA + 0x17) = (u8)f; if (x && bit == 8) { if (up) M(BDA + 0x96) &= ~8; else M(BDA + 0x96) |= 8; }
        return;
    }
    if (up) return;
    if (s == 0x3a) { M(BDA + 0x17) ^= 0x40; return; }
    if (s == 0x45 && !(f & 4)) { M(BDA + 0x17) ^= 0x20; return; }
    if (s == 0x46 && !(f & 4)) { M(BDA + 0x17) ^= 0x10; return; }
    if ((f & 12) == 12 && s == 0x53) { pc_boot(); return; }
    if (s >= 0x3b && s <= 0x44)                 /* F1-F10 */
    {
        stuff(f & 8 ? s + 0x2d : f & 4 ? s + 0x23 : f & 3 ? s + 0x19 : s, 0); return;
    }
    if (s >= 0x47 && s <= 0x53 && s != 0x4a && s != 0x4e)       /* the number pad and the keys that E0 makes of it */
    {
        static const char num[14] = "789-456+1230.";
        static const u8 ctl[13] = { 0x77, 0x8d, 0x84, 0, 0x73, 0x8f, 0x74, 0, 0x75, 0x91, 0x76, 0x92, 0x93 };
        if (f & 8) { if (x) stuff(s + 0x50, 0); return; }
        if (f & 4) { stuff(ctl[s - 0x47], x ? 0xe0 : 0); return; }
        if (!x && (!(f & 0x20) != !(f & 3))) { stuff(s, num[s - 0x47]); return; }
        stuff(s, x ? 0xe0 : 0); return;
    }
    if (s == 0x4a || s == 0x4e) { stuff(s, s == 0x4a ? '-' : '+'); return; }
    if (s >= 0x57 && s <= 0x58) { stuff(s + 0x2e, 0); return; }
    if (s >= 0x3b) return;
    c = f & 3 ? upp[s] : low[s];
    if (f & 0x40 && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) c ^= 32;
    if (a) c = a;
    if (f & 8)
    {
        if (s >= 2 && s <= 13) stuff(s + 0x76, 0); else stuff(s, 0);
        return;
    }
    if (f & 4)
    {
        if (c >= 'a' && c <= 'z') c -= 96; else if (c >= 'A' && c <= 'Z') c -= 64; else if (c == '[' || c == '\\' || c == ']') c &= 31;
        else if (s == 0x1c) c = 10; else if (s == 0x0e) c = 127; else if (s == 3) c = 0; else if (s == 7) c = 30; else if (s == 12) c = 31; else if (s != 0x39 && s != 1) return;
    }
    if (s == 0x0f && f & 3) { stuff(s, 0); return; }
    stuff(s, c);
}
static void wait_here(void)                     /* the same trap again after the next interrupt */
{
    cpu.ip -= 3; cpu.fl |= F_I; halted = 1;
}
/* sectors to and from memory that may be in pages */
static int disk(int d, int w, u32 lba, int n, u32 a)
{
    static u8 b[512]; int i, e; if (!full386 || !pm) return dsk_io(d, w, lba, n, ram + a);
    while (n--)
    {
        if (w) for (i = 0; i < 512; i++) b[i] = M(a + i);
        e = dsk_io(d, w, lba, 1, b); if (e) return e;
        if (!w) for (i = 0; i < 512; i++) M(a + i) = b[i];
        a += 512; lba++;
    }
    return 0;
}
static void int16(void)
{
    int f = rAH, h, k;
    if (!shared && share[0] && share[0] != '-' && rdw(0x21 * 4 + 2) != 0xf000) { int there = folder_there(); shared = there == 2 ? 9 : 1; if (!there && rdw(0x2f * 4 + 2) != 0xf000) { cpu.ip = 0x368; return; } }        /* DOS runs: first asks it where its data is */
    switch (f)
    {
    case 0: case 0x10:
        h = rdw(BDA + 0x1a);
        if (h == rdw(BDA + 0x1c)) { wait_here(); return; }
        k = rdw(BDA + h); h += 2; if (h >= rdw(BDA + 0x82)) h = rdw(BDA + 0x80);
        wrw(BDA + 0x1a, h); if (f == 0 && (k & 255) == 0xe0) k &= 0xff00;
        rAX = k; idles = 0; break;
    case 1: case 0x11:
        h = rdw(BDA + 0x1a); give(F_Z, h == rdw(BDA + 0x1c));
        if (h == rdw(BDA + 0x1c)) { idles++; break; }
        k = rdw(BDA + h); if (f == 1 && (k & 255) == 0xe0) k &= 0xff00; rAX = k; break;
    case 2: al(M(BDA + 0x17)); break;
    case 0x12: rAX = M(BDA + 0x17) | (M(BDA + 0x17) & 0x0c) << 6; break;
    case 5: stuff((int)rCH, (int)rCL); al(0); break;
    }
}

/* ---- disks ---- */
static int geometry(int d, int *c, int *h, int *s)
{
    u32 n = dsk_size(d);
    if (!n) return 0;
    if (d & 0x80) { *h = 16; *s = 63; *c = (int)(n / (16 * 63)); return 1; }
    *h = 2; *c = 80; *s = n <= 720 ? 9 : n <= 1440 ? 9 : n <= 2400 ? 15 : n <= 2880 ? 18 : 36; if (n <= 720) *c = 40; return 1;
}
static void int13(void)
{
    int f = rAH, d = (int)rDL, c, h, s, n = (int)rAL, e = 0; u32 lba, a;
    static u8 last;
    if (f == 1) { ah(last); give(F_C, last != 0); return; }
    if (!geometry(d, &c, &h, &s)) { e = f == 0 ? 0 : 1; if (f == 0x15) { ah(0); give(F_C, 0); return; } goto out; }
    switch (f)
    {
    case 0: case 0x0d: case 0x0c: case 0x10: case 0x11: case 0x09: break;
    case 2: case 3: case 4:
        lba = (((u32)(rCX >> 8 | (rCX & 0xc0) << 2) * h + rDH) * s) + (rCX & 63) - 1; a = LIN(sES, rBX);
        if (!(rCX & 63) || lba + n > dsk_size(d)) { e = 4; al(0); break; }
        if (f != 4) e = disk(d, f == 3, lba, n, a) ? 4 : 0;
        if (f == 2 && !e && !(full386 && pm)) ram_changed(a, (u32)n * 512);
        break;
    case 8:
        rCX = ((u32)(c - (d & 0x80 ? 2 : 1)) & 255) << 8 | ((u32)(c - (d & 0x80 ? 2 : 1)) >> 2 & 0xc0) | s;
        if (d & 0x80 && c > 1024) rCX = 0xffc0 | s;
        rDX = (u32)(h - 1) << 8 | (d & 0x80 ? (dsk_size(0x81) ? 2 : 1) : (dsk_size(1) ? 2 : 1));
        rBX = d & 0x80 ? 0 : s == 18 ? 4 : s == 9 ? 3 : 2; al(0); break;
    case 0x15:
        lba = dsk_size(d); ah(d & 0x80 ? 3 : 1); if (d & 0x80) { rCX = lba >> 16; rDX = lba & 0xffff; }
        give(F_C, 0); return;
    case 0x16: break;
    case 0x41: if (d & 0x80 && rBX == 0x55aa) { rAX = 0x2100; rBX = 0xaa55; rCX = 1; give(F_C, 0); return; } e = 1; break;
    case 0x42: case 0x43: case 0x44:
        a = LIN(sDS, rSI); n = rdw(a + 2); lba = (u32)rdw(a + 8) | (u32)rdw(a + 10) << 16;
        if (lba + n > dsk_size(d)) { e = 4; break; }
        a = LIN(rdw(a + 6), rdw(a + 4));
        if (f != 0x44) e = disk(d, f == 0x43, lba, n, a) ? 4 : 0;
        if (f == 0x42 && !e && !(full386 && pm)) ram_changed(a, (u32)n * 512);
        break;
    case 0x48:
        a = LIN(sDS, rSI); for (n = 0; n < 26; n++) M(a + n) = 0; wrw(a, 26); wrw(a + 2, 2); wrw(a + 4, c); wrw(a + 8, h); wrw(a + 12, s);
        lba = dsk_size(d); wrw(a + 16, (int)(lba & 0xffff)); wrw(a + 18, (int)(lba >> 16)); wrw(a + 24, 512); break;
    default: e = 1;
    }
out:
    ah(e); last = (u8)e; give(F_C, e != 0);
}

/* ---- the clock ---- */
static int bcd(int v) { return v / 10 << 4 | v % 10; }
static void int1a(void)
{
    int t[6];
    switch (rAH)
    {
    case 0: rCX = rdw(BDA + 0x6e); rDX = rdw(BDA + 0x6c); al(M(BDA + 0x70)); M(BDA + 0x70) = 0; idles++; break;
    case 1: wrw(BDA + 0x6e, (int)rCX); wrw(BDA + 0x6c, (int)rDX); M(BDA + 0x70) = 0; break;
    case 2: clock_now(t); rCX = (u32)bcd(t[3]) << 8 | bcd(t[4]); rDX = (u32)bcd(t[5]) << 8; give(F_C, 0); break;
    case 4: clock_now(t); rCX = (u32)bcd(t[0] / 100) << 8 | bcd(t[0] % 100); rDX = (u32)bcd(t[1]) << 8 | bcd(t[2]); give(F_C, 0); break;
    case 3: case 5: give(F_C, 0); break;
    default: give(F_C, 1);
    }
}
static void set_ticks(void)
{
    int t[6]; u32 n;
    clock_now(t); n = ((u32)t[3] * 3600 + t[4] * 60 + t[5]) * 182 / 10; wrw(BDA + 0x6c, (int)(n & 0xffff)); wrw(BDA + 0x6e, (int)(n >> 16));
}
static void int8(void)
{
    u32 n = ((u32)rdw(BDA + 0x6e) << 16 | rdw(BDA + 0x6c)) + 1;
    if (n >= 0x1800b0) { n = 0; M(BDA + 0x70) = 1; }
    wrw(BDA + 0x6c, (int)(n & 0xffff)); wrw(BDA + 0x6e, (int)(n >> 16));
}

/* ---- the mouse, INT 33 ---- */
static int mx, my, mbut, mshow, mmaxx, mmaxy, mminx, mminy, mdx, mdy, mrx, mry, mpress[3], mrel[3], mpx[3], mpy[3], mlx[3], mly[3];
static u16 mev, mcbmask, mcbseg, mcboff; static int mratx = 8, mraty = 8;
static void mreset(void)
{
    int w, h, p, i;
    vsize(&w, &h, &p); if (w < 640) w = 640; if (h == 400 && vmode < 4) h = 200;
    mminx = mminy = 0; mmaxx = w - 1; mmaxy = h - 1; mx = w / 2; my = h / 2; mshow = -1; mev = 0; mcbmask = 0; mdx = mdy = mrx = mry = 0; mratx = 8; mraty = vmode < 4 || vmode == 7 ? 16 : 8;
    for (i = 0; i < 3; i++) mpress[i] = mrel[i] = mpx[i] = mpy[i] = mlx[i] = mly[i] = 0;
}
void pc_mouse(int dx, int dy, int buttons)
{
    int i, e = 0; if (full386 && (dx || dy || buttons != mbut) && hw_mouse(dx, dy, buttons)) { mbut = buttons; return; }
    if (dx || dy)
    {
        mdx += dx; mdy += dy; mrx += dx * 8; mry += dy * 8;
        mx += mrx / mratx; mrx %= mratx; my += mry / mraty; mry %= mraty; e = 1;
        if (mx < mminx) mx = mminx; if (mx > mmaxx) mx = mmaxx; if (my < mminy) my = mminy; if (my > mmaxy) my = mmaxy;
    }
    for (i = 0; i < 3; i++) if ((buttons ^ mbut) >> i & 1)
    {
        if (buttons >> i & 1) { mpress[i]++; mpx[i] = mx; mpy[i] = my; e |= 2 << (i * 2); }
        else { mrel[i]++; mlx[i] = mx; mly[i] = my; e |= 4 << (i * 2); }
    }
    mbut = buttons; mev |= e; if (mev & mcbmask) { irqs |= 16; if (full386) hw_raise(12); }
}
void pc_mouse_at(int x, int y)                  /* where the PC's pointer is to go, in pixels of its screen */
{
    pc_mouse(0, 0, mbut); if (x != mx || y != my) { mdx += x - mx; mdy += y - my; mx = x; my = y; if (mx < mminx) mx = mminx; if (mx > mmaxx) mx = mmaxx; if (my < mminy) my = mminy; if (my > mmaxy) my = mmaxy; mev |= 1; if (mev & mcbmask) { irqs |= 16; if (full386) hw_raise(12); } }
}
/* the pointer that the mouse driver shows: where, and whether */
int pc_pointer(int *x, int *y) { *x = mx; *y = my; return mshow >= 0; }
/* does a program look at the mouse? */
int pc_mouse_used(void) { return mcbmask != 0 || mlook > 0; }
/* the speaker: the PIT's divider, or 0 if it is silent */
long pc_speaker(void) { if (full386) return hw_speaker(); return (port61 & 3) == 3 ? pit_two ? pit_two : 65536L : 0; }
static void int33(void)
{
    int i, v;
    switch (rAX)
    {
    case 0: case 0x21: mreset(); rAX = 0xffff; rBX = 3; break;
    case 1: mshow++; break; case 2: mshow--; break;
    case 3: mlook = 40; rBX = mbut; rCX = mx; rDX = my; idles++; break;
    case 4: mx = (short)rCX; my = (short)rDX; break;
    case 5: i = (int)rBX & 3; if (i > 2) i = 0; rAX = mbut; rBX = mpress[i]; rCX = mpx[i]; rDX = mpy[i]; mpress[i] = 0; break;
    case 6: i = (int)rBX & 3; if (i > 2) i = 0; rAX = mbut; rBX = mrel[i]; rCX = mlx[i]; rDX = mly[i]; mrel[i] = 0; break;
    case 7: mminx = (short)rCX; mmaxx = (short)rDX; if (mminx > mmaxx) { v = mminx; mminx = mmaxx; mmaxx = v; } if (mx < mminx) mx = mminx; if (mx > mmaxx) mx = mmaxx; break;
    case 8: mminy = (short)rCX; mmaxy = (short)rDX; if (mminy > mmaxy) { v = mminy; mminy = mmaxy; mmaxy = v; } if (my < mminy) my = mminy; if (my > mmaxy) my = mmaxy; break;
    case 0x0b: mlook = 40; rCX = mdx & 0xffff; rDX = mdy & 0xffff; mdx = mdy = 0; idles++; break;
    case 0x0c: mcbmask = (u16)rCX; mcbseg = sES; mcboff = (u16)rDX; mev = 0; break;
    case 0x14: v = mcbmask; i = mcbseg; mcbmask = (u16)rCX; mcbseg = sES; rCX = v; v = mcboff; mcboff = (u16)rDX; rDX = v; sES = (u16)i; break;
    case 0x0f: if (rCX) mratx = (int)rCX; if (rDX) mraty = (int)rDX; break;
    case 0x15: rBX = 16; break; case 0x1b: rBX = mratx; rCX = mraty; rDX = 64; break;
    case 0x24: rBX = 0x0800; rCX = 0x0400; break;
    }
}
/* the mouse's own interrupt: the stub at F000 has saved everything and calls the address that is put into its code */
#define MCALL 0xf0f00L
static void int74(void)
{
    int f = mev & mcbmask;
    if (f && mcbseg) { wrw(MCALL, mcboff); wrw(MCALL + 2, mcbseg); rAX = f; rBX = mbut; rCX = mx; rDX = my; rSI = mdx & 0xffff; rDI = mdy & 0xffff; mev = 0; }
    else { wrw(MCALL, 0xf04); wrw(MCALL + 2, 0xf000); mev = 0; }
}

/* INT 15, AH=C2: a mouse at the PS/2 socket, for those who bring no driver of their own. The packets come with interrupt 12: ps2_isr, at F000:0400,
   puts three bytes together and calls who wants them with four words on the stack. What it needs is at 40:F0 */
static u8 no33;                                 /* for tests: no driver behind INT 33, as on a real PC */
static const u8 ps2_isr[] = { 0x50, 0x53, 0x1e, 0xb8, 0x40, 0x00, 0x8e, 0xd8, 0xe4, 0x60, 0x80, 0x3e, 0xfa, 0x00, 0x00, 0x74, 0x30, 0x8b, 0x1e, 0xf0, 0x00, 0x88, 0x87, 0xf2, 0x00, 0x43, 0x80, 0xfb, 0x03, 0x72, 0x1e, 0x31, 0xdb, 0x89, 0x1e, 0xf0, 0x00, 0x30, 0xe4, 0xa0, 0xf2, 0x00, 0x50, 0xa0, 0xf3, 0x00, 0x50, 0xa0, 0xf4, 0x00, 0x50, 0x53, 0xff, 0x1e, 0xf6, 0x00, 0x83, 0xc4, 0x08, 0xeb, 0x04, 0x89, 0x1e, 0xf0, 0x00, 0xb0, 0x20, 0xe6, 0xa0, 0xe6, 0x20, 0x1f, 0x5b, 0x58, 0xcf };
static void int15c2(void)
{
    int k = rBX >> 8, e = 0;
    switch (rAL)
    {
    case 0: ram[BDA + 0xfa] = (u8)(k & 1); wrw(BDA + 0xf0, 0); hw_aux(k & 1); break;
    case 1: rBX = 0x00aa; ram[BDA + 0xfa] = 0; hw_aux(0); break; case 2: case 3: break; case 4: rBX &= 255; break;
    case 5: e = k == 3 ? 0 : 2; ram[BDA + 0xfa] = 0; break; case 6: if (k == 0) { rBX = ram[BDA + 0xfa] << 5; rCX = 2; rDX = 100; } break;
    case 7: wrw(BDA + 0xf6, rBX); wrw(BDA + 0xf8, sES); wrw(0x74 * 4, 0x400); wrw(0x74 * 4 + 2, 0xf000); break;
    default: e = 1;
    }
    ah(e); give(F_C, e != 0);
}
static void int15(void)
{
    u32 a, b, n;
    switch (rAH)
    {
    case 0x88: rAX = 0; if (full386) { b = (ramsize - vesa_frame - 0x100000UL) >> 10; rAX = b > 0xffff ? 0xffff : b; } give(F_C, 0); break;
    case 0xe8:
        if (!full386 || rAL != 1) { ah(0x86); give(F_C, 1); break; }
        b = (ramsize - vesa_frame - 0x100000UL) >> 10; rAX = rCX = b > 15360 ? 15360 : b; rBX = rDX = b > 15360 ? (b - 15360) >> 6 : 0; give(F_C, 0); break;
    case 0xc2: if (full386) { int15c2(); break; } ah(0x86); give(F_C, 1); break;
    case 0xc0: sES = 0xf000; rBX = 0xe6f5; ah(0); give(F_C, 0); break;
    case 0x24: if (rAL < 2) a20 = (u8)rAL; if (rAL == 2) al(a20); if (rAL == 3) rBX = 3; ah(0); give(F_C, 0); break;
    case 0x86: idles += 10; give(F_C, 0); break;
    case 0x87:
        a = LIN(sES, rSI); b = (u32)rdw(a + 0x1a) | (u32)M(a + 0x1c) << 16; a = (u32)rdw(a + 0x12) | (u32)M(a + 0x14) << 16; n = rCX * 2; if (full386) { b |= (u32)M(LIN(sES, rSI) + 0x1f) << 24; a |= (u32)M(LIN(sES, rSI) + 0x17) << 24; }
        if (a + n > ramsize || b + n > ramsize || a + n < a || b + n < b) { ah(1); give(F_C, 1); break; }
        memmove(ram + b, ram + a, n); ram_changed(b, n); ah(0); give(F_C, 0); break;
    case 0x4f: case 0x90: case 0x91: give(F_C, rAH == 0x4f); if (rAH != 0x4f) ah(0); break;
    default: ah(0x86); give(F_C, 1);
    }
}

/* ---- ports ---- */
static int pit_now(void) { pit_n -= 1193; return pit_n; }       /* nobody measures with it exactly */
int pc_in(int p)
{
    int v, t[6];
    if (p >= 0x3b0 && p < 0x3e0) return vga_in(p);
    if (full386) { v = hw_in(p); return v >= 0 ? v : p == 0x201 ? 0xf0 : p == 0x379 ? 0xdf : 0xff; }
    if ((v = dma_in(p)) >= 0 || (v = snd_in(p)) >= 0) return v;
    switch (p)
    {
    case 0x20: return 0; case 0x21: return mask_irq;
    case 0x40: v = pit_flip ? pit_latch >> 8 : (pit_latch = (u16)pit_now()) & 255; pit_flip ^= 1; return v;
    case 0x60: return kport; case 0x61: port61 ^= 0x10; return port61; case 0x64: return 0x14 | (kh != kt);
    case 0x71:
        clock_now(t);
        switch (cmos_reg)
        {
        case 0: return bcd(t[5]); case 2: return bcd(t[4]); case 4: return bcd(t[3]); case 7: return bcd(t[2]); case 8: return bcd(t[1]); case 9: return bcd(t[0] % 100); case 0x32: return bcd(t[0] / 100);
        case 10: return 0x26; case 11: return 2; case 13: return 0x80; case 15: return 0; case 0x15: return conv_kb & 255; case 0x16: return conv_kb >> 8;
        }
        return cmos[cmos_reg];
    case 0x92: return a20 ? 2 : 0; case 0x201: return 0xf0; case 0x379: return 0xdf;
    }
    return 0xff;
}
void pc_out(int p, int v)
{
#ifdef HOST
    if (p == 0xe9) { fputc(v, stderr); return; }        /* as in Bochs: for a kernel's own tests */
#endif
    if (p >= 0x3b0 && p < 0x3e0) { vga_out(p, v); return; }
    if (full386 && hw_out(p, v)) return;
    if (!full386 && (dma_out(p, v) || snd_out(p, v))) return;
    switch (p)
    {
    case 0x20: if (v & 0x20) eoi(); break; case 0x21: mask_irq = (u8)(v & 0x23); break;
    case 0x42: if (pit_flop) pit_two = (u16)((pit_two & 255) | v << 8); else pit_two = (u16)((pit_two & 0xff00) | v); pit_flop ^= 1; break;
    case 0x43: if ((v & 0xc0) == 0x80) pit_flop = 0; pit_mode = (u8)v; pit_flip = 0; if (!(v & 0xf0)) pit_latch = (u16)pit_now(); break;
    case 0x61: port61 = (u8)v; break; case 0x70: cmos_reg = v & 63; break; case 0x71: cmos[cmos_reg] = (u8)v; break; case 0x92: a20 = v >> 1 & 1; break;
    case 0x64: if (v == 0xfe) pc_boot(); break;
    }
}

/* ---- the BIOS ---- */
static int boot_at(int d)
{
    if (!dsk_size(d) || dsk_io(d, 0, 0, 1, ram + 0x7c00) || rdw(0x7dfe) != 0xaa55) return 0;
    ram_changed(0x7c00, 512); rDX = d; sCS = 0; cpu.ip = 0x7c00; sDS = sES = sSS = 0; rSP = 0x7c00; cpu.fl = F_I | 2; return 1;
}
static void say(const char *s) { while (*s) tty(*s++); }
void pc_trap(int n)
{
    if (n >= 0x40 && n < 0x50) { dpmi_trap(n); return; }
    switch (n)
    {
    case 0x08: int8(); break;
    case 0x09: int9(); break; case 0x0b: key9((int)rAL, hw_ascii); hw_ascii = 0; break;
    case 0x10: int10(); break;
    case 0x11: rAX = rdw(BDA + 0x10); break;
    case 0x12: rAX = rdw(BDA + 0x13); break;
    case 0x13: int13(); break;
    case 0x14: ah(0x80); break;
    case 0x15: int15(); break;
    case 0x16: int16(); break;
    case 0x17: ah(0x90); break;
    case 0x18: case 0x19: if (!boot_at(0x80) && !boot_at(0)) { say("\r\nThere is no disk with a system.\r\n"); cpu.ip -= 3; cpu.fl |= F_I; halted = 1; } break;
    case 0x1a: int1a(); break;
    case 0x33: int33(); break;
    case 0x74: int74(); break;
    case 0xf8: eoi(); break;
    case 0x50: folder_int(); break;
    case 0x51: folder_start(); break;
    case 0xf0: quit_pc = 1; break;
    }
}
void pc_init(void) { cmos_reg = 0; }
static void code(u32 a, const u8 *p, int n) { while (n--) ram[a++] = *p++; }
/* a program has written into ROM, or where there is nothing: as if it had not. The map of code has all this marked. 1: that is what it was */
static u8 rom[65536UL];
int rom_write(u32 a, u32 n)
{
    if (!full386 || a >= 0x100000UL || a + n <= 0xc0000UL) return 0;
    if (a < 0xc0000UL) { n -= 0xc0000UL - a; a = 0xc0000UL; }
    if (a + n > 0x100000UL) n = 0x100000UL - a;
    for (; n; n--, a++) ram[a] = a < 0xf0000UL ? 255 : rom[a - 0xf0000UL];
    return 1;
}
/* switched on: the vectors, the BIOS's variables, and the stubs in F000 */
void pc_boot(void)
{
    static const u8 has[] = { 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x33, 0 };
    static const u8 s8[] = { 0x0f, 0xff, 0x08, 0xcd, 0x1c, 0x0f, 0xff, 0xf8, 0xcf }, s9[] = { 0x0f, 0xff, 0x09, 0x0f, 0xff, 0xf8, 0xcf };
    static const u8 s74[] = { 0x60, 0x1e, 0x06, 0x0f, 0xff, 0x74, 0x2e, 0xff, 0x1e, 0x00, 0x0f, 0x07, 0x1f, 0x61, 0x0f, 0xff, 0xf8, 0xcf };    /* pusha push ds push es ... call far cs:[0F00] ... */
    static const u8 conf[] = { 8, 0, 0xfc, 1, 0, 0x70, 0, 0, 0, 0 };
    int i;
    cores_stop();
    memset(ram, 0, 0xa0000L); memset(ram + 0xa0000L, 0, 0x50000L); memset(ram + 0xf0000L, 0xf4, 0x10000L);
    if (full386 && pm) { sys_again = 1; pm = 0; }
    snd_reset(); irqs = busy_irq = mask_irq = 0; kh = kt = 0; halted = 0; e0 = 0;
    for (i = 0; i < 256; i++) { wrw((u32)i * 4, i < 0x60 ? 0xff53 : 0); wrw((u32)i * 4 + 2, i < 0x60 ? 0xf000 : 0); }
    ram[0xfff53L] = 0xcf; ram[0xf0f04L] = 0xcb;
    for (i = 0; has[i]; i++)
    {
        u32 a = 0xf0000L + has[i] * 8; ram[a] = 0x0f; ram[a + 1] = 0xff; ram[a + 2] = has[i]; ram[a + 3] = 0xcf; wrw((u32)has[i] * 4, has[i] * 8); wrw((u32)has[i] * 4 + 2, 0xf000);
    }
#ifdef HOST
    no33 = getenv("NO33") != 0;
#endif
    if (no33) wrw(0x33 * 4, 0xff53);
    code(0xf0300L, s8, 9); wrw(0x20, 0x300); wrw(0x22, 0xf000); code(0xf0310L, s9, 7); wrw(0x24, 0x310); wrw(0x26, 0xf000);
    code(0xf0320L, s74, 18); wrw(0x74 * 4, 0x320); wrw(0x74 * 4 + 2, 0xf000); wrw(MCALL, 0xf04); wrw(MCALL + 2, 0xf000);
    ram[0xf0338L] = 0x0f; ram[0xf0339L] = 0xff; ram[0xf033aL] = 0xf8; ram[0xf033bL] = 0xcf;
    shared = 0; folder_reset();         /* INT 2F with a folder: 0F FF 50 iret; and what asks DOS: push ds, push ax, mov ax,1203, int 2F, 0F FF 51, pop ax, pop ds, jmp to INT 16 */
    code(0xf0388L, (const u8 *)"\xb8\x05\x4f\xcd\x10\xcb", 6);           /* vesa.c */
    code(0xf0360L, (const u8 *)"\x0f\xff\x50\xcf", 4); code(0xf0368L, (const u8 *)"\x1e\x50\xb8\x03\x12\xcd\x2f\x0f\xff\x51\x58\x1f\xe9", 13); wrw(0xf0375L, 0xb0 - 0x377);
    for (i = 0; i < 8; i++) if (i != 4) { wrw((u32)(0x70 + i) * 4, 0x338); wrw((u32)(0x70 + i) * 4 + 2, 0xf000); }
    for (i = 10; i < 16; i++) { wrw((u32)i * 4, 0x338); wrw((u32)i * 4 + 2, 0xf000); }
    if (full386)                /* these do it with instructions, as a program that watches the ports expects */
    {
        static const u8 f8[] = { 0x0f, 0xff, 0x08, 0xcd, 0x1c, 0x50, 0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf }, f9[] = { 0x50, 0xe4, 0x60, 0x0f, 0xff, 0x0b, 0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf };
        static const u8 f74[] = { 0x60, 0x1e, 0x06, 0x0f, 0xff, 0x74, 0x2e, 0xff, 0x1e, 0x00, 0x0f, 0x07, 0x1f, 0xb0, 0x20, 0xe6, 0xa0, 0xe6, 0x20, 0x61, 0xcf }, fs[] = { 0x50, 0xb0, 0x20, 0xe6, 0xa0, 0xe6, 0x20, 0x58, 0xcf }, fm[] = { 0x50, 0xb0, 0x20, 0xe6, 0x20, 0x58, 0xcf };
        code(0xf0400L, ps2_isr, sizeof ps2_isr);
        code(0xf0300L, f8, 12); code(0xf0310L, f9, 12); code(0xf0320L, f74, 21); code(0xf0338L, fs, 9); code(0xf0348L, fm, 7);
        for (i = 10; i < 16; i++) wrw((u32)i * 4, 0x348);
        memset(ram + 0xc0000UL, 0xff, 0x30000UL); hw_reset(); sys_reset();
    }
    code(0xfe6f5L, conf, 10); code(0xffff0L, (const u8 *)"\x0f\xff\x19\xf4\xf4" "12/25/26", 13); ram[0xffffeL] = 0xfc;
    memcpy(ram + 0xfa000L, font16, 4096); memcpy(ram + 0xffa6eL, font8, 1024); wrw(0x7c, 0xfa6e + 0 ); wrw(0x7e, 0xf000);
    memcpy(ram + 0xf9000L, font8, 2048); wrw(0x7c, 0x9400); wrw(0x7e, 0xf000); wrw(0x43 * 4, 0xa000); wrw(0x43 * 4 + 2, 0xf000);
    /* the diskette's and the hard disk's parameters */
    code(0xfefc7L, (const u8 *)"\xdf\x02\x25\x02\x12\x1b\xff\x6c\xf6\x0f\x08", 11); wrw(0x78, 0xefc7); wrw(0x7a, 0xf000);
    wrw(BDA + 0x10, 0x0024 | (dsk_size(0) ? 1 : 0) | (dsk_size(1) ? 0x40 : 0)); wrw(BDA + 0x13, conv_kb);
    wrw(BDA + 0x1a, 0x1e); wrw(BDA + 0x1c, 0x1e); wrw(BDA + 0x80, 0x1e); wrw(BDA + 0x82, 0x3e); ram[BDA + 0x75] = (u8)((dsk_size(0x80) ? 1 : 0) + (dsk_size(0x81) ? 1 : 0)); ram[BDA + 0x96] = 0x10;
    set_ticks(); video_reset(); mreset();
    for (i = 0; i < 8; i++) cpu.r[i] = 0;
    sDS = sES = sSS = 0; rSP = 0x7c00; cpu.fl = 2; sCS = 0xffff; cpu.ip = 0; dpmi_reset(); cores_tables(); memcpy(rom, ram + 0xf0000UL, 65536UL); ram_changed(0, 0x100000L);
}
/* the reset line, from a chip */
void pc_reset(void)
{
    int i = hw_shutdown(); sys_again = 0; pm = 0; halted = 0;
    if (!i) { pc_boot(); sys_again = 0; return; }
    sys_reset(); sCS = (u16)rdw(0x469); cpu.ip = (u16)rdw(0x467); cpu.fl = 2; sDS = sES = sSS = 0x40; rSP = 0x300;
}
