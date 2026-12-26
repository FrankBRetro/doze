/* A plain 8086/80186/80286 (real mode) interpreter: runs the PC on the host, and is what the compiled code is compared with.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later */
#include "x86.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
X86 *x; static X86 x0;
void x_use(X86 *p) { x = p; }
__attribute__((constructor)) static void init(void) { x = &x0; }
#define AX x->r[0]
#define CX x->r[1]
#define DX x->r[2]
#define BX x->r[3]
#define SP x->r[4]
#define BP x->r[5]
#define SI x->r[6]
#define DI x->r[7]
static uint8_t *r8(int i) { return (uint8_t *)&x->r[i & 3] + (i >> 2); }        /* the host is little endian */
static uint32_t lin(int s, int o) { return ((uint32_t)x->s[s] << 4) + (uint16_t)o; }
static int rb(uint32_t a) { return x->rd(a); }
static void wb(uint32_t a, int v) { x->wr(a, v & 255); }
static int gw(int s, int o) { int l = rb(lin(s, o)); return l | rb(lin(s, o + 1)) << 8; }
static void pw(int s, int o, int v) { wb(lin(s, o), v); wb(lin(s, o + 1), v >> 8); }
static int f8(void) { return rb(lin(1, x->ip++)); }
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
    if (m_mod == 1) o += (int8_t)f8(); else if (m_mod == 2) o += f16();
    m_off = o & 0xffff; m_seg = ovr >= 0 ? ovr : s;
}
static int ge8(void) { return m_mod == 3 ? *r8(m_rm) : rb(lin(m_seg, m_off)); }
static void pe8(int v) { if (m_mod == 3) *r8(m_rm) = v; else wb(lin(m_seg, m_off), v); }
static int ge16(void) { return m_mod == 3 ? x->r[m_rm] : gw(m_seg, m_off); }
static void pe16(int v) { if (m_mod == 3) x->r[m_rm] = v; else pw(m_seg, m_off, v); }
static int par(int v) { v &= 255; v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return v & 1 ? 0 : P; }
static void fl(int mask, int v) { x->fl = (x->fl & ~mask) | (v & mask); x->undef &= ~mask; }
static void un(int mask) { x->undef |= mask; }
static int szp(int v, int w) { return w ? ((v & 0xffff) ? 0 : Z) | (v & 0x8000 ? S : 0) | par(v) : ((v & 255) ? 0 : Z) | (v & 128 ? S : 0) | par(v); }
static int alu(int op, int a, int b, int w) {
    int m = w ? 0xffff : 255, h = w ? 0x8000 : 128, r, c = x->fl & 1; a &= m; b &= m;
    switch (op) {
    case 0: case 2: r = a + b + (op == 2 ? c : 0); fl(C|O|S|Z|P|A, szp(r, w) | (r > m ? C : 0) | (~(a ^ b) & (a ^ r) & h ? O : 0) | ((a ^ b ^ r) & 16)); return r & m;
    case 3: case 5: case 7: r = a - b - (op == 3 ? c : 0); fl(C|O|S|Z|P|A, szp(r, w) | (r < 0 ? C : 0) | ((a ^ b) & (a ^ r) & h ? O : 0) | ((a ^ b ^ r) & 16)); return r & m;
    case 1: r = a | b; break; case 4: r = a & b; break; default: r = a ^ b; break;
    }
    fl(C|O|S|Z|P, szp(r, w)); un(A); return r;
}
static int incdec(int a, int d, int w) { int m = w ? 0xffff : 255, h = w ? 0x8000 : 128, r = (a + d) & m; fl(O|S|Z|P|A, szp(r, w) | (d > 0 ? r == h : a == h ? 1 : 0 ? 1 : 0) * O | ((a ^ r) & 16)); return r; }
static int shift(int op, int v, int n, int w) {
    int m = w ? 0xffff : 255, h = w ? 0x8000 : 128, b = w ? 16 : 8, c = x->fl & 1, o, old; n &= 31; if (!n) return v; v &= m; old = v;
    if (op < 4) {
        int sz = 0; for (int i = 0; i < n; i++) switch (op) { case 0: c = v & h ? 1 : 0; v = (v << 1 | c) & m; break; case 1: c = v & 1; v = v >> 1 | (c ? h : 0); break; case 2: { int t = v & h ? 1 : 0; v = (v << 1 | c) & m; c = t; break; } case 3: { int t = v & 1; v = v >> 1 | (c ? h : 0); c = t; break; } } (void)sz;
        o = op & 1 ? (v ^ v << 1) & h ? O : 0 : ((v & h ? 1 : 0) ^ c) ? O : 0; fl(C|O, c | o); if (n > 1) un(O); return v;
    }
    if (op == 5) { c = n <= b ? v >> (n - 1) & 1 : 0; v = n < b ? v >> n : 0; o = old & h ? O : 0; }
    else if (op == 7) { int s = w ? (int16_t)v : (int8_t)v; c = (n <= 31 ? s >> (n > b ? b - 1 : n - 1) : s >> 31) & 1; v = (n < b ? s >> n : s >> (b - 1)) & m; o = 0; }
    else { c = n <= b ? v >> (b - n) & 1 : 0; v = n < b ? v << n & m : 0; o = ((v & h ? 1 : 0) ^ c) ? O : 0; }
    fl(C|O|S|Z|P, szp(v, w) | c | o); un(A); if (n > 1) un(O); if (n > b) un(C); return v;
}
void x_int(int n) { push(x->fl); push(x->s[1]); push(x->ip); x->fl &= ~0x300; x->ip = (x->rd(n * 4) | x->rd(n * 4 + 1) << 8); x->s[1] = x->rd(n * 4 + 2) | x->rd(n * 4 + 3) << 8; }
static int cond(int k) { int f = x->fl, r = 0; switch (k >> 1) { case 0: r = f & O; break; case 1: r = f & C; break; case 2: r = f & Z; break; case 3: r = f & (C|Z); break; case 4: r = f & S; break; case 5: r = f & P; break; case 6: r = !(f & S) != !(f & O); break; case 7: r = (f & Z) || !(f & S) != !(f & O); break; } return k & 1 ? !r : !!r; }
static void strop(int o, int s) {       /* one of them */
    int w = o & 1, d = (x->fl & 1024 ? -1 : 1) << w, v;
    switch (o & 0xfe) {
    case 0xa4: if (w) pw(0, DI, gw(s, SI)); else wb(lin(0, DI), rb(lin(s, SI))); SI += d; DI += d; break;
    case 0xa6: v = w ? gw(s, SI) : rb(lin(s, SI)); alu(7, v, w ? gw(0, DI) : rb(lin(0, DI)), w); SI += d; DI += d; break;
    case 0xaa: if (w) pw(0, DI, AX); else wb(lin(0, DI), AX); DI += d; break;
    case 0xac: if (w) AX = gw(s, SI); else *r8(0) = rb(lin(s, SI)); SI += d; break;
    case 0xae: alu(7, w ? AX : AX & 255, w ? gw(0, DI) : rb(lin(0, DI)), w); DI += d; break;
    case 0x6c: v = x->in(DX); if (w) v |= x->in(DX + 1) << 8; if (w) pw(0, DI, v); else wb(lin(0, DI), v); DI += d; break;
    case 0x6e: v = w ? gw(s, SI) : rb(lin(s, SI)); x->out(DX, v & 255); if (w) x->out(DX + 1, v >> 8); SI += d; break;
    }
}
static int cycles(int o) { (void)o; return 1; }
/* one instruction, with its prefixes; a repeated string instruction counts as one */
int x_step(void) {
    int o, rep = 0, v, w, t, ip0 = x->ip; ovr = -1;
    for (;;) { o = f8(); if (o == 0x26) ovr = 0; else if (o == 0x2e) ovr = 1; else if (o == 0x36) ovr = 2; else if (o == 0x3e) ovr = 3; else if (o == 0xf2 || o == 0xf3) rep = o; else if (o != 0xf0) break; }
    w = o & 1;
    if (o < 0x40 && (o & 7) < 6) {
        int op = o >> 3 & 7; switch (o & 7) {
        case 0: modrm(); v = alu(op, ge8(), *r8(m_reg), 0); if (op != 7) pe8(v); break; case 1: modrm(); v = alu(op, ge16(), x->r[m_reg], 1); if (op != 7) pe16(v); break;
        case 2: modrm(); v = alu(op, *r8(m_reg), ge8(), 0); if (op != 7) *r8(m_reg) = v; break; case 3: modrm(); v = alu(op, x->r[m_reg], ge16(), 1); if (op != 7) x->r[m_reg] = v; break;
        case 4: v = alu(op, AX & 255, f8(), 0); if (op != 7) *r8(0) = v; break; case 5: v = alu(op, AX, f16(), 1); if (op != 7) AX = v; break; }
        return cycles(o);
    }
    switch (o) {
    case 0x06: case 0x0e: case 0x16: case 0x1e: push(x->s[o >> 3]); break; case 0x07: case 0x17: case 0x1f: x->s[o >> 3] = pop(); break;
    case 0x27: { int al = AX & 255, c = x->fl & 1, a = 0; int old = al; if ((al & 15) > 9 || x->fl & A) { al += 6; a = A; } if (old > 0x99 || c) { al += 0x60; c = 1; } else c = 0; *r8(0) = al; fl(C|A|S|Z|P, szp(al, 0) | c | a); un(O); break; }
    case 0x2f: { int al = AX & 255, c = x->fl & 1, a = 0; int old = al; if ((al & 15) > 9 || x->fl & A) { al -= 6; a = A; } if (old > 0x99 || c) { al -= 0x60; c = 1; } else c = a && old < 6; *r8(0) = al; fl(C|A|S|Z|P, szp(al, 0) | c | a); un(O); break; }
    case 0x37: if ((AX & 15) > 9 || x->fl & A) { AX = ((AX + 0x100) & 0xff00) | ((AX + 6) & 15); fl(C|A, C|A); } else { AX &= 0xff0f; fl(C|A, 0); } un(O|S|Z|P); break;
    case 0x3f: if ((AX & 15) > 9 || x->fl & A) { AX = ((AX - 0x100) & 0xff00) | ((AX - 6) & 15); fl(C|A, C|A); } else { AX &= 0xff0f; fl(C|A, 0); } un(O|S|Z|P); break;
    case 0x40 ... 0x47: x->r[o & 7] = incdec(x->r[o & 7], 1, 1); break; case 0x48 ... 0x4f: x->r[o & 7] = incdec(x->r[o & 7], -1, 1); break;
    case 0x50 ... 0x57: push(x->r[o & 7]); break;       /* a 286 pushes SP as it was; push() takes it before the change */
    case 0x58 ... 0x5f: v = pop(); x->r[o & 7] = v; break;
    case 0x60: t = SP; push(AX); push(CX); push(DX); push(BX); push(t); push(BP); push(SI); push(DI); break;
    case 0x61: DI = pop(); SI = pop(); BP = pop(); pop(); BX = pop(); DX = pop(); CX = pop(); AX = pop(); break;
    case 0x62: { modrm(); int lo = (int16_t)gw(m_seg, m_off), hi = (int16_t)gw(m_seg, m_off + 2), i = (int16_t)x->r[m_reg]; if (i < lo || i > hi) { x->ip = ip0; x_int(5); } break; }
    case 0x68: push(f16()); break; case 0x6a: push((int8_t)f8()); break;
    case 0x69: case 0x6b: { modrm(); int a = (int16_t)ge16(), b = o == 0x69 ? (int16_t)f16() : (int8_t)f8(); int r = a * b; x->r[m_reg] = r; fl(C|O, r != (int16_t)r ? C|O : 0); un(S|Z|P|A); break; }
    case 0x6c ... 0x6f: case 0xa4 ... 0xa7: case 0xaa ... 0xaf: {
        int s = ovr >= 0 ? ovr : 3; if (!rep) { strop(o, s); break; }
        while (CX) { strop(o, s); CX--; if ((o & 0xf6) == 0xa6 && !(x->fl & Z) == (rep == 0xf3)) break; } break; }
    case 0x70 ... 0x7f: v = (int8_t)f8(); if (cond(o & 15)) x->ip += v; break;
    case 0x80: case 0x82: modrm(); t = ge8(); v = alu(m_reg, t, f8(), 0); if (m_reg != 7) pe8(v); break;
    case 0x81: modrm(); t = ge16(); v = alu(m_reg, t, f16(), 1); if (m_reg != 7) pe16(v); break;
    case 0x83: modrm(); t = ge16(); v = alu(m_reg, t, (int8_t)f8(), 1); if (m_reg != 7) pe16(v); break;
    case 0x84: modrm(); alu(4, ge8(), *r8(m_reg), 0); break; case 0x85: modrm(); alu(4, ge16(), x->r[m_reg], 1); break;
    case 0x86: modrm(); v = ge8(); pe8(*r8(m_reg)); *r8(m_reg) = v; break; case 0x87: modrm(); v = ge16(); pe16(x->r[m_reg]); x->r[m_reg] = v; break;
    case 0x88: modrm(); pe8(*r8(m_reg)); break; case 0x89: modrm(); pe16(x->r[m_reg]); break; case 0x8a: modrm(); *r8(m_reg) = ge8(); break; case 0x8b: modrm(); x->r[m_reg] = ge16(); break;
    case 0x8c: modrm(); pe16(x->s[m_reg & 3]); break; case 0x8e: modrm(); x->s[m_reg & 3] = ge16(); break;
    case 0x8d: modrm(); x->r[m_reg] = m_off; break; case 0x8f: v = pop(); modrm(); pe16(v); break;
    case 0x90: break; case 0x91 ... 0x97: v = AX; AX = x->r[o & 7]; x->r[o & 7] = v; break;
    case 0x98: AX = (int8_t)AX; break; case 0x99: DX = AX & 0x8000 ? 0xffff : 0; break;
    case 0x9a: { int ip = f16(), cs = f16(); push(x->s[1]); push(x->ip); x->s[1] = cs; x->ip = ip; break; }
    case 0x9b: break; case 0x9c: push((x->fl & 0xfd5) | 2); break; case 0x9d: x->fl = (pop() & 0xfd5) | 2; x->undef = 0; break;
    case 0x9e: x->fl = (x->fl & ~0xd5) | (AX >> 8 & 0xd5); x->undef &= ~0xd5; break; case 0x9f: *r8(4) = (x->fl & 0xd5) | 2; break;
    case 0xa0: v = f16(); *r8(0) = rb(lin(ovr >= 0 ? ovr : 3, v)); break; case 0xa1: v = f16(); AX = gw(ovr >= 0 ? ovr : 3, v); break;
    case 0xa2: v = f16(); wb(lin(ovr >= 0 ? ovr : 3, v), AX); break; case 0xa3: v = f16(); pw(ovr >= 0 ? ovr : 3, v, AX); break;
    case 0xa8: alu(4, AX, f8(), 0); break; case 0xa9: alu(4, AX, f16(), 1); break;
    case 0xb0 ... 0xb7: *r8(o & 7) = f8(); break; case 0xb8 ... 0xbf: x->r[o & 7] = f16(); break;
    case 0xc0: modrm(); t = ge8(); v = shift(m_reg, t, f8(), 0); pe8(v); break; case 0xc1: modrm(); t = ge16(); v = shift(m_reg, t, f8(), 1); pe16(v); break;
    case 0xd0: modrm(); pe8(shift(m_reg, ge8(), 1, 0)); break; case 0xd1: modrm(); pe16(shift(m_reg, ge16(), 1, 1)); break;
    case 0xd2: modrm(); pe8(shift(m_reg, ge8(), CX & 255, 0)); break; case 0xd3: modrm(); pe16(shift(m_reg, ge16(), CX & 255, 1)); break;
    case 0xc2: v = f16(); x->ip = pop(); SP += v; break; case 0xc3: x->ip = pop(); break;
    case 0xc4: modrm(); v = gw(m_seg, m_off); t = gw(m_seg, m_off + 2); x->r[m_reg] = v; x->s[0] = t; break; case 0xc5: modrm(); v = gw(m_seg, m_off); t = gw(m_seg, m_off + 2); x->r[m_reg] = v; x->s[3] = t; break;
    case 0xc6: modrm(); pe8(f8()); break; case 0xc7: modrm(); pe16(f16()); break;
    case 0xc8: { int n = f16(), l = f8() & 31; push(BP); int f = SP; if (l) { for (int i = 1; i < l; i++) { BP -= 2; push(gw(2, BP)); } push(f); } BP = f; SP -= n; break; }
    case 0xc9: SP = BP; BP = pop(); break;
    case 0xca: v = f16(); x->ip = pop(); x->s[1] = pop(); SP += v; break; case 0xcb: x->ip = pop(); x->s[1] = pop(); break;
    case 0xcc: x_int(3); break; case 0xcd: v = f8(); x_int(v); break; case 0xce: if (x->fl & O) x_int(4); break;
    case 0xcf: x->ip = pop(); x->s[1] = pop(); x->fl = (pop() & 0xfd5) | 2; x->undef = 0; break;
    case 0xd4: v = f8(); if (!v) { x->ip = ip0; x_int(0); break; } t = AX & 255; AX = (t / v) << 8 | t % v; fl(S|Z|P, szp(AX, 0)); un(C|O|A); break;
    case 0xd5: v = f8(); AX = ((AX & 255) + (AX >> 8) * v) & 255; fl(S|Z|P, szp(AX, 0)); un(C|O|A); break;
    case 0xd6: *r8(0) = x->fl & 1 ? 255 : 0; break; case 0xd7: *r8(0) = rb(lin(ovr >= 0 ? ovr : 3, BX + (AX & 255))); break;
    case 0xd8 ... 0xdf: modrm(); break;                  /* no 287 */
    case 0xe0: v = (int8_t)f8(); if (--CX && !(x->fl & Z)) x->ip += v; break; case 0xe1: v = (int8_t)f8(); if (--CX && x->fl & Z) x->ip += v; break;
    case 0xe2: v = (int8_t)f8(); if (--CX) x->ip += v; break; case 0xe3: v = (int8_t)f8(); if (!CX) x->ip += v; break;
    case 0xe4: *r8(0) = x->in(f8()); break; case 0xe5: v = f8(); AX = x->in(v) | x->in(v + 1) << 8; break; case 0xe6: x->out(f8(), AX & 255); break; case 0xe7: v = f8(); x->out(v, AX & 255); x->out(v + 1, AX >> 8); break;
    case 0xec: *r8(0) = x->in(DX); break; case 0xed: AX = x->in(DX) | x->in(DX + 1) << 8; break; case 0xee: x->out(DX, AX & 255); break; case 0xef: x->out(DX, AX & 255); x->out(DX + 1, AX >> 8); break;
    case 0xe8: v = f16(); push(x->ip); x->ip += v; break; case 0xe9: v = f16(); x->ip += v; break; case 0xea: { int ip = f16(), cs = f16(); x->ip = ip; x->s[1] = cs; break; } case 0xeb: v = (int8_t)f8(); x->ip += v; break;
    case 0xf4: x->halt = 1; break; case 0xf5: fl(C, ~x->fl & 1); break; case 0xf8: fl(C, 0); break; case 0xf9: fl(C, 1); break; case 0xfa: x->fl &= ~512; break; case 0xfb: x->fl |= 512; break; case 0xfc: x->fl &= ~1024; break; case 0xfd: x->fl |= 1024; break;
    case 0xf6: modrm(); v = ge8(); switch (m_reg) {
        case 0: case 1: alu(4, v, f8(), 0); break; case 2: pe8(~v); break; case 3: pe8(alu(5, 0, v, 0)); break;
        case 4: AX = (AX & 255) * v; fl(C|O, AX > 255 ? C|O : 0); un(S|Z|P|A); break; case 5: { int r = (int8_t)AX * (int8_t)v; AX = r; fl(C|O, r != (int8_t)r ? C|O : 0); un(S|Z|P|A); break; }
        case 6: if (!v || AX / v > 255) { x->ip = ip0; x_int(0); break; } t = AX; AX = (t / v) | (t % v) << 8; un(C|O|S|Z|P|A); break;
        case 7: { int a = (int16_t)AX, b = (int8_t)v; if (!b || a / b > 127 || a / b < -128) { x->ip = ip0; x_int(0); break; } AX = ((a / b) & 255) | ((a % b) & 255) << 8; un(C|O|S|Z|P|A); break; } } break;
    case 0xf7: modrm(); v = ge16(); switch (m_reg) {
        case 0: case 1: alu(4, v, f16(), 1); break; case 2: pe16(~v); break; case 3: pe16(alu(5, 0, v, 1)); break;
        case 4: { uint32_t r = (uint32_t)AX * (uint32_t)v; AX = r; DX = r >> 16; fl(C|O, DX ? C|O : 0); un(S|Z|P|A); break; } case 5: { int r = (int16_t)AX * (int16_t)v; AX = r; DX = r >> 16; fl(C|O, r != (int16_t)r ? C|O : 0); un(S|Z|P|A); break; }
        case 6: { uint32_t a = (uint32_t)DX << 16 | AX; if (!v || a / v > 0xffff) { x->ip = ip0; x_int(0); break; } AX = a / v; DX = a % v; un(C|O|S|Z|P|A); break; }
        case 7: { int64_t a = (int32_t)((uint32_t)DX << 16 | AX), b = (int16_t)v; if (!b || a / b > 32767 || a / b < -32768) { x->ip = ip0; x_int(0); break; } AX = a / b; DX = a % b; un(C|O|S|Z|P|A); break; } } break;
    case 0xfe: modrm(); v = ge8(); pe8(incdec(v, m_reg & 1 ? -1 : 1, 0)); break;
    case 0xff: modrm(); switch (m_reg) {
        case 0: pe16(incdec(ge16(), 1, 1)); break; case 1: pe16(incdec(ge16(), -1, 1)); break; case 2: v = ge16(); push(x->ip); x->ip = v; break;
        case 3: v = gw(m_seg, m_off); t = gw(m_seg, m_off + 2); push(x->s[1]); push(x->ip); x->ip = v; x->s[1] = t; break; case 4: x->ip = ge16(); break;
        case 5: v = gw(m_seg, m_off); t = gw(m_seg, m_off + 2); x->ip = v; x->s[1] = t; break; case 6: push(ge16()); break; case 7: x->ip = ip0; x_int(6); break; } break;
    case 0x0f: v = f8(); if (v == 0xff) { v = f8(); x->trap(v); break; }
        if (v == 1) { modrm(); if (m_reg == 4) { pe16(0xfff0); break; } if (m_reg == 6) { ge16(); break; } if (m_reg == 0 || m_reg == 1) { for (t = 0; t < 6; t++) wb(lin(m_seg, m_off + t), t < 2 ? (m_reg ? (t ? 3 : 255) : 0) : t < 5 ? 0 : 255); break; } if (m_reg < 4) break; }
        else if (v == 6) break;
        x->ip = ip0; x_int(6); break;
    default: x->ip = ip0; x_int(6); break;
    }
    return cycles(o);
}
