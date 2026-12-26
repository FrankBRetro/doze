/* Compares src/fpu.c with the processor of this PC, set to 53 bits.   cc -DHOST -w tests/realfpu.c src/fpu.c -lm
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/mman.h>
#include "../src/doze.h"
#include "../src/pm.h"
C386 c3; static u8 mb[256];
int rb_(u32 a) { return mb[a]; } int rw_(u32 a) { return mb[a] | mb[a + 1] << 8; } u32 rl(u32 a) { u32 v; memcpy(&v, mb + a, 4); return v; }
void wb_(u32 a, int v) { mb[a] = v; } void ww_(u32 a, int v) { wb_(a, v); wb_(a + 1, v >> 8); } void wl(u32 a, u32 v) { memcpy(mb + a, &v, 4); }
static u8 nm[256]; static double A, B, r0, r1; static unsigned short cwv, swv; static u8 *code;
static void native(void) { __asm__ volatile("fninit; fldcw %5; fldl %4; fldl %3; lea %6, %%rcx; call *%7; fnstsw %2; fnclex; fldcw %5; fstpl %0; fstpl %1; fninit" : "=m"(r0), "=m"(r1), "=m"(swv) : "m"(A), "m"(B), "m"(cwv), "m"(nm[64]), "r"(code) : "rcx", "rax", "memory"); }
static u32 seed = 77; static u32 rn(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static double val(void) { static const double t[] = { 0, 1, -1, 2, 0.5, 1.5, 2.5, -2.5, 1e10, 1e-10, 3, 100, 65535, 65536, -32768, 32767.5, 2147483647, -2147483648.0, 1e300, 1e-300 }; switch (rn() % 4) { case 0: return t[rn() % 20]; case 1: return (double)(int)rn(); case 2: return (int)rn() / 65536.0; } return ldexp((double)rn() + rn() / 4294967296.0, (int)(rn() % 200) - 130) * (rn() & 1 ? 1 : -1); }
static int same(double a, double b, double tol) { if (isnan(a) || isnan(b)) return isnan(a) == isnan(b); return a == b || fabs(a - b) <= fabs(a) * tol; }
int main(void) {
    static const u16 T[] = { 0xd800,0xd808,0xd810,0xd818,0xd820,0xd828,0xd830,0xd838,0xdc00,0xdc08,0xdc20,0xdc28,0xdc30,0xdc38,0xdc10,0xda00,0xda08,0xda20,0xda28,0xda30,0xda10,0xde00,0xde08,0xde20,0xde28,0xd900,0xd910,0xdb00,0xdb10,0xdd00,0xdd10,0xdf00,0xdf10,0xdf28,0xdb28,
        0xd8c1,0xd8c9,0xd8d1,0xd8e1,0xd8e9,0xd8f1,0xd8f9,0xdcc1,0xdcc9,0xdce1,0xdce9,0xdcf1,0xdcf9,0xd9c9,0xd9e0,0xd9e1,0xd9e4,0xd9e5,0xd9fa,0xd9fc,0xd9f8,0xd9f5,0xdde1,0xd9fe,0xd9ff,0xd9fd };
    code = mmap(0, 4096, 7, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); int bad = 0; long n = 0;
    for (long k = 0; k < 3000000 && bad < 15; k++) {
        int t = T[rn() % (sizeof T / 2)], m = t & 255; A = val(); B = val(); cwv = 0x27f | (rn() & 3) << 10; if ((t & 0xff) < 0xc0) m = t & 0x38 | 1; if (t >= 0xd9f0 && (t == 0xd9f8 || t == 0xd9f5)) if (B == 0 || fabs(A / B) > 1e9) continue; if ((t & 0xfffe) == 0xd9fe && (fabs(A) > 1000 || cwv != 0x27f)) continue; if (t == 0xd9fd && fabs(B) > 200) continue; if (t != 0xdb10 && t != 0xdf10 && t != 0xd9fc && t != 0xd910) cwv = 0x27f;
        for (int i = 0; i < 256; i++) nm[i] = rn(); double v = val(); float f = v; if ((t >> 8) == 0xd8 || (t >> 8) == 0xd9) memcpy(nm + 64, &f, 4); if ((t >> 8) == 0xdc || (t >> 8) == 0xdd) memcpy(nm + 64, &v, 8); if (t == 0xdb28) { long double l = v; memcpy(nm + 64, &l, 10); } memcpy(mb, nm, 256);
        code[0] = t >> 8; code[1] = m; code[2] = 0xc3; int push = t == 0xd900 || t == 0xdb00 || t == 0xdd00 || t == 0xdf00 || t == 0xdf28 || t == 0xdb28;
        fpu_reset(); { u8 s[256]; memcpy(s, mb, 256); ww_(0, cwv); fpu_op(0xd9, 0x28, 0); memcpy(mb, &B, 8); fpu_op(0xdd, 0, 0); memcpy(mb, &A, 8); fpu_op(0xdd, 0, 0); memcpy(mb, s, 256); }
        fpu_op(t >> 8, m, 64); native(); double x[2]; u8 s[256]; memcpy(s, mb, 256); fpu_op(0xdf, 0xe0, 0); int sw = c3.r[0]; for (int i = 0; i < 2; i++) { fpu_op(0xdd, 0x18, 0); memcpy(x + i, mb, 8); } memcpy(mb, s, 256); n++;
        int cm = (t & 0x30) == 0x10 && t != 0xd910 && t != 0xdb10 && t != 0xdd10 && t != 0xdf10 && (t & 0xff) < 0xe0 || t == 0xd9e4 || t == 0xd9e5 || t == 0xdde1 || t == 0xd9f8 ? 0x4500 : 0; double tol = (t & 0xfffe) == 0xd9fe ? 1e-14 : t == 0xd9f8 || t == 0xd9f5 ? 1 : t >= 0xd900 && 0 ? 1e-15 : 0; if (fabs(r0) < 1e-307 || fabs(r1) < 1e-307) tol = 1; if ((t == 0xd9f8 || t == 0xd9f5) && fabs(r0 - x[0]) <= fabs(A) * 1e-15) x[0] = r0;
        if (!same(r0, x[0], tol) || (!isnan(r1) && !same(r1, x[1], 0)) || ((sw ^ swv) & cm) || memcmp(nm, mb, 256)) { bad++; printf("%04x cw %x a %.17g b %.17g m %.17g: cpu %.17g %.17g %04x me %.17g %.17g %04x mem %d\n", t, cwv, A, B, v, r0, r1, swv, x[0], x[1], sw, memcmp(nm, mb, 256) != 0); } }
    printf("%ld compared, %d differ\n", n, bad); return bad != 0;
}
