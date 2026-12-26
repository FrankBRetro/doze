/* Doze: the instructions that are not worth compiling, one at a time, and those that touch the ports.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "jit.h"
#include "pm.h"
#include "sys.h"
#include <string.h>
static u16 R[8];
#define AX R[0]
#define CX R[1]
#define DX R[2]
#define BX R[3]
#define SP R[4]
#define BP R[5]
#define SI R[6]
#define DI R[7]
#ifdef HOST
static u8 *r8(int i) { return (u8 *)&R[i & 3] + (i & 4 ? 1 : 0); }
#else
static u8 *r8(int i) { return (u8 *)&R[i & 3] + (i & 4 ? 0 : 1); }
#endif
static u32 lin(int s, int o) { return ((u32)cpu.s[s] << 4) + (u16)o; }
static int rb(u32 a) { return vplanar && (a & 0xf0000L) == 0xa0000L ? vga_rd(a) : ram[a]; }
static void wb(u32 a, int v)
{
    if (vplanar && (a & 0xf0000L) == 0xa0000L) { vga_wr(a, v & 255); return; }
    ram[a] = (u8)v; if (codemap[a >> 3]) { code_write(a); code_hit = 1; }
}
static int gw(int s, int o) { int l = rb(lin(s, o)); return l | rb(lin(s, o + 1)) << 8; }
static void pw(int s, int o, int v) { wb(lin(s, o), v); wb(lin(s, o + 1), v >> 8); }
static int f8(void) { return rb(lin(1, cpu.ip++)); }
static int f16(void) { int l = f8(); return l | f8() << 8; }
static void push(int v) { SP -= 2; pw(2, SP, v); } static int pop(void) { int v = gw(2, SP); SP += 2; return v; }
#define C 1
#define P 4
#define A 16
#define Z 64
#define S 128
#define O 2048
static int ovr;                 /* segment override, or -1 */
static int m_mod, m_reg, m_rm, m_seg, m_off;
static void modrm(void) {
    int b = f8(), o = 0, s = 3; m_mod = b >> 6; m_reg = b >> 3 & 7; m_rm = b & 7; if (m_mod == 3) return;
    switch (m_rm) { case 0: o = BX + SI; break; case 1: o = BX + DI; break; case 2: o = BP + SI; s = 2; break; case 3: o = BP + DI; s = 2; break; case 4: o = SI; break; case 5: o = DI; break; case 6: if (m_mod) { o = BP; s = 2; } else o = f16(); break; case 7: o = BX; break; }
    if (m_mod == 1) o += (s8)f8(); else if (m_mod == 2) o += f16();
    m_off = o & 0xffff; m_seg = ovr >= 0 ? ovr : s;
}
static int ge8(void) { return m_mod == 3 ? *r8(m_rm) : rb(lin(m_seg, m_off)); }
static void pe8(int v) { if (m_mod == 3) *r8(m_rm) = v; else wb(lin(m_seg, m_off), v); }
static int ge16(void) { return m_mod == 3 ? R[m_rm] : gw(m_seg, m_off); }
static void pe16(int v) { if (m_mod == 3) R[m_rm] = v; else pw(m_seg, m_off, v); }
static int par(int v) { v &= 255; v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return v & 1 ? 0 : P; }
static void fl(int mask, int v) { cpu.fl = (cpu.fl & ~mask) | (v & mask);  }
#define un(m)
static int szp(int v, int w) { return w ? ((v & 0xffff) ? 0 : Z) | (v & 0x8000 ? S : 0) | par(v) : ((v & 255) ? 0 : Z) | (v & 128 ? S : 0) | par(v); }
static int alu(int op, int a, int b, int w) {
    int m = w ? 0xffff : 255, h = w ? 0x8000 : 128, r, c = cpu.fl & 1; a &= m; b &= m;
    switch (op) {
    case 0: case 2: r = a + b + (op == 2 ? c : 0); fl(C|O|S|Z|P|A, szp(r, w) | (r > m ? C : 0) | (~(a ^ b) & (a ^ r) & h ? O : 0) | ((a ^ b ^ r) & 16)); return (int)(r & m);
    case 3: case 5: case 7: r = a - b - (op == 3 ? c : 0); fl(C|O|S|Z|P|A, szp(r, w) | (r < 0 ? C : 0) | ((a ^ b) & (a ^ r) & h ? O : 0) | ((a ^ b ^ r) & 16)); return (int)(r & m);
    case 1: r = a | b; break; case 4: r = a & b; break; default: r = a ^ b; break;
    }
    fl(C|O|S|Z|P, szp(r, w)); un(A); return r;
}
static int incdec(int a, int d, int w) { int m = w ? 0xffff : 255, h = w ? 0x8000 : 128, r = (a + d) & m; fl(O|S|Z|P|A, szp(r, w) | (d > 0 ? r == h : a == h ? 1 : 0 ? 1 : 0) * O | ((a ^ r) & 16)); return r; }
static int shift(int op, int v, int n, int w) {
    int m = w ? 0xffff : 255, h = w ? 0x8000 : 128, b = w ? 16 : 8, c = cpu.fl & 1, o, old; n &= 31; if (!n) return v; v &= m; old = v;
    if (op < 4) {
        int i; for (i = 0; i < n; i++) switch (op) { case 0: c = v & h ? 1 : 0; v = (v << 1 | c) & m; break; case 1: c = v & 1; v = v >> 1 | (c ? h : 0); break; case 2: { int t = v & h ? 1 : 0; v = (v << 1 | c) & m; c = t; break; } case 3: { int t = v & 1; v = v >> 1 | (c ? h : 0); c = t; break; } }
        o = op & 1 ? (v ^ v << 1) & h ? O : 0 : ((v & h ? 1 : 0) ^ c) ? O : 0; fl(C|O, c | o); if (n > 1) un(O); return v;
    }
    if (op == 5) { c = n <= b ? v >> (n - 1) & 1 : 0; v = n < b ? v >> n : 0; o = old & h ? O : 0; }
    else if (op == 7) { int s = w ? (short)v : (s8)v; c = (n <= 31 ? s >> (n > b ? b - 1 : n - 1) : s >> 31) & 1; v = (n < b ? s >> n : s >> (b - 1)) & m; o = 0; }
    else { c = n <= b ? v >> (b - n) & 1 : 0; v = n < b ? v << n & m : 0; o = ((v & h ? 1 : 0) ^ c) ? O : 0; }
    fl(C|O|S|Z|P, szp(v, w) | c | o); un(A); if (n > 1) un(O); if (n > b) un(C); return v;
}
static void x_int(int n) { push(cpu.fl); push(cpu.s[1]); push(cpu.ip); cpu.fl &= ~0x300; cpu.ip = (u16)rdw((u32)n * 4); cpu.s[1] = (u16)rdw((u32)n * 4 + 2); }
static int cond(int k) { int f = cpu.fl, r = 0; switch (k >> 1) { case 0: r = f & O; break; case 1: r = f & C; break; case 2: r = f & Z; break; case 3: r = f & (C|Z); break; case 4: r = f & S; break; case 5: r = f & P; break; case 6: r = !(f & S) != !(f & O); break; case 7: r = (f & Z) || !(f & S) != !(f & O); break; } return k & 1 ? !r : !!r; }
/* REP MOVS and STOS at once, if they stay inside their segments and away from the planes. 0: one by one, please */
static int many(int o, int s)
{
    int w = o & 1, back = (cpu.fl & 1024) != 0, mov = (o & 0xfe) == 0xa4; long n = (long)CX << w, u = 1L << w; u32 a, b; u8 *p, *q; const u8 *f;
    if (back ? DI < n - u || DI + u > 65536L : DI + n > 65536L) return 0;
    if (mov && (back ? SI < n - u || SI + u > 65536L : SI + n > 65536L)) return 0;
    b = lin(0, DI); if (back) b -= n - u;
    a = mov ? lin(s, SI) : b; if (mov && back) a -= n - u;
    if (vplanar && ((b < 0xb0000L && b + n > 0xa0000L) || (a < 0xb0000L && a + n > 0xa0000L))) return 0;
    p = ram + b; f = ram + a;
    if (mov)
    {
        if (b >= a + n || a >= b + n || (back ? b > a : b < a)) memmove(p, f, n);
        else if (w) return 0;                           /* a pattern that repeats itself */
        else if (back) { q = p + n; f += n; while (q > p) *--q = *--f; }
        else for (q = p + n; p < q; ) *p++ = *f++;
        if (back) SI -= n; else SI += n;
    }
    else if (w) for (q = p + n; p < q; ) { *p++ = (u8)AX; *p++ = (u8)(AX >> 8); }
    else memset(p, AX & 255, n);
    if (back) DI -= n; else DI += n;
    CX = 0; ram_changed(b, n); return 1;
}
static void strop(int o, int s) {       /* one of them */
    int w = o & 1, d = (cpu.fl & 1024 ? -1 : 1) << w, v;
    switch (o & 0xfe) {
    case 0xa4: if (w) pw(0, DI, gw(s, SI)); else wb(lin(0, DI), rb(lin(s, SI))); SI += d; DI += d; break;
    case 0xa6: v = w ? gw(s, SI) : rb(lin(s, SI)); alu(7, v, w ? gw(0, DI) : rb(lin(0, DI)), w); SI += d; DI += d; break;
    case 0xaa: if (w) pw(0, DI, AX); else wb(lin(0, DI), AX); DI += d; break;
    case 0xac: if (w) AX = gw(s, SI); else *r8(0) = rb(lin(s, SI)); SI += d; break;
    case 0xae: alu(7, w ? AX : AX & 255, w ? gw(0, DI) : rb(lin(0, DI)), w); DI += d; break;
    case 0x6c: v = pc_in(DX); if (w) v |= pc_in(DX + 1) << 8; if (w) pw(0, DI, v); else wb(lin(0, DI), v); DI += d; break;
    case 0x6e: v = w ? gw(s, SI) : rb(lin(s, SI)); pc_out(DX, v & 255); if (w) pc_out(DX + 1, v >> 8); SI += d; break;
    }
}
/* one instruction, with its prefixes; a repeated string instruction counts as one */
static void step(void) {
    int o, rep = 0, v, w, t, ip0 = cpu.ip; ovr = -1;
    for (;;) { o = f8(); if (o == 0x26) ovr = 0; else if (o == 0x2e) ovr = 1; else if (o == 0x36) ovr = 2; else if (o == 0x3e) ovr = 3; else if (o == 0xf2 || o == 0xf3) rep = o; else if (o != 0xf0) break; }
    w = o & 1;
    if (o < 0x40 && (o & 7) < 6) {
        int op = o >> 3 & 7; switch (o & 7) {
        case 0: modrm(); v = alu(op, ge8(), *r8(m_reg), 0); if (op != 7) pe8(v); break; case 1: modrm(); v = alu(op, ge16(), R[m_reg], 1); if (op != 7) pe16(v); break;
        case 2: modrm(); v = alu(op, *r8(m_reg), ge8(), 0); if (op != 7) *r8(m_reg) = v; break; case 3: modrm(); v = alu(op, R[m_reg], ge16(), 1); if (op != 7) R[m_reg] = v; break;
        case 4: v = alu(op, AX & 255, f8(), 0); if (op != 7) *r8(0) = v; break; case 5: v = alu(op, AX, f16(), 1); if (op != 7) AX = v; break; }
        return;
    }
    switch (o) {
    case 0x06: case 0x0e: case 0x16: case 0x1e: push(cpu.s[o >> 3]); break; case 0x07: case 0x17: case 0x1f: cpu.s[o >> 3] = pop(); break;
    case 0x27: { int al = AX & 255, c = cpu.fl & 1, a = 0; int old = al; if ((al & 15) > 9 || cpu.fl & A) { al += 6; a = A; } if (old > 0x99 || c) { al += 0x60; c = 1; } else c = 0; *r8(0) = al; fl(C|A|S|Z|P, szp(al, 0) | c | a); un(O); break; }
    case 0x2f: { int al = AX & 255, c = cpu.fl & 1, a = 0; int old = al; if ((al & 15) > 9 || cpu.fl & A) { al -= 6; a = A; } if (old > 0x99 || c) { al -= 0x60; c = 1; } else c = a && old < 6; *r8(0) = al; fl(C|A|S|Z|P, szp(al, 0) | c | a); un(O); break; }
    case 0x37: if ((AX & 15) > 9 || cpu.fl & A) { AX = ((AX + 0x100) & 0xff00) | ((AX + 6) & 15); fl(C|A, C|A); } else { AX &= 0xff0f; fl(C|A, 0); } un(O|S|Z|P); break;
    case 0x3f: if ((AX & 15) > 9 || cpu.fl & A) { AX = ((AX - 0x100) & 0xff00) | ((AX - 6) & 15); fl(C|A, C|A); } else { AX &= 0xff0f; fl(C|A, 0); } un(O|S|Z|P); break;
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47: R[o & 7] = incdec(R[o & 7], 1, 1); break; case 0x48: case 0x49: case 0x4a: case 0x4b: case 0x4c: case 0x4d: case 0x4e: case 0x4f: R[o & 7] = incdec(R[o & 7], -1, 1); break;
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: push(R[o & 7]); break;       /* a 286 pushes SP as it was; push() takes it before the change */
    case 0x58: case 0x59: case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x5e: case 0x5f: v = pop(); R[o & 7] = v; break;
    case 0x60: t = SP; push(AX); push(CX); push(DX); push(BX); push(t); push(BP); push(SI); push(DI); break;
    case 0x61: DI = pop(); SI = pop(); BP = pop(); pop(); BX = pop(); DX = pop(); CX = pop(); AX = pop(); break;
    case 0x62: { modrm(); int lo = (short)gw(m_seg, m_off), hi = (short)gw(m_seg, m_off + 2), i = (short)R[m_reg]; if (i < lo || i > hi) { cpu.ip = ip0; x_int(5); } break; }
    case 0x68: push(f16()); break; case 0x6a: push((s8)f8()); break;
    case 0x69: case 0x6b: { modrm(); int a = (short)ge16(), b = o == 0x69 ? (short)f16() : (s8)f8(); int r = a * b; R[m_reg] = r; fl(C|O, r != (short)r ? C|O : 0); un(S|Z|P|A); break; }
    case 0x6c: case 0x6d: case 0x6e: case 0x6f: case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf: {
        int s = ovr >= 0 ? ovr : 3; if (!rep) { strop(o, s); break; }
        if (((o & 0xfe) == 0xa4 || (o & 0xfe) == 0xaa) && CX && many(o, s)) break;
        while (CX) { strop(o, s); CX--; if ((o & 0xf6) == 0xa6 && !(cpu.fl & Z) == (rep == 0xf3)) break; } break; }
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77: case 0x78: case 0x79: case 0x7a: case 0x7b: case 0x7c: case 0x7d: case 0x7e: case 0x7f: v = (s8)f8(); if (cond(o & 15)) cpu.ip += v; break;
    case 0x80: case 0x82: modrm(); t = ge8(); v = alu(m_reg, t, f8(), 0); if (m_reg != 7) pe8(v); break;
    case 0x81: modrm(); t = ge16(); v = alu(m_reg, t, f16(), 1); if (m_reg != 7) pe16(v); break;
    case 0x83: modrm(); t = ge16(); v = alu(m_reg, t, (s8)f8(), 1); if (m_reg != 7) pe16(v); break;
    case 0x84: modrm(); alu(4, ge8(), *r8(m_reg), 0); break; case 0x85: modrm(); alu(4, ge16(), R[m_reg], 1); break;
    case 0x86: modrm(); v = ge8(); pe8(*r8(m_reg)); *r8(m_reg) = v; break; case 0x87: modrm(); v = ge16(); pe16(R[m_reg]); R[m_reg] = v; break;
    case 0x88: modrm(); pe8(*r8(m_reg)); break; case 0x89: modrm(); pe16(R[m_reg]); break; case 0x8a: modrm(); *r8(m_reg) = ge8(); break; case 0x8b: modrm(); R[m_reg] = ge16(); break;
    case 0x8c: modrm(); pe16(cpu.s[m_reg & 3]); break; case 0x8e: modrm(); cpu.s[m_reg & 3] = ge16(); break;
    case 0x8d: modrm(); R[m_reg] = m_off; break; case 0x8f: v = pop(); modrm(); pe16(v); break;
    case 0x90: break; case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: v = AX; AX = R[o & 7]; R[o & 7] = v; break;
    case 0x98: AX = (s8)AX; break; case 0x99: DX = AX & 0x8000 ? 0xffff : 0; break;
    case 0x9a: { int ip = f16(), cs = f16(); push(cpu.s[1]); push(cpu.ip); cpu.s[1] = cs; cpu.ip = ip; break; }
    case 0x9b: break; case 0x9c: push((u16)((cpu.fl & 0xfd5) | 2 | fl386)); break; case 0x9d: v = pop(); if (full386) fl386 = (fl386 & 0x40000UL) | (v & 0x7000); cpu.fl = (v & 0xfd5) | 2; break;
    case 0x9e: cpu.fl = (cpu.fl & ~0xd5) | (AX >> 8 & 0xd5); break; case 0x9f: *r8(4) = (cpu.fl & 0xd5) | 2; break;
    case 0xa0: v = f16(); *r8(0) = rb(lin(ovr >= 0 ? ovr : 3, v)); break; case 0xa1: v = f16(); AX = gw(ovr >= 0 ? ovr : 3, v); break;
    case 0xa2: v = f16(); wb(lin(ovr >= 0 ? ovr : 3, v), AX); break; case 0xa3: v = f16(); pw(ovr >= 0 ? ovr : 3, v, AX); break;
    case 0xa8: alu(4, AX, f8(), 0); break; case 0xa9: alu(4, AX, f16(), 1); break;
    case 0xb0: case 0xb1: case 0xb2: case 0xb3: case 0xb4: case 0xb5: case 0xb6: case 0xb7: *r8(o & 7) = f8(); break; case 0xb8: case 0xb9: case 0xba: case 0xbb: case 0xbc: case 0xbd: case 0xbe: case 0xbf: R[o & 7] = f16(); break;
    case 0xc0: modrm(); t = ge8(); v = shift(m_reg, t, f8(), 0); pe8(v); break; case 0xc1: modrm(); t = ge16(); v = shift(m_reg, t, f8(), 1); pe16(v); break;
    case 0xd0: modrm(); pe8(shift(m_reg, ge8(), 1, 0)); break; case 0xd1: modrm(); pe16(shift(m_reg, ge16(), 1, 1)); break;
    case 0xd2: modrm(); pe8(shift(m_reg, ge8(), CX & 255, 0)); break; case 0xd3: modrm(); pe16(shift(m_reg, ge16(), CX & 255, 1)); break;
    case 0xc2: v = f16(); cpu.ip = pop(); SP += v; break; case 0xc3: cpu.ip = pop(); break;
    case 0xc4: modrm(); v = gw(m_seg, m_off); t = gw(m_seg, m_off + 2); R[m_reg] = v; cpu.s[0] = t; break; case 0xc5: modrm(); v = gw(m_seg, m_off); t = gw(m_seg, m_off + 2); R[m_reg] = v; cpu.s[3] = t; break;
    case 0xc6: modrm(); pe8(f8()); break; case 0xc7: modrm(); pe16(f16()); break;
    case 0xc8: { int n = f16(), l = f8() & 31; push(BP); int f = SP; if (l) { for (t = 1; t < l; t++) { BP -= 2; push(gw(2, BP)); } push(f); } BP = f; SP -= n; break; }
    case 0xc9: SP = BP; BP = pop(); break;
    case 0xca: v = f16(); cpu.ip = pop(); cpu.s[1] = pop(); SP += v; break; case 0xcb: cpu.ip = pop(); cpu.s[1] = pop(); break;
    case 0xcc: x_int(3); break; case 0xcd: v = f8(); if (v == 0x2f && AX >> 8 == 0x16) { for (t = 0; t < 8; t++) cpu.r[t] = R[t]; t = dpmi_2f(); if (t) { for (t = 0; t < 8; t++) R[t] = (u16)cpu.r[t]; break; } } x_int(v); break; case 0xce: if (cpu.fl & O) x_int(4); break;
    case 0xcf: cpu.ip = pop(); cpu.s[1] = pop(); cpu.fl = (pop() & 0xfd5) | 2; break;
    case 0xd4: v = f8(); if (!v) { cpu.ip = ip0; x_int(0); break; } t = AX & 255; AX = (t / v) << 8 | t % v; fl(S|Z|P, szp(AX, 0)); un(C|O|A); break;
    case 0xd5: v = f8(); AX = ((AX & 255) + (AX >> 8) * v) & 255; fl(S|Z|P, szp(AX, 0)); un(C|O|A); break;
    case 0xd6: *r8(0) = cpu.fl & 1 ? 255 : 0; break; case 0xd7: *r8(0) = rb(lin(ovr >= 0 ? ovr : 3, BX + (AX & 255))); break;
    case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf: modrm(); break;                  /* no 287 */
    case 0xe0: v = (s8)f8(); if (--CX && !(cpu.fl & Z)) cpu.ip += v; break; case 0xe1: v = (s8)f8(); if (--CX && cpu.fl & Z) cpu.ip += v; break;
    case 0xe2: v = (s8)f8(); if (--CX) cpu.ip += v; break; case 0xe3: v = (s8)f8(); if (!CX) cpu.ip += v; break;
    case 0xe4: *r8(0) = pc_in(f8()); break; case 0xe5: v = f8(); AX = pc_in(v) | pc_in(v + 1) << 8; break; case 0xe6: pc_out(f8(), AX & 255); break; case 0xe7: v = f8(); pc_out(v, AX & 255); pc_out(v + 1, AX >> 8); break;
    case 0xec: *r8(0) = pc_in(DX); break; case 0xed: AX = pc_in(DX) | pc_in(DX + 1) << 8; break; case 0xee: pc_out(DX, AX & 255); break; case 0xef: pc_out(DX, AX & 255); pc_out(DX + 1, AX >> 8); break;
    case 0xe8: v = f16(); push(cpu.ip); cpu.ip += v; break; case 0xe9: v = f16(); cpu.ip += v; break; case 0xea: { int ip = f16(), cs = f16(); cpu.ip = ip; cpu.s[1] = cs; break; } case 0xeb: v = (s8)f8(); cpu.ip += v; break;
    case 0xf4: halted = 1; break; case 0xf5: fl(C, ~cpu.fl & 1); break; case 0xf8: fl(C, 0); break; case 0xf9: fl(C, 1); break; case 0xfa: cpu.fl &= ~512; break; case 0xfb: cpu.fl |= 512; break; case 0xfc: cpu.fl &= ~1024; break; case 0xfd: cpu.fl |= 1024; break;
    case 0xf6: modrm(); v = ge8(); switch (m_reg) {
        case 0: case 1: alu(4, v, f8(), 0); break; case 2: pe8(~v); break; case 3: pe8(alu(5, 0, v, 0)); break;
        case 4: AX = (AX & 255) * v; fl(C|O, AX > 255 ? C|O : 0); un(S|Z|P|A); break; case 5: { int r = (s8)AX * (s8)v; AX = r; fl(C|O, r != (s8)r ? C|O : 0); un(S|Z|P|A); break; }
        case 6: if (!v || AX / v > 255) { cpu.ip = ip0; x_int(0); break; } t = AX; AX = (t / v) | (t % v) << 8; un(C|O|S|Z|P|A); break;
        case 7: { int a = (short)AX, b = (s8)v; if (!b || a / b > 127 || a / b < -128) { cpu.ip = ip0; x_int(0); break; } AX = ((a / b) & 255) | ((a % b) & 255) << 8; un(C|O|S|Z|P|A); break; } } break;
    case 0xf7: modrm(); v = ge16(); switch (m_reg) {
        case 0: case 1: alu(4, v, f16(), 1); break; case 2: pe16(~v); break; case 3: pe16(alu(5, 0, v, 1)); break;
        case 4: { u32 r = (u32)AX * (u32)v; AX = r; DX = r >> 16; fl(C|O, DX ? C|O : 0); un(S|Z|P|A); break; } case 5: { int r = (short)AX * (short)v; AX = r; DX = r >> 16; fl(C|O, r != (short)r ? C|O : 0); un(S|Z|P|A); break; }
        case 6: { u32 a = (u32)DX << 16 | AX; if (!v || a / v > 0xffff) { cpu.ip = ip0; x_int(0); break; } AX = a / v; DX = a % v; un(C|O|S|Z|P|A); break; }
        case 7: { s32 a = (s32)((u32)DX << 16 | AX), b = (short)v; if (!b || (b == -1 && a < -32767) || a / b > 32767 || a / b < -32768) { cpu.ip = ip0; x_int(0); break; } AX = a / b; DX = a % b; un(C|O|S|Z|P|A); break; } } break;
    case 0xfe: modrm(); v = ge8(); pe8(incdec(v, m_reg & 1 ? -1 : 1, 0)); break;
    case 0xff: modrm(); switch (m_reg) {
        case 0: pe16(incdec(ge16(), 1, 1)); break; case 1: pe16(incdec(ge16(), -1, 1)); break; case 2: v = ge16(); push(cpu.ip); cpu.ip = v; break;
        case 3: v = gw(m_seg, m_off); t = gw(m_seg, m_off + 2); push(cpu.s[1]); push(cpu.ip); cpu.ip = v; cpu.s[1] = t; break; case 4: cpu.ip = ge16(); break;
        case 5: v = gw(m_seg, m_off); t = gw(m_seg, m_off + 2); cpu.ip = v; cpu.s[1] = t; break; case 6: push(ge16()); break; case 7: cpu.ip = ip0; x_int(6); break; } break;
    case 0x0f: v = f8(); if (v == 0xff) { v = f8(); for (t = 0; t < 8; t++) cpu.r[t] = R[t]; pc_trap(v); for (t = 0; t < 8; t++) R[t] = (u16)cpu.r[t]; break; }
        if (v == 1) { modrm(); if (m_reg == 4) { pe16(0xfff0); break; } if (m_reg == 6) { ge16(); break; } if (m_reg == 0 || m_reg == 1) { for (t = 0; t < 6; t++) wb(lin(m_seg, m_off + t), t < 2 ? (m_reg ? (t ? 3 : 255) : 0) : t < 5 ? 0 : 255); break; } if (m_reg < 4) break; }
        else if (v == 6) break;
        cpu.ip = ip0; x_int(6); break;
    default: cpu.ip = ip0; x_int(6); break;
    }
    return;
}

/* an instruction that a 286 has not */
static int is386(void)
{
    u32 a = lin(1, cpu.ip); int i, o = ram[a], p = 0;
    if (o != 0x0f && (o < 0x64 || o > 0x67) && (o & 0xe7) != 0x26 && (o < 0xd8 || o >= 0xf4 || (o >= 0xe0 && o < 0xf0)) && (o & 0xfd) != 0x8c) return 0;
    for (i = 0; i < 8; i++) { o = ram[a + i]; if (o == 0x66 || o == 0x67 || o == 0x64 || o == 0x65) p = 1; else if (o != 0x26 && o != 0x2e && o != 0x36 && o != 0x3e && o != 0xf2 && o != 0xf3 && o != 0xf0) break; }
    return p || (o == 0x0f && ram[a + i + 1] != 0xff) || (o >= 0xd8 && o < 0xe0) || ((o & 0xfd) == 0x8c && ram[a + i + 1] & 0x20);      /* FS and GS */
}
/* one instruction at CS:IP, with its prefixes */
void interp(void)
{
    int i;
    if (use386 && is386()) { if (full386) sys_real(); else real386(); return; }
    for (i = 0; i < 8; i++) R[i] = (u16)cpu.r[i];
    step();
    for (i = 0; i < 8; i++) cpu.r[i] = R[i];
}
