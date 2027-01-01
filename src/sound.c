/* Doze: a Sound Blaster 16 at 220, interrupt 5, DMA 1 and 5, and the two DMA controllers. The PC's own clock plays it: snd_time().
   What it plays goes to snd_put(), 16 bits and stereo; the machine around it does the rest. There is no FM music and no recording.
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "pm.h"
#include "sys.h"
#include <string.h>

/* ---- DMA: channel 0 to 3 with bytes, 5 to 7 with words ---- */
static struct
{
    u16 base, count, addr, left;
    u8 mode, page, on, over;
} ch[8];
static u8 flip[2];
static const u8 pages[8] = { 7, 3, 1, 2, 15, 11, 9, 10 };       /* 80 + this */
static u32 dma_at(int c) { return c < 4 ? (u32)ch[c].page << 16 | ch[c].addr : ((u32)ch[c].page & 0xfe) << 16 | (u32)ch[c].addr << 1; }
static void dma_next(int c)
{
    if (ch[c].mode & 0x20) ch[c].addr--; else ch[c].addr++;
    if (ch[c].left--) return;
    ch[c].over = 1;
    if (ch[c].mode & 0x10) { ch[c].addr = ch[c].base; ch[c].left = ch[c].count; } else ch[c].on = 0;
}
int dma_in(int p)               /* -1: not here */
{
    int k, c, v;
    if (p >= 0x80 && p < 0x90) { for (c = 0; c < 8; c++) if (pages[c] == (p & 15)) return ch[c].page; return 0; }
    if (p >= 0x10 && (p < 0xc0 || p >= 0xe0)) return -1;
    k = p >= 0xc0; if (k) { if (p & 1) return 0; p = (p & 31) >> 1; }
    if (p < 8) { c = k * 4 + (p >> 1); v = p & 1 ? ch[c].left : ch[c].addr; v = flip[k] ? v >> 8 : v & 255; flip[k] ^= 1; return v; }
    if (p == 8) { for (v = c = 0; c < 4; c++) { v |= ch[k * 4 + c].over << c; ch[k * 4 + c].over = 0; } return v; }
    return 0;
}
int dma_out(int p, int v)
{
    int k, c;
    if (p >= 0x80 && p < 0x90) { for (c = 0; c < 8; c++) if (pages[c] == (p & 15)) ch[c].page = (u8)v; return 1; }
    if (p >= 0x10 && (p < 0xc0 || p >= 0xe0)) return 0;
    k = p >= 0xc0; if (k) { if (p & 1) return 1; p = (p & 31) >> 1; }
    c = k * 4 + (p >> 1);
    if (p < 8)
    {
        u16 *w = p & 1 ? &ch[c].count : &ch[c].base;
        *w = flip[k] ? (u16)((*w & 255) | v << 8) : (u16)((*w & 0xff00) | v); flip[k] ^= 1;
        if (p & 1) ch[c].left = *w; else ch[c].addr = *w;
        return 1;
    }
    c = k * 4 + (v & 3);
    switch (p)
    {
    case 10: ch[c].on = (u8)!(v & 4); break; case 11: ch[c].mode = (u8)v; break; case 12: flip[k] = 0; break;
    case 13: flip[k] = 0; for (c = 0; c < 4; c++) ch[k * 4 + c].on = 0; break; case 14: case 15: for (c = 0; c < 4; c++) ch[k * 4 + c].on = (u8)(p == 14 || !(v >> c & 1)); break;
    }
    return 1;
}

/* ---- the card ---- */
static u8 answer[16], args[4], mix[256], mreg, cmd, need, have, resets, invert, pend8, pend16, test, speaker;
static int na;
static struct { int on, pause, auto_, wide, stereo, sign, dma; u32 block, left; } pl;
static u32 rate = 11025, tc_rate = 11025, block = 0x800, part, last;
static int direct;
void (*snd_put)(const short *frames, int n, long rate);
static const u8 lines_[4] = { 2, 5, 7, 10 };
static void irq(int wide)
{
    int i; for (i = 0; i < 4; i++) if (mix[0x80] >> i & 1) break;
    if (wide) pend16 = 1; else pend8 = 1;
    snd_irq(i < 4 ? lines_[i] : 5);
}
static void mixer_reset(void)
{
    memset(mix, 0, sizeof mix); mix[0x80] = 2; mix[0x81] = 0x22; mix[0x30] = mix[0x31] = mix[0x32] = mix[0x33] = 0xc0; mix[4] = mix[0x22] = 0xcc;
}
static void stop(void) { memset(&pl, 0, sizeof pl); }
void snd_reset(void) { stop(); na = 0; need = 0; rate = tc_rate = 11025; pend8 = pend16 = 0; memset(ch, 0, sizeof ch); mixer_reset(); }
static void say(int v) { if (na < 16) answer[na++] = (u8)v; }
static void play(int wide, int stereo, int sign, int again, u32 n, long hz)
{
    pl.wide = wide; pl.stereo = stereo; pl.sign = sign; pl.auto_ = again; pl.block = pl.left = n; pl.pause = 0;
    if (wide) pl.dma = mix[0x81] >> 6 & 1 ? 6 : mix[0x81] >> 7 & 1 ? 7 : 5; else pl.dma = mix[0x81] & 1 ? 0 : mix[0x81] >> 3 & 1 ? 3 : 1;
    rate = (u32)(hz < 4000 ? 4000 : hz > 48000 ? 48000 : hz); pl.on = 1; part = 0; last = snd_now();
}
static void old(int again, u32 n) { int s = mix[0x0e] >> 1 & 1; play(0, s, 0, again, n, s ? tc_rate / 2 : tc_rate); }      /* as on a Sound Blaster Pro */
static int wants(int c)
{
    if (c >= 0xb0 && c < 0xd0) return 3;
    switch (c) { case 0x10: case 0x40: case 0xe0: case 0xe2: case 0xe4: case 0x38: return 1; case 0x14: case 0x15: case 0x16: case 0x17: case 0x41: case 0x42: case 0x48: case 0x74: case 0x75: case 0x76: case 0x77: case 0x80: case 0x24: return 2; }
    return 0;
}
static void run(void)
{
    static const char name[] = "COPYRIGHT (C) CREATIVE TECHNOLOGY LTD, 1992."; int i; u32 n = (u32)args[0] | (u32)args[1] << 8;
    switch (cmd)
    {
    case 0x10: direct = (args[0] - 128) * 256; break;
    case 0x14: case 0x91: old(0, cmd == 0x91 ? block : n + 1); break; case 0x1c: case 0x90: old(1, block); break;
    case 0x40: tc_rate = 1000000UL / (256 - args[0]); break; case 0x41: case 0x42: tc_rate = (u32)args[0] << 8 | args[1]; break;
    case 0x48: block = n + 1; break; case 0x80: pl.on = 0; irq(0); break;
    case 0xd0: if (!pl.wide) pl.pause = 1; break; case 0xd5: if (pl.wide) pl.pause = 1; break; case 0xd4: case 0xd6: pl.pause = 0; last = snd_now(); break;
    case 0xd1: speaker = 1; break; case 0xd3: speaker = 0; break; case 0xd8: say(speaker ? 255 : 0); break; case 0xd9: case 0xda: pl.auto_ = 0; break;
    case 0xe0: say(args[0] ^ 255); break; case 0xe1: say(4); say(5); break; case 0xe3: na = 0; for (i = 0; name[i] && i < 15; i++) say(name[i]); say(0); break;
    case 0xe4: test = args[0]; break; case 0xe8: say(test); break; case 0xf2: irq(0); break; case 0xf3: irq(1); break; case 0x20: say(128); break;
    default:
        if (cmd >= 0xb0 && cmd < 0xd0 && !(cmd & 8)) play(cmd < 0xc0, args[0] >> 5 & 1, args[0] >> 4 & 1, cmd >> 2 & 1, ((u32)args[1] | (u32)args[2] << 8) + 1, tc_rate);
    }
}
int snd_in(int p)
{
    int v;
    switch (p)
    {
    case 0x224: return mreg; case 0x225: if (mreg == 0x82) return pend8 | pend16 << 1; return mix[mreg];
    case 0x22a: v = na ? answer[0] : 0xff; if (na) memmove(answer, answer + 1, --na); return v;
    case 0x22c: return 0x7f; case 0x22e: pend8 = 0; return na ? 0xff : 0x7f; case 0x22f: pend16 = 0; return 0xff;
    case 0x388: return 0;
    }
    return p >= 0x220 && p < 0x230 ? 0xff : -1;
}
int snd_out(int p, int v)
{
    switch (p)
    {
    case 0x224: mreg = (u8)v; return 1;
    case 0x225:
        if (!mreg) mixer_reset(); else mix[mreg] = (u8)v;
        if (mreg == 4 || mreg == 0x22) { int r = mreg == 4 ? 0x32 : 0x30; mix[r] = (u8)((v & 0xf0) | 8); mix[r + 1] = (u8)((v & 15) << 4 | 8); }
        return 1;
    case 0x226: if (v & 1) resets = 1; else if (resets) { resets = 0; stop(); na = 0; need = 0; pend8 = pend16 = 0; tc_rate = 11025; say(0xaa); } return 1;
    case 0x22c:
        if (need) { args[have++] = (u8)v; if (have < need) return 1; need = 0; run(); return 1; }
        cmd = (u8)v; need = (u8)wants(v); have = 0; if (!need) run();
        return 1;
    }
    return p >= 0x220 && p < 0x230;
}
static int sample(void)
{
    u32 a = dma_at(pl.dma); int v;
    if (!ch[pl.dma].on) return 0;
    if (a + 2 > ramsize) a = 0;
    if (pl.wide) { v = (short)(ram[a] | ram[a + 1] << 8); if (!pl.sign) v -= 32768; } else v = (pl.sign ? (signed char)ram[a] : ram[a] - 128) * 256;
    dma_next(pl.dma); return v;
}
static long loud(int k)         /* of 65536: 2 dB for each step */
{
    static const u16 third[3] = { 65535U, 52016U, 41285U }; int s = (31 - (mix[0x30 + k] >> 3)) + (31 - (mix[0x32 + k] >> 3));
    s -= 14; if (s < 0) s = 0; return s > 45 ? 0 : third[s % 3] >> s / 3;
}
/* The time that has gone by. Called often: between two half buffers a driver wants its interrupt */
void snd_time(void)
{
    static short b[512]; u32 now = snd_now(), t, n; long vl, vr;
    if (!pl.on || pl.pause) { last = now; return; }
    t = now - last; if ((s32)t < 600) return;          /* (that clock may go back a little) */
    if (t > 119318UL) t = 119318UL;             /* (it has slept) */
    last = now; part += (t >> 2) * (rate >> 2); n = part / 74574UL; part -= n * 74574UL; vl = loud(0); vr = loud(1);       /* 1193182 / 16 */
    while (n && pl.on)
    {
        int k, m = n > 256 ? 256 : (int)n;
        for (k = 0; k < m && pl.on; k++)
        {
            int l = sample(), r = l;
            if (pl.stereo) r = sample();
            b[k * 2] = (short)((l >> 1) * (vl >> 1) >> 14); b[k * 2 + 1] = (short)((r >> 1) * (vr >> 1) >> 14);
            pl.left -= (u32)(pl.stereo ? 2 : 1);
            if ((s32)pl.left <= 0) { irq(pl.wide); if (pl.auto_) pl.left = pl.block; else pl.on = 0; }
        }
        if (snd_put) snd_put(b, k, (long)rate);
        n -= (u32)m;
    }
}
