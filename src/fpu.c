/* Doze: the 387. It counts with 64 bits, not 80, which is enough for all but the last digits.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "pm.h"
#include <math.h>
typedef union { double d; u32 l[2]; } DBL;
typedef union { float f; u32 l; } FLT;
#ifdef HOST
#define HI 1
#define LO 0
#else
#define HI 0
#define LO 1
#endif
#ifdef HOST
extern u8 cpu64;
#endif
u8 fpu16;                       /* the environment is that of code with 16 bits */
static double st[8]; static u8 used[8]; static int tp, sw; static int cw = 0x37f;
#define ST(i) st[(tp + (i)) & 7]
#define PI 3.14159265358979323846
#define LN2 0.693147180559945309417
void fpu_reset(void) { int i; for (i = 0; i < 8; i++) { used[i] = 0; st[i] = 0; } tp = sw = 0; cw = 0x37f; }
static void push(double v) { tp = (tp - 1) & 7; st[tp] = v; used[tp] = 1; }
static double pop(void) { double v = st[tp]; used[tp] = 0; tp = (tp + 1) & 7; return v; }
static double mk(u32 hi, u32 lo) { DBL x; x.l[HI] = hi; x.l[LO] = lo; return x.d; }
#define INF mk(0x7ff00000UL, 0)
#define NAN_ mk(0xfff80000UL, 0)
static int bad(double v) { DBL x; x.d = v; return (x.l[HI] & 0x7ff00000UL) == 0x7ff00000UL; }
static int isnan_(double v) { DBL x; x.d = v; return (x.l[HI] & 0x7ff00000UL) == 0x7ff00000UL && (x.l[HI] & 0xfffffUL || x.l[LO]); }
/* a number of 64 bits, with its sign */
static double from64(u32 hi, u32 lo)
{
    int neg = (int)(hi >> 31), e = 1086; u32 rest;
    if (neg) { lo = (u32)0 - lo; hi = ~hi + (lo == 0); }
    if (!hi && !lo) return 0;
    if (!hi) { hi = lo; lo = 0; e -= 32; }
    while (!(hi & 0x80000000UL)) { hi = hi << 1 | lo >> 31; lo <<= 1; e--; }
    rest = lo & 0x7ff; lo = lo >> 11 | hi << 21; hi >>= 11;
    if (rest > 0x400 || (rest == 0x400 && lo & 1)) { lo++; if (!lo) { hi++; if (hi & 0x200000UL) { hi >>= 1; e++; } } }
    return mk((u32)neg << 31 | (u32)e << 20 | (hi & 0xfffffUL), lo);
}
/* rounded as the control word says: rc 0 near, 1 down, 2 up, 3 to 0. 0: does not fit into 64 bits */
static int to64(double v, u32 *h, u32 *l)
{
    DBL x; int e, neg, k, rc = cw >> 10 & 3; u32 hi, lo, half = 0, rest = 0;
    x.d = v; hi = x.l[HI]; lo = x.l[LO]; neg = (int)(hi >> 31); e = (int)(hi >> 20 & 0x7ff) - 1075; hi = (hi & 0xfffffUL) | 0x100000UL;
    if (e == -1075) { if (hi == 0x100000UL && !lo) { *h = *l = 0; return 1; } hi = 0; lo = 1; e = -60; }
    if (e > 10) { *h = 0x80000000UL; *l = 0; return neg && e == 11 && hi == 0x100000UL && !lo; }
    if (e > 0) { hi = hi << e | lo >> (32 - e); lo <<= e; }
    else if (e < 0)
    {
        k = -e; if (k > 60) k = 60;
        while (k--) { rest |= half; half = lo & 1; lo = lo >> 1 | hi << 31; hi >>= 1; }
        if (rc == 0 ? half && (rest || lo & 1) : rc == 1 ? neg && (half | rest) : rc == 2 ? !neg && (half | rest) : 0) { lo++; if (!lo) hi++; }
    }
    if (neg) { lo = (u32)0 - lo; hi = ~hi + (lo == 0); }
    *h = hi; *l = lo; return 1;
}
static double rnd(double v) { u32 h, l; DBL x; double r; x.d = v; if ((int)(x.l[HI] >> 20 & 0x7ff) >= 1075) return v; to64(v, &h, &l); r = from64(h, l); if (r == 0 && x.l[HI] >> 31) r = mk(0x80000000UL, 0); return r; }
static double ldf(u32 a) { FLT x; x.l = rl(a); return (double)x.f; }
static void stf(u32 a, double v)                /* a float: with its rounding, and by hand, for the ends of the range */
{
    DBL x; u32 hi, lo, m, s; int e, k; x.d = v; hi = x.l[HI]; lo = x.l[LO]; s = hi & 0x80000000UL; e = (int)(hi >> 20 & 0x7ff); hi &= 0xfffffUL;
    if (e == 0x7ff) { wl(a, s | 0x7f800000UL | hi << 3 | lo >> 29 | (hi || lo ? 0x400000UL : 0)); return; }
    if (e < 850) { lo |= hi | (u32)e; k = cw >> 10 & 3; wl(a, s | (lo && k == (s ? 1 : 2))); return; }
    hi |= 0x100000UL; m = hi << 3 | lo >> 29; lo <<= 3; e -= 896;          /* m: 24 bits */
    if (e <= 0) { for (k = e; k < 1 && k > -30; k++) { lo = (lo >> 1) | (lo & 1) | (m & 1) << 31; m >>= 1; } e = 0; }
    else m &= 0x7fffffUL;
    m |= (u32)e << 23; if (e == 0) m &= 0xffffffUL;
    k = cw >> 10 & 3; if (k == 0 ? lo > 0x80000000UL || (lo == 0x80000000UL && m & 1) : lo && k == (s ? 1 : 2)) m++;
    if (e > 254) m = k == 3 || k == (s ? 2 : 1) ? 0x7f7fffffUL : 0x7f800000UL;
    wl(a, s | m);
}
static double ldd(u32 a) { return mk(rl(a + 4), rl(a)); }
static void std_(u32 a, double v) { DBL x; x.d = v; wl(a, x.l[LO]); wl(a + 4, x.l[HI]); }
static double ldx(u32 a)
{
    u32 lo = rl(a), hi = rl(a + 4), rest; int e = rw_(a + 8), s = e >> 15 & 1; e &= 0x7fff;
    if (e == 0x7fff) return mk((u32)s << 31 | 0x7ff00000UL | (hi << 1 >> 12), lo >> 11 | hi << 21);
    if (!hi && !lo) return mk((u32)s << 31, 0);
    e += 1023 - 16383; if (e <= 0) return mk((u32)s << 31, 0); if (e > 2046) return mk((u32)s << 31 | 0x7ff00000UL, 0);
    rest = lo & 0x7ff; lo = lo >> 11 | hi << 21; hi = (hi >> 11 & 0xfffffUL) | (u32)e << 20;
    if (rest > 0x400 || (rest == 0x400 && lo & 1)) { lo++; if (!lo) hi++; }
    return mk((u32)s << 31 | hi, lo);
}
static void stx(u32 a, double v)
{
    DBL x; u32 hi, lo; int e, s; x.d = v; hi = x.l[HI]; lo = x.l[LO]; s = (int)(hi >> 31); e = (int)(hi >> 20 & 0x7ff); hi &= 0xfffffUL;
    if (e == 0x7ff) e = 0x7fff; else if (!e && !hi && !lo) { wl(a, 0); wl(a + 4, 0); ww_(a + 8, s << 15); return; }
    else if (!e) { e = 1 + 16383 - 1023; while (!(hi & 0x100000UL)) { hi = hi << 1 | lo >> 31; lo <<= 1; e--; } } else e += 16383 - 1023;
    hi |= 0x100000UL; wl(a, lo << 11); wl(a + 4, hi << 11 | lo >> 21); ww_(a + 8, s << 15 | e);
}
static void cmp(double a, double b)
{
    sw &= ~0x4500; if (isnan_(a) || isnan_(b)) sw |= 0x4500; else if (a < b) sw |= 0x100; else if (a == b) sw |= 0x4000;
}
static double div_(double a, double b)
{
    DBL x, y; x.d = a; y.d = b;
    if (b == 0) { if (a == 0 || isnan_(a)) return NAN_; sw |= 4; return mk(((x.l[HI] ^ y.l[HI]) & 0x80000000UL) | 0x7ff00000UL, 0); }
    return a / b;
}
static double arith(int op, double a, double b)
{
    switch (op) { case 0: return a + b; case 1: return a * b; case 4: return a - b; case 5: return b - a; case 6: return div_(a, b); case 7: return div_(b, a); }
    return a;
}
static double prem(double a, double b, int near)        /* and the low bits of the quotient */
{
    double q; u32 h = 0, l = 0; int was = cw;
    sw &= ~0x4700; if (b == 0 || bad(a) || isnan_(b)) return NAN_; if (bad(b)) return a;
    q = a / b; if (fabs(q) >= 4e9) { double k = 1; while (fabs(q / k) >= 1e9) k *= 1024; cw |= 0xc00; q = rnd(q / k); cw = was; sw |= 0x400; return a - q * k * b; }
    cw = near ? cw & ~0xc00 : cw | 0xc00; q = rnd(q); to64(q < 0 ? -q : q, &h, &l); cw = was;
    if (l & 1) sw |= 0x200; if (l & 2) sw |= 0x4000; if (l & 4) sw |= 0x100;
    return a - q * b;
}
static int tags(void) { int i, t = 0; for (i = 0; i < 8; i++) t |= (used[i] ? st[i] == 0 ? 1 : bad(st[i]) ? 2 : 0 : 3) << (2 * i); return t; }
static void status(void) { sw = (sw & ~0x3800) | tp << 11; }
static double ipow(double x, int n) { double r = 1; if (n < 0) { x = 1 / x; n = -n; } while (n) { if (n & 1) r *= x; x *= x; n >>= 1; } return r; }
static double scale(double x, int n) { while (n > 1000) { x *= ipow(2, 1000); n -= 1000; if (bad(x)) return x; } while (n < -1000) { x *= ipow(2, -1000); n += 1000; if (x == 0) return x; } return x * ipow(2, n); }
int fpu_op(int op, int m, u32 a)
{
    int mod = m >> 6, r = m >> 3 & 7, i = m & 7, k; double v, w; u32 h, l; DBL x;
    op &= 7;
    if (mod != 3)
    {
        switch (op)
        {
        case 0: case 4: case 2: case 6:
            v = op == 0 ? ldf(a) : op == 4 ? ldd(a) : op == 2 ? (double)(s32)rl(a) : (double)(short)rw_(a);
            if (r == 2 || r == 3) { cmp(ST(0), v); if (r == 3) pop(); } else ST(0) = arith(r, ST(0), v);
            return 1;
        case 1:
            switch (r)
            {
            case 0: push(ldf(a)); return 1; case 2: case 3: stf(a, ST(0)); if (r == 3) pop(); return 1;
            case 4: if (fpu16) { cw = rw_(a); sw = rw_(a + 2); k = rw_(a + 4); } else { cw = rw_(a); sw = rw_(a + 4); k = rw_(a + 8); } tp = sw >> 11 & 7; for (i = 0; i < 8; i++) used[i] = (k >> (2 * i) & 3) != 3; return 1;
            case 5: cw = rw_(a); return 1;
            case 6: status(); if (fpu16) { ww_(a, cw); ww_(a + 2, sw); ww_(a + 4, tags()); for (i = 6; i < 14; i += 2) ww_(a + i, 0); cw |= 0x3f; return 1; } wl(a, 0xffff0000UL | cw); wl(a + 4, 0xffff0000UL | sw); wl(a + 8, 0xffff0000UL | tags()); for (i = 12; i < 28; i += 4) wl(a + i, 0); cw |= 0x3f; return 1;
            case 7: ww_(a, cw); return 1;
            }
            return 0;
        case 3:
            switch (r)
            {
            case 0: push((double)(s32)rl(a)); return 1;
            case 2: case 3: case 1: k = cw; if (r == 1) cw |= 0xc00; if (!to64(ST(0), &h, &l) || h != (l >> 31 ? 0xffffffffUL : 0)) { l = 0x80000000UL; sw |= 1; } cw = k; wl(a, l); if (r != 2) pop(); return 1;
            case 5: push(ldx(a)); return 1; case 7: stx(a, ST(0)); pop(); return 1;
            }
            return 0;
        case 5:
            switch (r)
            {
            case 0: push(ldd(a)); return 1; case 2: case 3: std_(a, ST(0)); if (r == 3) pop(); return 1;
            case 1: k = cw; cw |= 0xc00; if (!to64(ST(0), &h, &l)) sw |= 1; cw = k; wl(a, l); wl(a + 4, h); pop(); return 1;
            case 4: fpu_op(0xd9, 0x20, a); if (fpu16) a -= 14; for (i = 0; i < 8; i++) ST(i) = ldx(a + 28 + 10 * i); return 1;
            case 6: fpu_op(0xd9, 0x30, a); if (fpu16) a -= 14; for (i = 0; i < 8; i++) stx(a + 28 + 10 * i, ST(i)); fpu_reset(); return 1;
            case 7: status(); ww_(a, sw); return 1;
            }
            return 0;
        case 7:
            switch (r)
            {
            case 0: push((double)(short)rw_(a)); return 1;
            case 2: case 3: case 1: k = cw; if (r == 1) cw |= 0xc00; if (!to64(ST(0), &h, &l) || h != (l >> 31 ? 0xffffffffUL : 0) || (s32)l != (s32)(short)l) { l = 0x8000; sw |= 1; } cw = k; ww_(a, (int)(l & 0xffff)); if (r != 2) pop(); return 1;
            case 4: v = 0; for (i = 8; i >= 0; i--) { k = rb_(a + i); v = v * 100 + (k >> 4) * 10 + (k & 15); } if (rb_(a + 9) & 128) v = -v; push(v); return 1;
            case 5: push(from64(rl(a + 4), rl(a))); return 1;
            case 6: v = rnd(ST(0)); wb_(a + 9, v < 0 ? 128 : 0); if (v < 0) v = -v; for (i = 0; i < 9; i++) { int was = cw; cw |= 0xc00; w = rnd(v / 100); cw = was; k = (int)(v - w * 100); wb_(a + i, k / 10 << 4 | k % 10); v = w; } pop(); return 1;
            case 7: if (!to64(ST(0), &h, &l)) sw |= 1; wl(a, l); wl(a + 4, h); pop(); return 1;
            }
            return 0;
        }
        return 0;
    }
#ifdef HOST
    if (cpu64 && op >= 2 && ((op == 2 || op == 3) ? r < 4 || (op == 3 && r < 7 && r > 4) : op == 7 && (r == 5 || r == 6)))     /* since the Pentium Pro: FCMOVcc, FCOMI */
    {
        if (r < 4)
        {
            k = r == 0 ? c3.fl & 1 : r == 1 ? c3.fl & 0x40 : r == 2 ? c3.fl & 0x41 : c3.fl & 4;
            if (!k == (op == 3)) ST(0) = ST(i);
            return 1;
        }
        cmp(ST(0), ST(i));
        c3.fl = (c3.fl & ~0x8d5UL) | (sw >> 8 & 0x45);
        if (op == 7) pop();
        return 1;
    }
#endif
    switch (op)
    {
    case 0: if (r == 2 || r == 3) { cmp(ST(0), ST(i)); if (r == 3) pop(); } else ST(0) = arith(r, ST(0), ST(i)); return 1;
    case 4: case 6:
        if (op == 6 && r == 3) { if (i != 1) return 0; cmp(ST(0), ST(1)); pop(); pop(); return 1; }
        if (r == 2 || r == 3) { cmp(ST(0), ST(i)); if (r == 3 || op == 6) pop(); return 1; }
        ST(i) = arith(r < 2 ? r : r ^ 1, ST(i), ST(0)); if (op == 6) pop(); return 1;
    case 5:
        if (r == 0) { used[(tp + i) & 7] = 0; return 1; } if (r == 1) return 0; if (r < 4) { ST(i) = ST(0); used[(tp + i) & 7] = 1; if (r == 3) pop(); return 1; }
        if (r < 6) { cmp(ST(0), ST(i)); if (r == 5) pop(); return 1; } return 0;
    case 2: if (m == 0xe9) { cmp(ST(0), ST(1)); pop(); pop(); return 1; } return 0;
    case 3: if (m == 0xe2) { sw &= 0x7f00; return 1; } if (m == 0xe3) { fpu_reset(); return 1; } return m == 0xe0 || m == 0xe1 || m == 0xe4;
    case 7: if (m == 0xe0) { status(); c3.r[0] = (c3.r[0] & 0xffff0000UL) | (u32)sw; return 1; } return 0;
    case 1:
        if (r == 0) { push(ST(i)); return 1; } if (r == 1) { v = ST(0); ST(0) = ST(i); ST(i) = v; return 1; }
        if (r == 3) { ST(i) = ST(0); pop(); return 1; }
        x.d = v = ST(0);
        switch (m)
        {
        case 0xd0: return 1; case 0xe0: x.l[HI] ^= 0x80000000UL; ST(0) = x.d; return 1; case 0xe1: x.l[HI] &= 0x7fffffffUL; ST(0) = x.d; return 1; case 0xe4: cmp(v, 0); return 1;
        case 0xe5: sw &= ~0x4700; if (x.l[HI] >> 31) sw |= 0x200; if (!used[tp]) sw |= 0x4100; else if (isnan_(v)) sw |= 0x100; else if (bad(v)) sw |= 0x500; else if (v == 0) sw |= 0x4000; else sw |= 0x400; return 1;
        case 0xe8: push(1); return 1; case 0xe9: push(3.32192809488736234787); return 1; case 0xea: push(1.44269504088896340736); return 1; case 0xeb: push(PI); return 1;
        case 0xec: push(0.301029995663981195214); return 1; case 0xed: push(LN2); return 1; case 0xee: push(0); return 1;
        case 0xf0: ST(0) = fabs(v) < 1e-5 ? v * LN2 * (1 + v * LN2 / 2) : exp(v * LN2) - 1; return 1;
        case 0xf1: pop(); ST(0) = v > 0 ? bad(v) ? INF : ST(0) * (log(v) / LN2) : v == 0 ? -INF : NAN_; return 1;
        case 0xf9: pop(); ST(0) = ST(0) * ((fabs(v) < 1e-5 ? v - v * v / 2 + v * v * v / 3 : log(1 + v)) / LN2); return 1;
        case 0xf2: ST(0) = tan(v); push(1); sw &= ~0x400; return 1;
        case 0xf3: pop(); ST(0) = atan2(ST(0), v); return 1;
        case 0xf4: if (v == 0 || bad(v)) { push(v); return 1; } k = (int)(x.l[HI] >> 20 & 0x7ff) - 1023; ST(0) = k; x.l[HI] = (x.l[HI] & 0x800fffffUL) | 0x3ff00000UL; push(x.d); return 1;
        case 0xf5: ST(0) = prem(v, ST(1), 1); return 1; case 0xf8: ST(0) = prem(v, ST(1), 0); return 1;
        case 0xf6: tp = (tp - 1) & 7; return 1; case 0xf7: tp = (tp + 1) & 7; return 1;
        case 0xfa: ST(0) = v < 0 ? NAN_ : bad(v) ? v : sqrt(v); return 1;
        case 0xfb: ST(0) = sin(v); push(cos(v)); sw &= ~0x400; return 1;
        case 0xfc: ST(0) = rnd(v); return 1;
        case 0xfd: k = cw; cw |= 0xc00; w = ST(1); w = w > 5000 ? 5000 : w < -5000 ? -5000 : w; to64(w, &h, &l); cw = k; ST(0) = scale(v, (int)(s32)l); return 1;
        case 0xfe: ST(0) = sin(v); sw &= ~0x400; return 1; case 0xff: ST(0) = cos(v); sw &= ~0x400; return 1;
        }
        return 0;
    }
    return 0;
}
