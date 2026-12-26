/* Doze: an interpreter for the 386: for code in protected mode that is not worth compiling, and for real mode's instructions with 32 bits.
   No paging, no rings, and segments have a beginning only: a DPMI host has no use for more.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "jit.h"
#include "pm.h"
#include "sys.h"
#define alu alu386
#define incdec incdec386
#define shift shift386
#define shd shd386
#define cond cond386
#define szp szp386
#include <string.h>
C386 c3; u8 pm, use386; u16 hi16[8]; u32 ramsize = RAMSIZE, mapsize = RAMSIZE / 8;
u16 fs16, gs16; u32 fl386;
static u8 real;                 /* an instruction of real mode */
#define EAX c3.r[0]
#define ECX c3.r[1]
#define EDX c3.r[2]
#define EBX c3.r[3]
#define ESP c3.r[4]
#define EBP c3.r[5]
#define ESI c3.r[6]
#define EDI c3.r[7]
#define C 1
#define P 4
#define A 16
#define Z 64
#define S 128
#define O 2048
/* ---- memory ---- */
int rb_(u32 a) { if (vplanar && (a & 0xffff0000UL) == 0xa0000UL) return vga_rd(a); return a < ramsize ? ram[a] : 255; }
void wb_(u32 a, int v)
{
    if (vplanar && (a & 0xffff0000UL) == 0xa0000UL) { vga_wr(a, v & 255); return; }
    if (a >= ramsize) return;
    ram[a] = (u8)v; if (codemap[a >> 3]) { code_write(a); }
}
int rw_(u32 a) { u8 *p; if (a >= ramsize - 4 || vplanar) return rb_(a) | rb_(a + 1) << 8; p = ram + a; return p[0] | p[1] << 8; }
u32 rl(u32 a)
{
    u8 *p; if (a >= ramsize - 4 || vplanar) return (u32)rw_(a) | (u32)rw_(a + 2) << 16;
    p = ram + a; return (u32)(p[0] | p[1] << 8) | (u32)(p[2] | p[3] << 8) << 16;
}
void ww_(u32 a, int v) { wb_(a, v); wb_(a + 1, v >> 8); }
void wl(u32 a, u32 v) { ww_(a, (int)(v & 0xffff)); ww_(a + 2, (int)(v >> 16)); }
/* z: 0 a byte, 1 a word, 2 a long */
static u32 rm(u32 a, int z) { return z == 2 ? rl(a) : (u32)(z ? rw_(a) : rb_(a)); }
static void wm(u32 a, u32 v, int z) { if (z == 2) wl(a, v); else if (z) ww_(a, (int)(v & 0xffff)); else wb_(a, (int)(v & 255)); }
static u32 getr(int i, int z) { return z == 2 ? c3.r[i] : z ? c3.r[i] & 0xffff : c3.r[i & 3] >> (i & 4 ? 8 : 0) & 255; }
static void setr(int i, u32 v, int z)
{
    if (z == 2) c3.r[i] = v; else if (z) c3.r[i] = (c3.r[i] & 0xffff0000UL) | (v & 0xffff);
    else if (i & 4) c3.r[i & 3] = (c3.r[i & 3] & 0xffff00ffUL) | (v & 255) << 8; else c3.r[i] = (c3.r[i] & 0xffffff00UL) | (v & 255);
}
static u32 f8(void) { u32 a = c3.b[1] + c3.ip; c3.ip++; return a < ramsize ? ram[a] : 0; }
static u32 f16(void) { u32 l = f8(); return l | f8() << 8; }
static u32 f32(void) { u32 l = f16(); return l | f16() << 16; }
#define SX8(v) ((u32)(s32)(s8)(v))
#define SX16(v) ((u32)(s32)(short)(v))
static u32 fimm(int z) { return z == 2 ? f32() : z ? f16() : f8(); }
void push3(u32 v, int big)
{
    u32 sp = ESP - (big ? 4 : 2);
    if (!c3.sbig) { sp = (ESP & 0xffff0000UL) | (sp & 0xffff); wm(c3.b[2] + (sp & 0xffff), v, big ? 2 : 1); } else wm(c3.b[2] + sp, v, big ? 2 : 1);
    ESP = sp;
}
u32 pop3(int big)
{
    u32 v, n = big ? 4 : 2;
    if (!c3.sbig) { v = rm(c3.b[2] + (ESP & 0xffff), big ? 2 : 1); ESP = (ESP & 0xffff0000UL) | ((ESP + n) & 0xffff); } else { v = rm(c3.b[2] + ESP, big ? 2 : 1); ESP += n; }
    return v;
}
static void addsp(u32 n) { if (c3.sbig) ESP += n; else ESP = (ESP & 0xffff0000UL) | ((ESP + n) & 0xffff); }
int seg386(int s, int sel)
{
    u32 b; u16 g = 0;
    if (real) { b = (u32)(u16)sel << 4; }
    else if (!(sel & 0xfffc) && s != 1 && s != 2) b = 0;
    else if (!dpmi_seg(sel, &b, &g)) return 0;
    c3.s[s] = (u16)sel; c3.b[s] = b; if (s == 1) c3.big = g; else if (s == 2) c3.sbig = g;
    return 1;
}
/* ---- operands ---- */
static int ovr, os, as;         /* segment or -1; operands and addresses of 32 bits */
static int m_mod, m_reg, m_rm; static u32 m_off, m_a;
static void modrm(void)
{
    int b = (int)f8(), s = 3; u32 o = 0;
    m_mod = b >> 6; m_reg = b >> 3 & 7; m_rm = b & 7; if (m_mod == 3) return;
    if (as)
    {
        if (m_rm == 4)
        {
            int i = (int)f8(), x = i >> 3 & 7, y = i & 7;
            if (y == 5 && !m_mod) o = f32(); else { o = c3.r[y]; if (y == 4 || y == 5) s = 2; }
            if (x != 4) o += c3.r[x] << (i >> 6);
        }
        else if (m_rm == 5 && !m_mod) o = f32();
        else { o = c3.r[m_rm]; if (m_rm == 5) s = 2; }
        if (m_mod == 1) { u32 d = f8(); o += SX8(d); } else if (m_mod == 2) o += f32();
    }
    else
    {
        switch (m_rm)
        {
        case 0: o = EBX + ESI; break; case 1: o = EBX + EDI; break; case 2: o = EBP + ESI; s = 2; break; case 3: o = EBP + EDI; s = 2; break;
        case 4: o = ESI; break; case 5: o = EDI; break; case 6: if (m_mod) { o = EBP; s = 2; } else o = f16(); break; case 7: o = EBX; break;
        }
        if (m_mod == 1) { u32 d = f8(); o += SX8(d); } else if (m_mod == 2) o += f16();
        o &= 0xffff;
    }
    m_off = o; m_a = c3.b[ovr >= 0 ? ovr : s] + o;
}
static u32 ge(int z) { return m_mod == 3 ? getr(m_rm, z) : rm(m_a, z); }
static void pe(u32 v, int z) { if (m_mod == 3) setr(m_rm, v, z); else wm(m_a, v, z); }
/* ---- flags ---- */
static const u32 msk[3] = { 0xff, 0xffff, 0xffffffffUL }, top[3] = { 0x80, 0x8000, 0x80000000UL };
static int par(u32 v) { int x = (int)(v & 255); x ^= x >> 4; x ^= x >> 2; x ^= x >> 1; return x & 1 ? 0 : P; }
static void fl(u32 mask, u32 v) { c3.fl = (c3.fl & ~mask) | (v & mask); }
u32 szp(u32 v, int z) { return (v & msk[z] ? 0 : Z) | (v & top[z] ? S : 0) | par(v); }
u32 alu(int op, u32 a, u32 b, int z)
{
    u32 r, c = c3.fl & 1, m = msk[z], h = top[z], cy; a &= m; b &= m;
    switch (op)
    {
    case 0: c = 0;              /* and on */
    case 2: r = (a + b + c) & m; cy = r < a || (c && r == a); fl(C | O | S | Z | P | A, szp(r, z) | cy | (~(a ^ b) & (a ^ r) & h ? O : 0) | ((a ^ b ^ r) & 16)); return r;
    case 5: case 7: c = 0;
    case 3: r = (a - b - c) & m; cy = a < b || (c && a == b); fl(C | O | S | Z | P | A, szp(r, z) | cy | ((a ^ b) & (a ^ r) & h ? O : 0) | ((a ^ b ^ r) & 16)); return r;
    case 1: r = a | b; break; case 4: r = a & b; break; default: r = a ^ b; break;
    }
    fl(C | O | S | Z | P | A, szp(r, z)); return r;
}
u32 incdec(u32 a, int down, int z)
{
    u32 r = (down ? a - 1 : a + 1) & msk[z]; a &= msk[z];
    fl(O | S | Z | P | A, szp(r, z) | (down ? a == top[z] : r == top[z] ? 1 : 0) * O | ((a ^ r) & 16)); return r;
}
u32 shift(int op, u32 v, int n, int z)
{
    u32 m = msk[z], h = top[z], old; int b = 8 << z, c = (int)(c3.fl & 1), o, i, t;
    n &= 31; if (!n) return v; v &= m; old = v;
    if (op < 4)
    {
        for (i = 0; i < n; i++) switch (op)
        {
        case 0: c = v & h ? 1 : 0; v = (v << 1 | c) & m; break; case 1: c = (int)(v & 1); v = v >> 1 | (c ? h : 0); break;
        case 2: t = v & h ? 1 : 0; v = (v << 1 | c) & m; c = t; break; case 3: t = (int)(v & 1); v = v >> 1 | (c ? h : 0); c = t; break;
        }
        o = op & 1 ? (v ^ v << 1) & h ? O : 0 : ((v & h ? 1 : 0) ^ c) ? O : 0; fl(C | O, c | o); return v;
    }
    if (op == 5) { c = n <= b ? (int)(v >> (n - 1) & 1) : 0; v = n < b ? v >> n : 0; o = old & h ? O : 0; }
    else if (op == 7)
    {
        s32 s = z == 2 ? (s32)v : z ? (s32)(short)v : (s32)(s8)v;
        c = (int)(s >> (n > b ? b - 1 : n - 1) & 1); v = (u32)(n < b ? s >> n : s >> (b - 1)) & m; o = 0;
    }
    else { c = n <= b ? (int)(v >> (b - n) & 1) : 0; v = n < b ? v << n & m : 0; o = ((v & h ? 1 : 0) ^ c) ? O : 0; }
    fl(C | O | S | Z | P | A, szp(v, z) | c | o); return v;
}
/* SHLD and SHRD: v moves, w comes in */
u32 shd(int right, u32 v, u32 w, int n, int z)
{
    u32 r; int b = 8 << z, c; n &= 31; if (!n) return v; v &= msk[z]; w &= msk[z];
    if (z == 1 && n > 16) { u32 t = v; v = w; w = t; n -= 16; }
    if (right) { c = (int)(v >> (n - 1) & 1); r = n < b ? v >> n | w << (b - n) : w; } else { c = (int)(v >> (b - n) & 1); r = n < b ? v << n | w >> (b - n) : w; }
    r &= msk[z]; fl(C | O | S | Z | P | A, szp(r, z) | c | ((v ^ r) & top[z] ? O : 0)); return r;
}
int cond(int k)
{
    u32 f = c3.fl; int r = 0;
    switch (k >> 1) { case 0: r = !!(f & O); break; case 1: r = !!(f & C); break; case 2: r = !!(f & Z); break; case 3: r = !!(f & (C | Z)); break; case 4: r = !!(f & S); break; case 5: r = !!(f & P); break; case 6: r = !(f & S) != !(f & O); break; case 7: r = (f & Z) || !(f & S) != !(f & O); break; }
    return k & 1 ? !r : r;
}
/* ---- 64 bits, in two halves: hi and lo ---- */
void umul64(u32 a, u32 b, u32 *hi, u32 *lo)
{
    u32 al = a & 0xffff, ah = a >> 16, bl = b & 0xffff, bh = b >> 16, x = al * bl, y = ah * bl, w = al * bh, t = (x >> 16) + (y & 0xffff) + (w & 0xffff);
    *lo = (x & 0xffff) | t << 16; *hi = ah * bh + (y >> 16) + (w >> 16) + (t >> 16);
}
void smul64(u32 a, u32 b, u32 *hi, u32 *lo) { umul64(a, b, hi, lo); if (a >> 31) *hi -= b; if (b >> 31) *hi -= a; }
/* 0: it does not fit */
int udiv64(u32 hi, u32 lo, u32 d, u32 *q, u32 *r)
{
    int i; u32 x = 0;
    if (hi >= d) return 0;
    if (!hi) { *q = lo / d; *r = lo % d; return 1; }
    for (i = 0; i < 32; i++) { u32 t = hi >> 31; hi = hi << 1 | lo >> 31; lo <<= 1; x <<= 1; if (t || hi >= d) { hi -= d; x |= 1; } }
    *q = x; *r = hi; return 1;
}
int sdiv64(u32 hi, u32 lo, u32 d, u32 *q, u32 *r)
{
    int n = (int)(hi >> 31), m = (int)(d >> 31);
    if (n) { lo = (u32)0 - lo; hi = ~hi + (lo == 0); } if (m) d = (u32)0 - d;
    if (!udiv64(hi, lo, d, q, r)) return 0;
    if (n != m) { if (*q > 0x80000000UL) return 0; *q = (u32)0 - *q; } else if (*q > 0x7fffffffUL) return 0;
    if (n) *r = (u32)0 - *r;
    return 1;
}
/* ---- strings ---- */
static u32 xreg(int i) { return as ? c3.r[i] : c3.r[i] & 0xffff; }
static void xadd(int i, u32 d) { if (as) c3.r[i] += d; else c3.r[i] = (c3.r[i] & 0xffff0000UL) | ((c3.r[i] + d) & 0xffff); }
static void strop(int o, int s, int z)
{
    u32 d = c3.fl & 1024 ? (u32)0 - (1 << z) : 1UL << z, v; int i;
    switch (o & 0xfe)
    {
    case 0xa4: wm(c3.b[0] + xreg(7), rm(c3.b[s] + xreg(6), z), z); xadd(6, d); xadd(7, d); break;
    case 0xa6: v = rm(c3.b[s] + xreg(6), z); alu(7, v, rm(c3.b[0] + xreg(7), z), z); xadd(6, d); xadd(7, d); break;
    case 0xaa: wm(c3.b[0] + xreg(7), EAX, z); xadd(7, d); break;
    case 0xac: setr(0, rm(c3.b[s] + xreg(6), z), z); xadd(6, d); break;
    case 0xae: alu(7, EAX, rm(c3.b[0] + xreg(7), z), z); xadd(7, d); break;
    case 0x6c: for (v = 0, i = 0; i < 1 << z; i++) v |= (u32)pc_in((int)(EDX & 0xffff) + i) << (8 * i); wm(c3.b[0] + xreg(7), v, z); xadd(7, d); break;
    case 0x6e: v = rm(c3.b[s] + xreg(6), z); for (i = 0; i < 1 << z; i++) pc_out((int)(EDX & 0xffff) + i, (int)(v >> (8 * i) & 255)); xadd(6, d); break;
    }
}
/* REP MOVS and STOS at once. 0: one by one, please */
static int many(int o, int s, int z)
{
    int mov = (o & 0xfe) == 0xa4; u32 k = xreg(1), n = k << z, a, b, i; u8 *p;
    if (c3.fl & 1024 || k > 0x1000000UL || (!as && (xreg(7) + n > 0x10000UL || (mov && xreg(6) + n > 0x10000UL)))) return 0;
    b = c3.b[0] + xreg(7); a = mov ? c3.b[s] + xreg(6) : b;
    if (a >= ramsize || b >= ramsize || a + n > ramsize || b + n > ramsize) return 0;
    if (vplanar && ((b < 0xb0000UL && b + n > 0xa0000UL) || (a < 0xb0000UL && a + n > 0xa0000UL))) return 0;
    p = ram + b;
    if (mov) { if (b > a && b < a + n) return 0; memmove(p, ram + a, n); xadd(6, n); }
    else if (!z || (EAX & 0xffffff00UL >> (z == 1 ? 16 : 0)) == 0) { if (EAX & 255 && z) return 0; memset(p, (int)(EAX & 255), n); }
    else for (i = 0; i < n; i++) p[i] = (u8)(EAX >> (8 * (i & ((1 << z) - 1))));
    xadd(7, n); xadd(1, (u32)0 - k); ram_changed(b, n); return 1;
}
/* ---- flow ---- */
static void go(u32 ip) { c3.ip = os ? ip : ip & 0xffff; }
static void farto(int sel, u32 ip, int call)
{
    u16 cs = c3.s[1]; u32 back = c3.ip; int was = os;
    if (!seg386(1, sel)) { dpmi_fault(13, (u32)(sel & 0xfffc)); return; }
    if (call) { push3(cs, was); push3(back, was); }
    c3.ip = os ? ip : ip & 0xffff;
}
static void setfl(u32 v, int big) { u32 m = real ? 0x7fd5 : 0x4fd5; if (!big) m &= 0xffff; c3.fl = (c3.fl & ~m) | (v & m) | 2; }
static void realint(int n) { push3(c3.fl, 0); push3(c3.s[1], 0); push3(c3.ip, 0); c3.fl &= ~0x300UL; c3.ip = (u32)rdw((u32)n * 4); seg386(1, rdw((u32)n * 4 + 2)); }
void int386(int n) { if (real) realint(n); else dpmi_int(n); }
static u32 ip0;
void fault386(int n, u32 err) { c3.ip = ip0; if (real) realint(n); else dpmi_fault(n, err); }

static void two(void)           /* 0F ... */
{
    u16 g; int o = (int)f8(), z = os ? 2 : 1, n, r; u32 v, t, a;
    if (o >= 0x80 && o < 0x90) { v = os ? f32() : SX16(f16()); if (cond(o & 15)) go(c3.ip + v); return; }
    if (o >= 0x90 && o < 0xa0) { modrm(); pe((u32)cond(o & 15), 0); return; }
    if (o >= 0xc8 && o < 0xd0) { v = c3.r[o & 7]; if (!os) setr(o & 7, 0, 1); else c3.r[o & 7] = v >> 24 | (v >> 8 & 0xff00) | (v << 8 & 0xff0000UL) | v << 24; return; }
    switch (o)
    {
    case 0xff: n = (int)f8(); if (n >= 0x40 && n < 0x50) { dpmi_trap(n); return; } break;
    case 0x00: modrm(); if (m_reg == 4 || m_reg == 5) { v = ge(1); if (dpmi_seg((int)v, &t, &g)) c3.fl |= Z; else c3.fl &= ~(u32)Z; return; } if (m_reg < 2) { pe(0, 1); return; } break;
    case 0x01: modrm(); if (m_reg == 4) { pe(real ? 0xfff0 : 0xfff1, 1); return; } if (m_reg == 6) return; if (m_reg < 2) { wm(m_a, 0xffff, 1); wm(m_a + 2, 0, 2); return; } break;
    case 0x02: case 0x03: modrm(); v = ge(1) & 0xffff; if (real || !dpmi_seg((int)v, &t, &g)) { c3.fl &= ~(u32)Z; return; } c3.fl |= Z; setr(m_reg, o == 2 ? (u32)dpmi_rights((int)v) << 8 : dpmi_limit((int)v), z); return;
    case 0x06: case 0x08: case 0x09: return;
    case 0x20: modrm(); c3.r[m_rm] = m_reg ? 0 : real ? 0x10 : 0x11; return; case 0x22: modrm(); return;
    case 0x21: modrm(); c3.r[m_rm] = 0; return; case 0x23: modrm(); return;
    case 0xa0: case 0xa8: push3(c3.s[o == 0xa0 ? 4 : 5], os); return;
    case 0xa1: case 0xa9: t = ESP; v = pop3(os); if (!seg386(o == 0xa1 ? 4 : 5, (int)(v & 0xffff))) { ESP = t; fault386(13, v & 0xfffc); } return;
    case 0xa4: case 0xac: modrm(); v = ge(z); n = (int)f8(); pe(shd(o == 0xac, v, getr(m_reg, z), n, z), z); return;
    case 0xa5: case 0xad: modrm(); v = ge(z); if (ECX & 31) pe(shd(o == 0xad, v, getr(m_reg, z), (int)(ECX & 31), z), z); return;
    case 0xa3: case 0xab: case 0xb3: case 0xbb: case 0xba:
        modrm(); if (o == 0xba) { if (m_reg < 4) break; t = 0; r = m_reg & 3; } else { r = o >> 3 & 3; t = getr(m_reg, z); if (m_mod != 3) m_a += (u32)((z == 2 ? (s32)t : (s32)(short)t) >> (z + 3)) << z; }
        v = ge(z); if (o == 0xba) t = f8(); t &= (8 << z) - 1; fl(C, v >> t & 1);
        if (r) { a = 1UL << t; pe(r == 1 ? v | a : r == 2 ? v & ~a : v ^ a, z); } return;
    case 0xaf: { s32 x, y; modrm(); v = ge(z); t = getr(m_reg, z); if (z == 1) { x = (s32)(short)v * (s32)(short)t; setr(m_reg, (u32)x, 1); y = x != (s32)(short)x; } else { u32 h, l; smul64(v, t, &h, &l); c3.r[m_reg] = l; y = h != (l >> 31 ? 0xffffffffUL : 0); } fl(C | O, y ? C | O : 0); return; }
    case 0xb0: case 0xb1: modrm(); if (o == 0xb0) z = 0; v = ge(z); alu(7, EAX, v, z); if (c3.fl & Z) pe(getr(m_reg, z), z); else setr(0, v, z); return;
    case 0xb2: case 0xb4: case 0xb5: modrm(); if (m_mod == 3) break; v = rm(m_a, z); if (!seg386(o & 7, rw_(m_a + (1 << z)))) { fault386(13, 0); return; } setr(m_reg, v, z); return;
    case 0xb6: case 0xb7: modrm(); setr(m_reg, ge(o & 1), z); return;
    case 0xbe: modrm(); v = ge(0); setr(m_reg, SX8(v), z); return; case 0xbf: modrm(); v = ge(1); setr(m_reg, SX16(v), z); return;
    case 0xbc: modrm(); v = ge(z); if (!v) { fl(Z, Z); return; } for (n = 0; !(v >> n & 1); n++) ; fl(Z, 0); setr(m_reg, (u32)n, z); return;
    case 0xbd: modrm(); v = ge(z); if (!v) { fl(Z, Z); return; } for (n = 31; !(v >> n & 1); n--) ; fl(Z, 0); setr(m_reg, (u32)n, z); return;
    case 0xc0: case 0xc1: modrm(); if (o == 0xc0) z = 0; v = ge(z); t = getr(m_reg, z); a = alu(0, v, t, z); setr(m_reg, v, z); pe(a, z); return;
    }
    fault386(6, 0);
}
static void step(void)
{
    int o, rep = 0, w, z, n; u32 v, t; ip0 = c3.ip; ovr = -1; os = as = real ? 0 : c3.big;
    for (;;)
    {
        o = (int)f8();
        switch (o)
        {
        case 0x26: ovr = 0; continue; case 0x2e: ovr = 1; continue; case 0x36: ovr = 2; continue; case 0x3e: ovr = 3; continue; case 0x64: ovr = 4; continue; case 0x65: ovr = 5; continue;
        case 0x66: os = real ? 1 : !c3.big; continue; case 0x67: as = real ? 1 : !c3.big; continue; case 0xf2: case 0xf3: rep = o; continue; case 0xf0: continue;
        }
        break;
    }
    w = o & 1; z = w ? os ? 2 : 1 : 0;
    if (o < 0x40 && (o & 7) < 6)
    {
        int op = o >> 3 & 7;
        switch (o & 7)
        {
        case 0: case 1: modrm(); t = ge(z); v = alu(op, t, getr(m_reg, z), z); if (op != 7) pe(v, z); break;
        case 2: case 3: modrm(); v = alu(op, getr(m_reg, z), ge(z), z); if (op != 7) setr(m_reg, v, z); break;
        case 4: case 5: v = alu(op, EAX, fimm(z), z); if (op != 7) setr(0, v, z); break;
        }
        return;
    }
    n = o & 7;
    if (o >= 0x40 && o < 0x50) { z = os ? 2 : 1; setr(n, incdec(c3.r[n], o & 8, z), z); return; }
    if (o >= 0x50 && o < 0x58) { push3(c3.r[n], os); return; }
    if (o >= 0x58 && o < 0x60) { v = pop3(os); setr(n, v, os ? 2 : 1); return; }
    if (o >= 0x70 && o < 0x80) { v = f8(); if (cond(o & 15)) go(c3.ip + SX8(v)); return; }
    if (o >= 0xb0 && o < 0xb8) { setr(n, f8(), 0); return; }
    if (o >= 0xb8 && o < 0xc0) { setr(n, fimm(os ? 2 : 1), os ? 2 : 1); return; }
    if (o >= 0x91 && o < 0x98) { z = os ? 2 : 1; v = getr(0, z); setr(0, getr(n, z), z); setr(n, v, z); return; }
    switch (o)
    {
    case 0x06: case 0x0e: case 0x16: case 0x1e: push3(c3.s[o >> 3], os); break;
    case 0x07: case 0x17: case 0x1f: t = ESP; v = pop3(os); if (!seg386(o >> 3, (int)(v & 0xffff))) { ESP = t; fault386(13, v & 0xfffc); } break;
    case 0x0f: two(); break;
    case 0x27: case 0x2f: { u32 al = EAX & 255, c = c3.fl & 1, a = 0, old = al, s = o == 0x2f ? (u32)-6 : 6; if ((al & 15) > 9 || c3.fl & A) { al += s; a = A; } if (old > 0x99 || c) { al += s * 16; c = 1; } else c = o == 0x2f && a && old < 6; setr(0, al, 0); fl(C | A | S | Z | P, szp(al, 0) | c | a); break; }
    case 0x37: case 0x3f: { u32 ax = EAX & 0xffff; if ((ax & 15) > 9 || c3.fl & A) { ax = o == 0x37 ? ax + 0x106 : ax - 0x106; fl(C | A, C | A); } else fl(C | A, 0); setr(0, ax & 0xff0f, 1); break; }
    case 0x60: t = ESP; for (n = 0; n < 8; n++) push3(n == 4 ? t : c3.r[n], os); break;
    case 0x61: for (n = 7; n >= 0; n--) { v = pop3(os); if (n != 4) setr(n, v, os ? 2 : 1); } break;
    case 0x62: { s32 lo, hi, i; modrm(); z = os ? 2 : 1; lo = (s32)rm(m_a, z); hi = (s32)rm(m_a + (1 << z), z); i = (s32)getr(m_reg, z); if (z == 1) { lo = (short)lo; hi = (short)hi; i = (short)i; } if (i < lo || i > hi) fault386(5, 0); break; }
    case 0x63: modrm(); if (real) { fault386(6, 0); break; } v = ge(1); if ((v & 3) < (getr(m_reg, 1) & 3)) { pe((v & ~3UL) | (getr(m_reg, 1) & 3), 1); fl(Z, Z); } else fl(Z, 0); break;
    case 0x68: push3(fimm(os ? 2 : 1), os); break; case 0x6a: v = f8(); push3(SX8(v), os); break;
    case 0x69: case 0x6b:
        modrm(); z = os ? 2 : 1; v = ge(z); if (o == 0x69) t = fimm(z); else { t = f8(); t = SX8(t); }
        if (z == 1) { s32 x = (s32)(short)v * (s32)(short)t; setr(m_reg, (u32)x, 1); fl(C | O, x != (s32)(short)x ? C | O : 0); } else { u32 h, l; smul64(v, t, &h, &l); c3.r[m_reg] = l; fl(C | O, h != (l >> 31 ? 0xffffffffUL : 0) ? C | O : 0); } break;
    case 0x6c: case 0x6d: case 0x6e: case 0x6f: case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf:
        n = ovr >= 0 ? ovr : 3; if (!rep) { strop(o, n, z); break; }
        if (((o & 0xfe) == 0xa4 || (o & 0xfe) == 0xaa) && xreg(1) && many(o, n, z)) break;
        while (xreg(1)) { strop(o, n, z); xadd(1, (u32)-1); if ((o & 0xf6) == 0xa6 && !(c3.fl & Z) == (rep == 0xf3)) break; } break;
    case 0x80: case 0x82: modrm(); t = ge(0); v = alu(m_reg, t, f8(), 0); if (m_reg != 7) pe(v, 0); break;
    case 0x81: modrm(); t = ge(z); v = alu(m_reg, t, fimm(z), z); if (m_reg != 7) pe(v, z); break;
    case 0x83: modrm(); t = ge(z); v = f8(); v = alu(m_reg, t, SX8(v), z); if (m_reg != 7) pe(v, z); break;
    case 0x84: case 0x85: modrm(); alu(4, ge(z), getr(m_reg, z), z); break;
    case 0x86: case 0x87: modrm(); v = ge(z); pe(getr(m_reg, z), z); setr(m_reg, v, z); break;
    case 0x88: case 0x89: modrm(); pe(getr(m_reg, z), z); break; case 0x8a: case 0x8b: modrm(); setr(m_reg, ge(z), z); break;
    case 0x8c: modrm(); if (m_reg > 5) { fault386(6, 0); break; } if (m_mod == 3) setr(m_rm, c3.s[m_reg], os ? 2 : 1); else wm(m_a, c3.s[m_reg], 1); break;
    case 0x8e: modrm(); v = ge(1); if (m_reg > 5 || m_reg == 1) fault386(6, 0); else if (!seg386(m_reg, (int)(v & 0xffff))) fault386(13, v & 0xfffc); break;
    case 0x8d: modrm(); setr(m_reg, m_off, os ? 2 : 1); break;
    case 0x8f: v = pop3(os); modrm(); pe(v, os ? 2 : 1); break;
    case 0x90: break;
    case 0x98: if (os) EAX = SX16(EAX); else setr(0, SX8(EAX), 1); break; case 0x99: if (os) EDX = EAX >> 31 ? 0xffffffffUL : 0; else setr(2, EAX & 0x8000 ? 0xffff : 0, 1); break;
    case 0x9a: v = fimm(os ? 2 : 1); n = (int)f16(); farto(n, v, 1); break; case 0xea: v = fimm(os ? 2 : 1); n = (int)f16(); farto(n, v, 0); break;
    case 0x9b: break; case 0x9c: push3((c3.fl & (real ? 0x7fd5 : 0x4fd5)) | 2 | (real ? 0 : 0x3000), os); break; case 0x9d: setfl(pop3(os), os); break;
    case 0x9e: fl(0xd5, EAX >> 8); break; case 0x9f: setr(4, (c3.fl & 0xd5) | 2, 0); break;
    case 0xa0: case 0xa1: v = fimm(as ? 2 : 1); setr(0, rm(c3.b[ovr >= 0 ? ovr : 3] + v, z), z); break;
    case 0xa2: case 0xa3: v = fimm(as ? 2 : 1); wm(c3.b[ovr >= 0 ? ovr : 3] + v, EAX, z); break;
    case 0xa8: case 0xa9: alu(4, EAX, fimm(z), z); break;
    case 0xc0: case 0xc1: modrm(); t = ge(z); pe(shift(m_reg, t, (int)f8(), z), z); break;
    case 0xd0: case 0xd1: modrm(); pe(shift(m_reg, ge(z), 1, z), z); break; case 0xd2: case 0xd3: modrm(); pe(shift(m_reg, ge(z), (int)(ECX & 31), z), z); break;
    case 0xc2: v = f16(); t = pop3(os); addsp(v); go(t); break; case 0xc3: go(pop3(os)); break;
    case 0xc4: case 0xc5: modrm(); if (m_mod == 3) { fault386(6, 0); break; } z = os ? 2 : 1; v = rm(m_a, z); n = rw_(m_a + (1 << z)); if (!seg386(o == 0xc4 ? 0 : 3, n)) { fault386(13, (u32)(n & 0xfffc)); break; } setr(m_reg, v, z); break;
    case 0xc6: case 0xc7: modrm(); pe(fimm(z), z); break;
    case 0xc8: { u32 k = f16(), f; int l = (int)(f8() & 31), i; push3(EBP, os); f = ESP; if (l) { for (i = 1; i < l; i++) { setr(5, EBP - (os ? 4 : 2), c3.sbig ? 2 : 1); push3(rm(c3.b[2] + (c3.sbig ? EBP : EBP & 0xffff), os ? 2 : 1), os); } push3(f, os); } setr(5, f, c3.sbig ? 2 : 1); addsp((u32)0 - k); break; }
    case 0xc9: if (c3.sbig) ESP = EBP; else setr(4, EBP, 1); v = pop3(os); setr(5, v, os ? 2 : 1); break;
    case 0xca: case 0xcb: v = o == 0xca ? f16() : 0; t = pop3(os); n = (int)(pop3(os) & 0xffff); if (!seg386(1, n)) { fault386(13, (u32)(n & 0xfffc)); break; } addsp(v); go(t); break;
    case 0xcc: int386(3); break; case 0xcd: int386((int)f8()); break; case 0xce: if (c3.fl & O) int386(4); break;
    case 0xcf: t = pop3(os); n = (int)(pop3(os) & 0xffff); v = pop3(os); if (!seg386(1, n)) { fault386(13, (u32)(n & 0xfffc)); break; } go(t); setfl(v, os); break;
    case 0xd4: v = f8(); if (!v) { fault386(0, 0); break; } t = EAX & 255; t = (t / v) << 8 | t % v; setr(0, t, 1); fl(S | Z | P, szp(t, 0)); break;
    case 0xd5: v = f8(); t = ((EAX & 255) + (EAX >> 8 & 255) * v) & 255; setr(0, t, 1); fl(S | Z | P, szp(t, 0)); break;
    case 0xd6: setr(0, c3.fl & 1 ? 255 : 0, 0); break; case 0xd7: setr(0, (u32)rb_(c3.b[ovr >= 0 ? ovr : 3] + (as ? EBX + (EAX & 255) : (EBX + (EAX & 255)) & 0xffff)), 0); break;
    case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf: modrm(); if (!fpu_op(o, m_mod << 6 | m_reg << 3 | m_rm, m_a)) fault386(6, 0); break;
    case 0xe0: case 0xe1: case 0xe2: v = f8(); xadd(1, (u32)-1); if (xreg(1) && (o == 0xe2 || !(c3.fl & Z) == (o == 0xe0))) go(c3.ip + SX8(v)); break; case 0xe3: v = f8(); if (!xreg(1)) go(c3.ip + SX8(v)); break;
    case 0xe4: case 0xe5: case 0xec: case 0xed: n = o < 0xe8 ? (int)f8() : (int)(EDX & 0xffff); for (v = 0, t = 0; t < 1 << z; t++) v |= (u32)pc_in(n + (int)t) << (8 * t); setr(0, v, z); break;
    case 0xe6: case 0xe7: case 0xee: case 0xef: n = o < 0xe8 ? (int)f8() : (int)(EDX & 0xffff); for (t = 0; t < 1 << z; t++) pc_out(n + (int)t, (int)(EAX >> (8 * t) & 255)); break;
    case 0xe8: v = os ? f32() : SX16(f16()); push3(c3.ip, os); go(c3.ip + v); break; case 0xe9: v = os ? f32() : SX16(f16()); go(c3.ip + v); break; case 0xeb: v = f8(); go(c3.ip + SX8(v)); break;
    case 0xf4: halted = 1; break; case 0xf5: c3.fl ^= C; break; case 0xf8: fl(C, 0); break; case 0xf9: fl(C, 1); break; case 0xfa: c3.fl &= ~512UL; break; case 0xfb: c3.fl |= 512; break; case 0xfc: c3.fl &= ~1024UL; break; case 0xfd: c3.fl |= 1024; break;
    case 0xf6: case 0xf7:
        modrm(); v = ge(z);
        switch (m_reg)
        {
        case 0: case 1: alu(4, v, fimm(z), z); break; case 2: pe(~v, z); break; case 3: pe(alu(5, 0, v, z), z); break;
        case 4: if (z == 2) { umul64(EAX, v, &EDX, &t); EAX = t; fl(C | O, EDX ? C | O : 0); } else if (z) { t = (EAX & 0xffff) * v; setr(0, t, 1); setr(2, t >> 16, 1); fl(C | O, t >> 16 ? C | O : 0); } else { t = (EAX & 255) * v; setr(0, t, 1); fl(C | O, t > 255 ? C | O : 0); } break;
        case 5: if (z == 2) { smul64(EAX, v, &EDX, &t); EAX = t; fl(C | O, EDX != (t >> 31 ? 0xffffffffUL : 0) ? C | O : 0); } else { s32 x = z ? (s32)(short)EAX * (s32)(short)v : (s32)(s8)EAX * (s32)(s8)v; setr(0, (u32)x, 1); if (z) setr(2, (u32)x >> 16, 1); fl(C | O, x != (z ? (s32)(short)x : (s32)(s8)x) ? C | O : 0); } break;
        case 6: { u32 q, r; if (z == 2 ? !udiv64(EDX, EAX, v, &q, &r) : 0) { fault386(0, 0); break; } if (z == 2) { EAX = q; EDX = r; break; } t = z ? (EDX & 0xffff) << 16 | (EAX & 0xffff) : EAX & 0xffff; if (!v || t / v > msk[z]) { fault386(0, 0); break; } q = t / v; r = t % v; if (z) { setr(0, q, 1); setr(2, r, 1); } else setr(0, q | r << 8, 1); break; }
        case 7: { u32 q, r; if (z == 2) { if (!v || !sdiv64(EDX, EAX, v, &q, &r)) { fault386(0, 0); break; } EAX = q; EDX = r; break; }
            { s32 a = z ? (s32)((EDX & 0xffff) << 16 | (EAX & 0xffff)) : (s32)(short)EAX, b = z ? (s32)(short)v : (s32)(s8)v, l = z ? 32767 : 127; if (!b || (b == -1 && a <= -l - 1 && a < -l) || a / b > l || a / b < -l - 1) { fault386(0, 0); break; } q = (u32)(a / b); r = (u32)(a % b); if (z) { setr(0, q, 1); setr(2, r, 1); } else setr(0, (q & 255) | (r & 255) << 8, 1); } break; }
        } break;
    case 0xfe: modrm(); if (m_reg > 1) { fault386(6, 0); break; } pe(incdec(ge(0), m_reg, 0), 0); break;
    case 0xff:
        modrm(); z = os ? 2 : 1;
        switch (m_reg)
        {
        case 0: case 1: pe(incdec(ge(z), m_reg, z), z); break; case 2: v = ge(z); push3(c3.ip, os); go(v); break; case 4: go(ge(z)); break; case 6: push3(ge(z), os); break;
        case 3: case 5: if (m_mod == 3) { fault386(6, 0); break; } v = rm(m_a, z); farto(rw_(m_a + (1 << z)), v, m_reg == 3); break;
        case 7: fault386(6, 0); break;
        } break;
    default: fault386(6, 0); break;
    }
}
void step386(void) { real = 0; step(); }
/* an instruction of real mode, from and to cpu */
void real386(void)
{
    int i;
    for (i = 0; i < 8; i++) c3.r[i] = (u32)hi16[i] << 16 | (cpu.r[i] & 0xffff);
    for (i = 0; i < 4; i++) { c3.s[i] = cpu.s[i]; c3.b[i] = (u32)cpu.s[i] << 4; }
    c3.s[4] = fs16; c3.s[5] = gs16; c3.b[4] = (u32)fs16 << 4; c3.b[5] = (u32)gs16 << 4;
    c3.ip = cpu.ip; c3.fl = cpu.fl; c3.big = c3.sbig = 0; real = 1; step(); real = 0;
    for (i = 0; i < 8; i++) { cpu.r[i] = c3.r[i] & 0xffff; hi16[i] = (u16)(c3.r[i] >> 16); }
    for (i = 0; i < 4; i++) cpu.s[i] = c3.s[i];
    fs16 = c3.s[4]; gs16 = c3.s[5]; cpu.ip = (u16)c3.ip; cpu.fl = (u16)((c3.fl & 0xfd5) | 2);
}
