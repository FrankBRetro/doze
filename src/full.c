/* Doze: full screen, on the machine's own registers. With GEM, or without any (AUTO folder).
   TT and Falcon: 640 x 480 with 16 colours. ST with a colour monitor: 640 x 200 with 4, and a letter has 8 lines.
   Black and white: 640 x 400. What does not fit follows the mouse. The PC's modes with 320 pixels are ST low.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "app.h"
#include <tos.h>
#include <gem.h>
#include <string.h>

int video_kind, is_sprint; u8 in_full;
#define R8(a)  (*(volatile u8 *)(a))
#define R16(a) (*(volatile u16 *)(a))
#define R32(a) (*(volatile long *)(a))
static u8 *room, *shown; static int mono, seen, low, above; static long log_, phys;
static int falcon_back, falcon_vga;

long full_bytes(void) { return (video_kind >= 2 ? 153600L : Getrez() == 2 ? 38400L : 76800L) + 256; }
/* the mode for SpriNT's shel_write(): as Getrez(), or for VsetMode() */
static int falcon_mode(int small)
{
    if (falcon_vga) return small ? 0x192 : 0x1a;
    return small ? 0x82 | (falcon_back & 0x20) : 0x10a | (falcon_back & 0x20);  /* a television: 400 lines */
}
static int sprint_full(void)
{
    int mode;
    if (video_kind == 3) { falcon_back = (int)VsetMode(-1); falcon_vga = VgetMonitor() == 2; mode = falcon_mode(0); } else mode = video_kind == 2 ? 4 : Getrez() == 2 ? 2 : 1;
    return shel_write(0x57, 6, 0x4000 | mode, "", "");
}
static void base(u8 *p)
{
    shown = p;
    R8(0xffff8201L) = (u8)((long)p >> 16); R8(0xffff8203L) = (u8)((long)p >> 8);
    if (video_kind) R8(0xffff820dL) = (u8)(long)p;      /* last: the others clear it */
}
static void ink(int i, const int *c)                    /* 0-63 each */
{
    int k; u16 r = 0; long l;
    if (video_kind == 3) { l = ((long)(c[0] << 2 | c[0] >> 4) << 24) | ((long)(c[1] << 2 | c[1] >> 4) << 16) | (c[2] << 2 | c[2] >> 4); R32(0xffff9800L + 4 * i) = l; }
    for (k = 0; k < 3; k++) { int v = c[k] >> 2; r = r << 4 | (video_kind == 1 || (video_kind == 3 && low) ? v >> 1 | (v & 1) << 3 : video_kind == 2 && !low ? v : v >> 1); }
    if (video_kind == 2 && !low) R16(0xffff8400L + 2 * i) = r; else R16(0xffff8240L + 2 * i) = r;
}
static void inks(void)
{
    static const u8 grey[4] = { 63, 42, 21, 0 }; int i, c[3];
    if (mono) return;
    for (i = 0; i < 16; i++)
    {
        if (vplanes == 2) c[0] = c[1] = c[2] = grey[i & 3]; else pc_rgb(i, c);
        ink(i, c);
    }
}
/* the PC has another mode: which of ours, and where in it is the picture? */
static void fit(void)
{
    int small, i;
    vsmall = video_kind < 2 && !mono; view_size(); small = pw == 320 && !mono;
    memset(room, mono ? 255 : 0, full_bytes() - 256);
    if (small != low || seen == 0)
    {
        low = small; Vsync();
        if (video_kind == 3) { VsetScreen((void *)-1L, room, falcon_mode(low)); Vsync(); }
        else if (video_kind == 2) R16(0xffff8262L) = low ? 0 : 0x0400;
        else if (!mono) R8(0xffff8260L) = low ? 0 : 1;
    }
    vplanes = mono ? 1 : low || video_kind >= 2 ? 4 : 2; vline = mono ? 80 : low ? 160 : 80L * vplanes;
    seen = low ? 200 : mono || (video_kind == 3 && !falcon_vga) ? 400 : video_kind >= 2 ? 480 : 200;
    if (low && ph == 400) { vsmall = 1; view_size(); }
    above = ph < seen ? (seen - ph) / 2 : 0;
    vbuf = room + above * vline + (mono && pw == 320 ? 20 : 0); base(room);
    for (i = 0; i < 16; i++) { int c[3]; static const u8 lv[4] = { 0, 21, 42, 63 }; int e = i == 6 ? 0x14 : i < 8 ? i : i + 0x30; c[0] = lv[(e >> 2 & 1) << 1 | (e >> 5 & 1)]; c[1] = lv[(e >> 1 & 1) << 1 | (e >> 4 & 1)]; c[2] = lv[(e & 1) << 1 | (e >> 3 & 1)]; vrgb[i][0] = c[0] * 16; vrgb[i][1] = c[1] * 16; vrgb[i][2] = c[2] * 16; vpix[i] = (u8)i; }
    vpens = 16; vdirty = 1; view_colours(); view_all(); inks();
}
/* what does not fit follows the mouse */
static void follow(void)
{
    int x, y, top = (int)((shown - room) / vline), t = top, step = video_kind ? 1 : mono ? 16 : 8;
    if (ph <= seen) return;
    pc_pointer(&x, &y); if (y < t + 24) t = y - 24; if (y > t + seen - 24) t = y - seen + 24;
    if (t < 0) t = 0; if (t > ph - seen) t = ph - seen;
    t = (t + step - 1) / step * step; if (t > ph - seen) t -= step; if (t != top) base(room + t * vline);
}
int full_run(void)
{
    u8 rep;
    static u16 pal[16]; static long pal2[256]; int i, own = 0; u8 rez = 0, hi, mid, lo = 0, wide = 0, fine = 0, *mem; u16 ttrez = 0; long sp, last; void *old; u8 keep_small = vsmall;
    if (is_sprint)                                      /* a workspace with the machine for ourselves, or nothing */
    {
        own = sprint_full(); if (!own) return -1;
    }
    else if (video_kind == 3) { falcon_back = (int)VsetMode(-1); falcon_vga = VgetMonitor() == 2; }
    else if (video_kind == 2 && Getrez() == 6) return -1;       /* the TT's big monitor has one mode only */
    mem = Mxalloc(full_bytes(), 0); if ((long)mem <= 0) mem = (u8 *)(Sversion() & 0xff ? 0 : Malloc(full_bytes()));        /* the display needs ST memory */
    if (!mem) { if (own) shel_write(0x57, 6, 0, "", ""); return -2; }
    room = (u8 *)(((long)mem + 255) & ~255L); mono = video_kind < 2 && Getrez() == 2; vfull = 1; seen = low = 0;
    sound_off(); sp = Super(0); Vsync(); in_full = 1; log_ = (long)Logbase(); phys = (long)Physbase();
    hi = R8(0xffff8201L); mid = R8(0xffff8203L);
    for (i = 0; i < 16; i++) pal[i] = R16(0xffff8240L + 2 * i);
    if (video_kind == 3) for (i = 0; i < 256; i++) pal2[i] = R32(0xffff9800L + 4 * i);
    else
    {
        rez = R8(0xffff8260L); if (video_kind) lo = R8(0xffff820dL);
        if (video_kind == 2) { ttrez = R16(0xffff8262L); for (i = 0; i < 128; i++) pal2[i] = R32(0xffff8400L + 4 * i); }
        if (video_kind == 1) { wide = R8(0xffff820fL); fine = R8(0xffff8265L); R8(0xffff820fL) = 0; R8(0xffff8265L) = 0; }
        if (mono) R16(0xffff8240L) = 1;
    }
    fit(); mouse_x = mouse_y = 0; mouse_b = 0; keys_flush(); kbd_new();
    Bconout(4, 0x08);                                   /* the mouse tells how it moves */
    old = (void *)Setexc(0x46, ikbd_irq);
    rep = R8(0x484); R8(0x484) = rep & ~2;              /* no key repeat, and nothing left for GEM */
    while (Bconstat(2)) Bconin(2);
    pace_start(); last = 0;
    while (!leave_full && !quit)                        /* Undo, or with Control-Alternate F9, F10, Esc */
    {
        int rest = run_a_bit(), x, y, b; long t = now();
        if (no_gem && (leave_full == LEFT_BEHIND || leave_full == LEFT_ASLEEP)) leave_full = 0;
        x = mouse_x; y = mouse_y; mouse_x -= x; mouse_y -= y; b = (mouse_b >> 1 & 1) | (mouse_b & 1) << 1;
        pc_mouse(x, y, b);
        if (t - last >= 8)                              /* 25 pictures a second */
        {
            int w = pw, h = ph; last = t;
            if (vdirty) { if (view_size() || w != pw || h != ph) fit(); view_colours(); inks(); }
            view_draw((int)(t >> 6 & 1)); follow();
        }
        for (t = now(); rest > 0 && now() - t < rest && mouse_x == 0 && mouse_y == 0; ) if (is_sprint && now() - t < rest - 1) nap();       /* the others may run */
    }
    { long t = now(); while (leave_full && now() - t < 100 && kring[(u8)(khead - 1)] == 0x61) if (is_sprint) nap(); }           /* let go of the key */
    Setexc(0x46, old);
    R8(0x484) = rep;
    Bconout(4, 0x08);
    sound_off(); Vsync();
    if (video_kind == 3)
    {
        VsetScreen((void *)log_, (void *)phys, falcon_back); Vsync();
        for (i = 0; i < 256; i++) R32(0xffff9800L + 4 * i) = pal2[i];
    }
    else
    {
        if (video_kind == 2) R16(0xffff8262L) = ttrez; else R8(0xffff8260L) = rez;
        if (video_kind == 1) { R8(0xffff820fL) = wide; R8(0xffff8265L) = fine; }
        R8(0xffff8201L) = hi; R8(0xffff8203L) = mid; if (video_kind) R8(0xffff820dL) = lo;
        if (video_kind == 2) for (i = 0; i < 128; i++) R32(0xffff8400L + 4 * i) = pal2[i];
    }
    for (i = 0; i < 16; i++) R16(0xffff8240L + 2 * i) = pal[i];
    in_full = 0; Super((void *)sp); keys_flush(); vfull = 0; vsmall = keep_small;
    if (own) shel_write(0x57, 6, 0, "", "");
    Mfree(mem); return 0;
}
