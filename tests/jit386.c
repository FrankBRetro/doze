/* Random code with 32 bits, on the Atari (or its simulator): the compiler against the interpreter, which tests/real386.c has compared with a real processor.
   JIT386.TOS count [flags]    e: exact flags   s: one instruction a block
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later */
#include "../src/doze.h"
#include "../src/jit.h"
#include "../src/pm.h"
#include <tos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static u32 seed = 12345; u8 *jit_tabs; extern u16 cpu_type; extern u8 can386;
u32 dsk_size(int d) { return 0; } int dsk_io(int d, int w, u32 l, int n, u8 *p) { return 1; } void clock_now(int *t) { int i; for (i = 0; i < 6; i++) t[i] = 1; }
short t_ev[4]; long t_nev; void t_begin(void) { } void t_slice(void) { }
static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static u32 val(void) { static const u32 t[] = { 0, 1, 2, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff, 0xfffffffe }; u32 r = rnd(); return r & 1 ? rnd() : r & 2 ? t[(r >> 8) % 15] : rnd() >> (r >> 8 & 31); }
#define BUF 0x200000UL
#define BL 2048
static u8 code[200]; static int n; static u32 in[8]; static int keep5; static int free_;          /* free_: the registers are known (first instruction) */
static void b1(int v) { code[n++] = (u8)v; } static void b4(u32 v) { b1((int)(v & 255)); b1((int)(v >> 8 & 255)); b1((int)(v >> 16 & 255)); b1((int)(v >> 24)); }
/* modrm for memory in the buffer; with free_ any kind, else by EBP or ESP, which stay near */
static void mem(int reg)
{
    int mod, rm, s = -1, br, x; u32 idx = 0, tg = BUF + 700 + (rnd() & 511);
    if (!free_) { u32 r = rnd(); if (r & 1) { b1(0x85 | reg << 3); b4((r >> 8 & 255) - 128); } else if (r & 2) { b1(0x45 | reg << 3); b1((int)(r >> 8 & 255)); } else { b1(0x44 | reg << 3); b1(0x24); b1((int)(r >> 8 & 127)); } return; }
    for (;;)
    {
        mod = (int)(rnd() % 3); rm = (int)(rnd() & 7); br = rm; s = -1; idx = 0;
        if (rm == 4) { s = (int)(rnd() & 255); br = s & 7; x = s >> 3 & 7; if (br == 4) { s ^= 1; br ^= 1; } if (x != 4) { idx = in[x] << (s >> 6); if (x == br && mod != 2 && !(br == 5 && !mod)) continue; } }
        break;
    }
    b1(mod << 6 | reg << 3 | rm); if (s >= 0) b1(s);
    if (br == 5 && !mod) b4(tg - idx); else if (mod == 2) b4(tg - idx - in[br]); else if (mod == 1) { int d = (s8)rnd(); b1(d); in[br] = tg - idx - (u32)(s32)d; } else in[br] = tg - idx;
}
static void modrm(int reg, int canreg) { if (canreg && rnd() & 1) { int r = (int)(rnd() & 7); if (keep5 && r == 5) r = 0; if (r == 4) r = 1; b1(0xc0 | reg << 3 | r); } else mem(reg); }
static int reg(void) { int r = (int)(rnd() & 7); if (r == 4 || (keep5 && r == 5)) r = 2; return r; }
static void one_ins(void)
{
    u32 r = rnd() % 100; int w16 = !(rnd() & 7), o, z; if (r < 3 && free_) { static const u8 sg[] = { 0x26, 0x2e, 0x36, 0x3e, 0x64, 0x65 }; b1(sg[rnd() % 6]); }
#define P16 if (w16) b1(0x66)
#define IZ if (w16) { b1((int)(val() & 255)); b1((int)(val() & 255)); } else b4(val())
    if (r < 25) { P16; o = (int)(rnd() & 7); z = (int)(rnd() % 6); b1(o << 3 | z); if (z < 4) modrm(reg(), 1); else if (z == 4) b1((int)val()); else { IZ; } }
    else if (r < 35) { P16; o = (int)(rnd() & 3); if (o == 2) o = 1; b1(0x80 | o); z = (int)(rnd() & 7); modrm(z, 1); if (o == 1) { IZ; } else b1((int)val()); }
    else if (r < 42) { P16; o = (int)(rnd() & 15); if ((o & 7) == 4 || (keep5 && (o & 7) == 5)) o ^= 3; b1(0x40 | o); }
    else if (r < 46) { o = reg(); b1(0x50 | o); if (rnd() & 1) b1(0x58 | reg()); }
    else if (r < 54) { P16; b1(0x88 | (int)(rnd() & 3)); modrm(reg(), 1); }
    else if (r < 58) { P16; o = (int)(rnd() & 1); b1(0xc6 | o); modrm(0, 1); if (!o) b1((int)val()); else { if (rnd() & 1) { IZ; } else if (w16) { b1(0); b1(0); } else b4(0); } }
    else if (r < 62) { b1(0x8d); mem(reg()); }
    else if (r < 72) { P16; o = (int)(rnd() % 6); z = (int)(rnd() & 7); if (z == 6) z = 4; b1((o < 2 ? 0xc0 : 0xce) + o); modrm(z, 1); if (o < 2) b1(rnd() & 3 ? (int)(rnd() & 31) : 1); }
    else if (r < 76) { P16; b1(0xf6 | (int)(rnd() & 1)); o = code[n - 1]; z = (int)(rnd() & 7); if (z == 1) z = 0; modrm(z, 1); if (z == 0) { if (o == 0xf6) b1((int)val()); else { IZ; } } }
    else if (r < 78) { P16; b1(rnd() & 1 ? 0x84 : 0x85); modrm(reg(), 1); }
    else if (r < 80) { P16; b1(rnd() & 1 ? 0x86 : 0x87); modrm(reg(), 1); }
    else if (r < 82) { b1(0xfe | (int)(rnd() & 1)); modrm((int)(rnd() & 1), 1); }
    else if (r < 83) { b1(0xff); modrm(6, 1); }
    else if (r < 87) { b1(0x0f); b1(0x90 | (int)(rnd() & 15)); modrm(0, 1); }
    else if (r < 90) { static const u8 t[] = { 0xb6, 0xb7, 0xbe, 0xbf }; b1(0x0f); b1(t[rnd() & 3]); modrm(reg(), 1); }
    else if (r < 92) { if (rnd() & 1) { b1(0x0f); b1(0xaf); modrm(reg(), 1); } else { b1(0x6b); modrm(reg(), 1); b1((int)val()); } }
    else if (r < 94) { b1(0x0f); b1(rnd() & 1 ? 0xa4 : 0xac); modrm(reg(), 1); b1((int)(rnd() & 31)); }
    else if (r < 96) { static const u8 t[] = { 0x98, 0x99, 0xf5, 0xf8, 0xf9, 0x90, 0x9f, 0x9e }; if (rnd() & 1) { P16; } b1(t[rnd() & 7]); }
    else if (r < 97) { b1(0x0f); b1(0xc8 | reg()); }
    else if (r < 98) { b1(0x68); b4(val()); b1(0x6a); b1((int)val()); }
    else if (r < 99 && free_) { static const u8 t[] = { 0xa4, 0xa5, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xa6 }; in[6] = BUF + 600 + (rnd() & 255); in[7] = BUF + 600 + (rnd() & 1023); in[1] = rnd() & 63; if (rnd() & 1) b1(0xf3); P16; b1(t[rnd() & 7]); }
    else { b1(0xa0 | (int)(rnd() & 3)); b4(BUF + 600 + (rnd() & 1023)); }
}
extern int faults; static int undef_ok;
/* flags that mean nothing: a TEST makes new ones */
static void defined(int from) { int i = from; if (opt_exact) return; while (code[i] == 0x66 || code[i] == 0x26 || code[i] == 0x2e || code[i] == 0x36 || code[i] == 0x3e || code[i] == 0x64 || code[i] == 0x65) i++; if (code[i] == 0xf6 || code[i] == 0xf7 || code[i] == 0x6b || (code[i] == 0x0f && (code[i + 1] == 0xaf || (code[i + 1] | 8) == 0xac)) || (code[i] >= 0xc0 && code[i] < 0xc2) || (code[i] >= 0xd0 && code[i] < 0xd4)) { b1(0x85); b1(0xc0); } }
static u8 save[BL], mine[BL]; static C386 a, b; static char msg[300];
static void show(const char *t, C386 *c) { int i; Cconws(t); for (i = 0; i < 8; i++) { sprintf(msg, "%08lx ", c->r[i]); Cconws(msg); } sprintf(msg, "ip %06lx fl %04lx\r\n", c->ip, c->fl); Cconws(msg); }
static long cookie(void) { long *p = *(long **)0x5a0L; if (p) for (; p[0]; p += 2) if (p[0] == 0x5f435055L && p[1] >= 20) cpu_type = (u16)p[1]; return 0; }
int main(int argc, char **argv)
{
    long k, cnt = argc > 1 ? atol(argv[1]) : 20000, done = 0, from; const char *f = argc > 2 ? argv[2] : ""; int i, bad = 0; u32 at = 0x140000UL, fm;
    t_ev[0] = 0; t_nev = 0; if (cnt < 0) { t_begin(); t_slice(); }
    use386 = 1; ramsize = 0x300000UL; mapsize = ramsize >> 3; can386 = 1; cpu020 = 1; cpu_type = 20; if (argc < 2) Supexec(cookie); op_movesr = 0x42c0;
    ram = Malloc(ramsize + 64); ram = (u8 *)(((long)ram + 31) & ~31L); vplane = Malloc(262144L); codemap = Malloc(mapsize + 64); memset(codemap, 0, mapsize + 64); jit_tabs = Malloc(65536L); jit_size = 100000L; jit_buf = Malloc(jit_size); jit3_size = 400000L; jit3_buf = Malloc(jit3_size); tab3 = Malloc(131072L); heads3 = Malloc(40000L);
    if (!heads3) { puts("memory"); return 1; }
    opt_step = strchr(f, 's') != 0; opt_exact = opt_step || strchr(f, 'e') != 0; fm = opt_exact ? 0x8d5 : 0xc1;
    if (strchr(f, 'x')) seed = 999;
    from = argc > 3 ? atol(argv[3]) : 0x7fffffffL;                /* prints the tests from this one on */
    if (argc < 2) Cconws("20000 pieces of random 386 code, compiled and interpreted. This takes a while.\r\n");
    jit_init(); jit3_init(); pm = 1;
    for (k = 0; k < cnt && bad < 6; k++)
    {
        if (k >= from && (sprintf(msg, "%ld seed %lx at %lx\r\n", k, seed, at), Cconws(msg), 1)) ;
        int m; u32 s0; m = opt_step || rnd() & 1 ? 1 : 2 + (int)(rnd() % 8); s0 = seed;
        for (i = 0; i < 8; i++) in[i] = val(); in[4] = BUF + 1200 + (rnd() & 60); if (m > 1 || rnd() & 1) in[5] = BUF + 900 + (rnd() & 63);
        n = 0; free_ = 1; keep5 = m > 1; for (i = 0; i < m && n < 150; i++) { int was = n; one_ins(); defined(was); if (m > 1) free_ = 0; } if (m > 1 && in[5] - BUF > 1000) continue; b1(0xf4); b1(0x90);
        if (m > 1) free_ = 0; at += 256; if (at > 0x1f0000UL) { at = 0x140000UL; jit3_flush(); }
        memcpy(ram + at, code, n); for (i = 0; i < (k ? 12 : BL / 4); i++) ((u32 *)save)[k ? rnd() & 511 : i] = rnd(); memcpy(ram + BUF, save, BL);
        memset(&a, 0, sizeof a); for (i = 0; i < 8; i++) a.r[i] = in[i]; a.big = a.sbig = 1; a.ip = at; a.fl = (rnd() & 0x8d5) | 2; b = a;
        c3 = a; halted = 0; faults = 0; for (i = 0; i < 40 && !halted && !faults; i++) step386(); if (faults) { if (k >= from) { sprintf(msg, "%ld fault at %lx: %02x %02x %02x\r\n", k, a.ip, ram[a.ip], ram[a.ip + 1], ram[a.ip + 2]); Cconws(msg); } dpmi_reset(); pm = 1; continue; } a = c3; memcpy(mine, ram + BUF, BL); memcpy(ram + BUF, save, BL);
        if (k >= from) { sprintf(msg, "%ld:", k); Cconws(msg); for (i = 0; i < n; i++) { sprintf(msg, " %02x", code[i]); Cconws(msg); } Cconws("\r\n"); show("  ", &b); }
        c3 = b; halted = 0; b = c3; ctx.cyc = 1000; slow3 = 0; ctx.pend = 0; run_cpu3(); if (faults) { dpmi_reset(); pm = 1; } b.ip = b.ip; if (slow3) continue; done++;
        for (i = 0; i < 8 && a.r[i] == c3.r[i]; i++) ;
        if (i < 8 || a.ip != c3.ip || (undef_ok == 0 && (a.fl ^ c3.fl) & fm) || memcmp(mine, ram + BUF, BL))
        {
            C386 c = c3; bad++; sprintf(msg, "differs, test %ld:", k); Cconws(msg); for (i = 0; i < n; i++) { sprintf(msg, " %02x", code[i]); Cconws(msg); } Cconws("\r\n"); show("  in   ", &b); show("  want ", &a); show("  got  ", &c); for (i = 0; i < BL; i++) if (mine[i] != ram[BUF + i]) { sprintf(msg, "  memory %lx: %02x, want %02x\r\n", BUF + i, ram[BUF + i], mine[i]); Cconws(msg); break; }
        }
    }
    sprintf(msg, "%ld compared, %d differ\r\n", done, bad); Cconws(msg); if (argc < 2) { Cconws("Press a key.\r\n"); Crawcin(); } return bad != 0;
}
