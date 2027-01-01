/* Doze: PCI, and two kinds of sound on it: AC'97 as in Intel's 82801AA, and High Definition Audio as in an 82801FB with a codec of our own invention.
   Only the whole 486 has them. They are as strict as the real ones are: what a driver forgets to switch on is not heard.
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "pm.h"
#include "sys.h"
#include "cores.h"
#include <string.h>

u8 snd_kind;                                    /* 0: the Sound Blaster, 1: AC'97, 2: HD Audio */
#define HDA_AT 0xfebf0000UL

/* ---- what both play from: a ring in the PC's memory ---- */
static u32 word_at(u32 a) { return a + 4 <= ramsize ? rl(a) : 0; }
static int sample_at(u32 a) { return a + 2 <= ramsize ? (short)(ram[a] | ram[a + 1] << 8) : 0; }

/* ---- configuration space ---- */
static u32 pci_at; static u8 cfg[3][256];       /* the bridge, and the card */
static void cfg_make(void)
{
    static const u8 bridge[16] = { 0x86, 0x80, 0x37, 0x12, 6, 0, 0, 2, 2, 0, 0, 6 };
    static const u8 ac[16] = { 0x86, 0x80, 0x15, 0x24, 0, 0, 0x80, 2, 2, 0, 1, 4 };
    static const u8 hd[16] = { 0x86, 0x80, 0x68, 0x26, 0, 0, 0x10, 0, 3, 0, 3, 4 };
    memset(cfg, 0, sizeof cfg); memcpy(cfg[0], bridge, 16); memcpy(cfg[1], ac, 16); memcpy(cfg[2], hd, 16);
    cfg[1][0x10] = 1; cfg[1][0x11] = 0xe0; cfg[1][0x14] = 1; cfg[1][0x15] = 0xe1; cfg[1][0x3c] = 11; cfg[1][0x3d] = 2;  /* e000 and e100 */
    cfg[2][0x10] = 0; cfg[2][0x12] = (u8)(HDA_AT >> 16); cfg[2][0x13] = (u8)(HDA_AT >> 24); cfg[2][0x3c] = 11; cfg[2][0x3d] = 1;
}
static u8 *cfg_of(void)
{
    u32 dev = pci_at >> 8 & 0xffffff & ~0x800000UL;
    if (!(pci_at & 0x80000000UL)) return NULL;
    return dev == 0 ? cfg[0] : dev == (4 << 3) && snd_kind ? cfg[snd_kind] : NULL;
}
static void cfg_write(u8 *c, int r, int v)
{
    if (r == 4) { c[4] = (u8)(v & 7); return; }
    if (c == cfg[1] && (r == 0x11 || r == 0x15)) { c[r] = (u8)v; return; }
    if (c == cfg[1] && (r == 0x10 || r == 0x14)) { c[r] = 1; return; }
    if (c == cfg[2] && (r == 0x12 || r == 0x13)) { c[r] = (u8)v; return; }
    if (c == cfg[2] && r == 0x11) { c[r] = (u8)(v & 0xc0); return; }
    if (r == 0x3c || (r >= 0x40 && c != cfg[0])) c[r] = (u8)v;
}

/* ---- AC'97 ---- */
static struct { u16 reg[64]; u32 bdl, glob; u8 civ, lvi, cr, sr; u32 left, at, part, last; int ready; } ac;
static void ac_reset(void)
{
    memset(ac.reg, 0, sizeof ac.reg); ac.reg[0] = 0; ac.reg[1] = ac.reg[2] = ac.reg[3] = 0x8000; ac.reg[0x18 / 2] = 0x8808; ac.reg[0x26 / 2] = 15;
    ac.reg[0x28 / 2] = 1; ac.reg[0x2c / 2] = 48000; ac.reg[0x7c / 2] = 0x8384; ac.reg[0x7e / 2] = 0x7600;
}
static void ac_piece(void) { ac.at = word_at(ac.bdl + ac.civ * 8); ac.left = word_at(ac.bdl + ac.civ * 8 + 4) & 0xffff; }
static int ac_in(int p)         /* bytes, as they come */
{
    u32 v;
    if (p < 0x80) return ac.ready && (ac.glob & 2) ? ac.reg[p >> 1] >> (p & 1 ? 8 : 0) & 255 : 0xff;
    p -= 0x100;
    switch (p & ~3)
    {
    case 0x10: v = ac.bdl; break; case 0x14: v = ac.civ | (u32)ac.lvi << 8 | (u32)ac.sr << 16; break;
    case 0x18: v = (ac.left & 0xffff) | (u32)((ac.civ + 1) & 31) << 16 | (u32)ac.cr << 24; break;
    case 0x2c: v = ac.glob; break; case 0x30: v = ac.ready ? 0x100 : 0; break; default: v = 0;
    }
    return v >> (p & 3) * 8 & 255;
}
static void ac_out(int p, int v)
{
    if (p < 0x80)
    {
        u16 *r = &ac.reg[p >> 1]; static u8 low;
        if (!ac.ready) return;
        if (!(p & 1)) { low = (u8)v; return; }          /* words only */
        if (p == 1) { ac_reset(); return; }
        if ((p & ~1) == 0x26 || (p & ~1) == 0x28 || p >= 0x7c) return;
        if ((p & ~1) == 0x2c && !(ac.reg[0x2a / 2] & 1)) return;
        *r = (u16)(low | v << 8); return;
    }
    p -= 0x100;
    switch (p)
    {
    case 0x10: case 0x11: case 0x12: case 0x13: ac.bdl = (ac.bdl & ~(255UL << (p & 3) * 8)) | (u32)v << (p & 3) * 8; ac.bdl &= ~7UL; return;
    case 0x15: ac.lvi = (u8)(v & 31); if (ac.sr & 1 && ac.cr & 1 && ac.civ != ac.lvi) { ac.sr &= ~1; ac.civ = (ac.civ + 1) & 31; ac_piece(); } return;
    case 0x16: ac.sr &= ~(v & 0x1c); return;
    case 0x1b:
        if (v & 2) { ac.cr = 0; ac.civ = ac.lvi = 0; ac.sr = 1; ac.bdl = 0; ac.left = 0; return; }
        if (v & 1 && !(ac.cr & 1)) { ac.sr &= ~1; ac.last = snd_now(); ac.part = 0; ac_piece(); }
        ac.cr = (u8)(v & 0x1f); if (!(v & 1)) ac.sr |= 1; return;
    case 0x2c: ac.glob = (ac.glob & ~255UL) | (u32)v; if (v & 2 && !ac.ready) { ac.ready = 1; ac_reset(); } return;
    }
}
static void ac_loud(long *l, long *r)
{
    int m = ac.reg[1], p = ac.reg[0x18 / 2], h = ac.reg[2];
    *l = *r = 0;
    if (p & 0x8000 || (m & 0x8000 && h & 0x8000)) return;
    m = m & 0x8000 ? h : m;
    *l = 65536L >> ((m >> 8 & 31) / 4); *r = 65536L >> ((m & 31) / 4);
    if ((p >> 8 & 31) > 8) *l >>= ((p >> 8 & 31) - 8) / 4;
    if ((p & 31) > 8) *r >>= ((p & 31) - 8) / 4;
}

/* ---- HD Audio: node 1 is the audio function; 2 a converter, 3 a line out, 4 a mixer, 5 headphones, 6 a digital converter, 7 its plug ---- */
#define NODES 8
static struct
{
    u32 gctl, ici, icr, corb, rirb, bdl, cbl, lpib, fmt, ctl; u16 wp, rp, rwp, lvi; u8 corbctl, rirbctl, statests, irv, run; u32 at, left, part, last; int piece;
    u16 amp[NODES][2][2]; u8 power[NODES], sel[NODES], pin[NODES], eapd[NODES]; u8 stream; u16 dacfmt;
} hd;
static void codec_reset(void)
{
    int i; memset(hd.amp, 0, sizeof hd.amp); memset(hd.sel, 0, sizeof hd.sel); memset(hd.pin, 0, sizeof hd.pin); hd.stream = 0; hd.dacfmt = 0;
    for (i = 0; i < NODES; i++) { hd.power[i] = 3; hd.amp[i][0][0] = hd.amp[i][0][1] = hd.amp[i][1][0] = hd.amp[i][1][1] = 0x80; }
}
static u32 codec(u32 c)
{
    int n = c >> 20 & 127, verb = c >> 8 & 0xfff, d = c & 255;
    static const u32 caps[NODES] = { 0, 0, 0x00000405, 0x0040058d, 0x0020010b, 0x0040058d, 0x00000211, 0x00400301 };
    if (c >> 28 || n >= NODES) return 0;
    if ((verb >> 8) == 2) { if (n == 2) hd.dacfmt = (u16)c; return 0; }
    if ((verb >> 8) == 3)
    {
        int k, s, v = (c & 0xffff);
        for (k = 0; k < 2; k++) for (s = 0; s < 2; s++) if (v >> (k ? 14 : 15) & 1 && v >> (s ? 12 : 13) & 1 && (!k || !(v >> 8 & 15))) hd.amp[n][k][s] = (u16)(v & 255);
        return 0;
    }
    switch (verb)
    {
    case 0xf00:
        switch (d)
        {
        case 0: return 0x46420001; case 2: return 0x100000;
        case 4: return n == 0 ? 0x00010001 : n == 1 ? 0x00020006 : 0;
        case 5: return n == 1 ? 1 : 0; case 9: return caps[n]; case 10: return n <= 2 ? 0x000e0560 : 0; case 11: return n <= 2 ? 1 : 0;
        case 12: return n == 3 ? 0x00010014 : n == 5 ? 0x0000001c : n == 7 ? 0x10 : 0;
        case 13: return n == 4 ? 0x80000000 : 0; case 18: return n == 2 || n == 3 || n == 5 ? 0x80027f7f : 0;
        case 14: return n == 3 ? 1 : n == 4 ? 1 : n == 5 ? 2 : n == 7 ? 1 : 0;
        }
        return 0;
    case 0xf02: return d ? 0 : n == 3 ? 4 : n == 4 ? 2 : n == 5 ? 0x0604 : n == 7 ? 6 : 0;
    case 0xf1c: return n == 3 ? 0x01014010 : n == 5 ? 0x02214020 : n == 7 ? 0x18560030 : 0x40000000;
    case 0x701: hd.sel[n] = (u8)d; return 0; case 0xf01: return hd.sel[n]; case 0x705: hd.power[n] = (u8)(d & 3); return 0; case 0xf05: return hd.power[n] * 0x11;
    case 0x706: if (n == 2) hd.stream = (u8)d; return 0; case 0xf06: return n == 2 ? hd.stream : 0;
    case 0x707: hd.pin[n] = (u8)d; return 0; case 0xf07: return hd.pin[n]; case 0x70c: hd.eapd[n] = (u8)d; return 0; case 0xf0c: return hd.eapd[n];
    case 0xf09: return n == 3 ? 0x80000000 : 0; case 0x7ff: if (n == 1) codec_reset(); return 0;
    }
    return 0;
}
static u32 hd_get(u32 o)        /* 32 bits */
{
    switch (o)
    {
    case 0x00: return 0x01001000; case 0x04: return 0x003c; case 0x08: return hd.gctl; case 0x0c: return (u32)hd.statests << 16;
    case 0x40: return hd.corb; case 0x48: return hd.wp | (u32)hd.rp << 16; case 0x4c: return hd.corbctl | 0x420000UL;
    case 0x50: return hd.rirb; case 0x58: return hd.rwp; case 0x5c: return hd.rirbctl | 0x420000UL;
    case 0x60: return hd.ici; case 0x64: return hd.icr; case 0x68: return (u32)hd.irv << 1;
    case 0x80: return hd.ctl | 0x20000000UL; case 0x84: return hd.lpib; case 0x88: return hd.cbl; case 0x8c: return hd.lvi; case 0x90: return hd.fmt << 16 | 0xff; case 0x98: return hd.bdl;
    }
    return 0;
}
static void hd_piece(void) { hd.at = word_at(hd.bdl + hd.piece * 16); hd.left = word_at(hd.bdl + hd.piece * 16 + 8); }
static void hd_commands(void)
{
    int n = 0;
    while ((hd.corbctl & 2) && (hd.rirbctl & 2) && hd.rp != hd.wp && cfg[2][4] & 4 && n++ < 256)
    {
        u32 r; hd.rp = (hd.rp + 1) & 255; r = codec(word_at(hd.corb + hd.rp * 4)); hd.rwp = (hd.rwp + 1) & 255;
        if (hd.rirb + hd.rwp * 8 + 8 <= ramsize) { wl(hd.rirb + hd.rwp * 8, r); wl(hd.rirb + hd.rwp * 8 + 4, 0); }
    }
}
static void hd_put(u32 o, u32 v, u32 m)         /* m: which bits are written */
{
    u32 old = hd_get(o), n = (old & ~m) | (v & m);
    if (!(hd.gctl & 1) && o != 8) return;
    switch (o)
    {
    case 0x08: if (!(n & 1)) { memset(&hd, 0, sizeof hd); } else if (!(hd.gctl & 1)) { codec_reset(); hd.statests = 1; } hd.gctl = n & 1; return;
    case 0x0c: hd.statests &= (u8)~(v & m) >> 16 ? ~((v & m) >> 16) : 0xff; return;
    case 0x40: hd.corb = n & ~127UL; return; case 0x48: if (m & 0xffff) hd.wp = (u16)(n & 255); if (m >> 16 && n >> 31) hd.rp = 0x8000; else if (m >> 16) hd.rp = 0; hd_commands(); return;
    case 0x4c: hd.corbctl = (u8)(n & 3); hd_commands(); return; case 0x50: hd.rirb = n & ~127UL; return; case 0x58: if (n & 0x8000) hd.rwp = 0; return;
    case 0x5c: hd.rirbctl = (u8)(n & 7); return; case 0x60: hd.ici = n; return;
    case 0x68: if (n & 1) { hd.icr = codec(hd.ici); hd.irv = 1; } else if (v & m & 2) hd.irv = 0; return;
    case 0x80:
        n &= 0xffffffUL; if (m >> 24) n = (hd.ctl & 0xffffff) | (n & ~m & 0);
        n = ((hd.ctl & ~m) | (v & m)) & 0xffffffUL;
        if (n & 1) { hd.cbl = hd.lpib = hd.fmt = hd.bdl = 0; hd.lvi = 0; hd.run = 0; n = 1; }
        if (n & 2 && !(hd.ctl & 2)) { hd.piece = 0; hd.lpib = 0; hd.part = 0; hd.last = snd_now(); hd_piece(); }
        hd.ctl = n; return;
    case 0x88: hd.cbl = n; return; case 0x8c: hd.lvi = (u16)(n & 255); return; case 0x90: hd.fmt = n >> 16; return; case 0x98: hd.bdl = n & ~127UL; return;
    }
}
int chip_is(u32 a) { return snd_kind == 2 && cfg[2][4] & 2 && (a & ~0x3fffUL) == ((u32)cfg[2][0x13] << 24 | (u32)cfg[2][0x12] << 16 | (cfg[2][0x11] & 0xc0u) << 8); }
u32 chip_rd(u32 a, int z) { u32 o = a & 0x3fff, v = hd_get(o & ~3UL) >> (o & 3) * 8; return z == 2 ? v : z ? v & 0xffff : v & 255; }
void chip_wr(u32 a, u32 v, int z) { u32 o = a & 0x3fff, m = z == 2 ? 0xffffffffUL : z ? 0xffff : 255; hd_put(o & ~3UL, (v & m) << (o & 3) * 8, m << (o & 3) * 8); }
static int hd_loud(void)        /* is the way from the converter to a plug open? */
{
    int t = hd.ctl >> 20 & 15, a, b;
    if (!t || hd.stream >> 4 != t || hd.dacfmt != hd.fmt || hd.power[1] || hd.power[2] || hd.amp[2][0][0] & 128) return 0;
    a = hd.pin[3] & 0x40 && !(hd.amp[3][0][0] & 128) && !hd.power[3] && !hd.power[4] && !(hd.amp[4][1][0] & 128) && hd.eapd[3] & 2;
    b = hd.pin[5] & 0x40 && !(hd.amp[5][0][0] & 128) && !hd.power[5] && !hd.power[4] && !(hd.amp[4][1][0] & 128) && !hd.sel[5];
    return a | b << 1;
}
int snd_heard;                                  /* for tests: 1 line out, 2 headphones, and 4: from AC'97 */

/* ---- together ---- */
void pcis_reset(void) { cfg_make(); pci_at = 0; memset(&ac, 0, sizeof ac); memset(&hd, 0, sizeof hd); ac.sr = 1; }
int pcis_in(int p)              /* a byte, or -1 */
{
    u8 *c; int b;
    if (p >= 0xcf8 && p < 0xcfc) return pci_at >> (p & 3) * 8 & 255;
    if (p >= 0xcfc && p < 0xd00) { c = cfg_of(); return c ? c[(pci_at & 0xfc) + (p & 3)] : 0xff; }
    if (snd_kind != 1 || !(cfg[1][4] & 1)) return -1;
    b = cfg[1][0x11] << 8; if (p >= b && p < b + 0x80) return ac_in(p - b);
    b = cfg[1][0x15] << 8; if (p >= b && p < b + 0x40) return ac_in(p - b + 0x100);
    return -1;
}
int pcis_out(int p, int v)
{
    u8 *c; int b;
    if (p >= 0xcf8 && p < 0xcfc) { pci_at = (pci_at & ~(255UL << (p & 3) * 8)) | (u32)(v & 255) << (p & 3) * 8; return 1; }
    if (p >= 0xcfc && p < 0xd00) { c = cfg_of(); if (c) cfg_write(c, (int)(pci_at & 0xfc) + (p & 3), v & 255); return 1; }
    if (snd_kind != 1 || !(cfg[1][4] & 1)) return 0;
    b = cfg[1][0x11] << 8; if (p >= b && p < b + 0x80) { ac_out(p - b, v & 255); return 1; }
    b = cfg[1][0x15] << 8; if (p >= b && p < b + 0x40) { ac_out(p - b + 0x100, v & 255); return 1; }
    return 0;
}
void pcis_time(void)
{
    static short b[512]; u32 now = snd_now(), t, n, *last = snd_kind == 1 ? &ac.last : &hd.last, *part = snd_kind == 1 ? &ac.part : &hd.part; long l, r, rate = 48000;
    int on = snd_kind == 1 ? ac.cr & 1 && !(ac.sr & 1) && cfg[1][4] & 4 : hd.ctl & 2 && hd.cbl && cfg[2][4] & 4;
    if (!on) { *last = now; return; }
    t = now - *last; if ((s32)t < 600) return;
    if (t > 119318UL) t = 119318UL;
    *last = now;
    if (snd_kind == 1) { rate = ac.reg[0x2a / 2] & 1 ? ac.reg[0x2c / 2] : 48000; ac_loud(&l, &r); if (l | r) snd_heard |= 4; } else { int h = hd_loud(); l = r = h ? 65536L : 0; snd_heard |= h; }
    *part += (t >> 2) * (u32)(rate >> 2); n = *part / 74574UL; *part -= n * 74574UL;
    while (n)
    {
        int k, m = n > 256 ? 256 : (int)n;
        for (k = 0; k < m; k++)
        {
            u32 a = 0; int have = 1;
            if (snd_kind == 1)
            {
                if (ac.sr & 1) have = 0;
                else
                {
                    while (!ac.left && !(ac.sr & 1)) { if (ac.civ == ac.lvi) { ac.sr |= 1; break; } ac.civ = (ac.civ + 1) & 31; ac_piece(); }
                    a = ac.at; ac.at += 4; ac.left -= ac.left >= 2 ? 2 : ac.left; if (!ac.left) ac.sr |= 8;
                }
            }
            else
            {
                a = hd.at; hd.at += 4; hd.left -= hd.left >= 4 ? 4 : hd.left; hd.lpib += 4; if (hd.lpib >= hd.cbl) hd.lpib = 0;
                if (!hd.left) { hd.piece = hd.piece >= hd.lvi ? 0 : hd.piece + 1; hd_piece(); }
            }
            b[k * 2] = have ? (short)(sample_at(a) * (l >> 2) >> 14) : 0; b[k * 2 + 1] = have ? (short)(sample_at(a + 2) * (r >> 2) >> 14) : 0;
        }
        if (snd_put) snd_put(b, k, rate);
        n -= (u32)m;
    }
}
