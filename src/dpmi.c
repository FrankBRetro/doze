/* Doze: the DPMI host, version 0.9, for programs with 32 bits (and 16). It is part of the PC, as a BIOS would be: INT 31 is done here,
   and a program that calls real mode has its registers kept until 0F FF 40, where the call comes back to.
   No paging, and no protection: a selector is only where memory begins.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "pm.h"
#include "sys.h"
#include "jit.h"
#include <string.h>
extern u16 fs16, gs16;
#define EAX c3.r[0]
#define ECX c3.r[1]
#define EDX c3.r[2]
#define EBX c3.r[3]
#define ESP c3.r[4]
#define ESI c3.r[6]
#define EDI c3.r[7]
#define NLDT 1024
#define HCS 0x0f                /* our own code at F0000 */
#define HSS 0x17                /* and our stacks there */
static struct { u32 b, l; u8 acc, big, own, one; } ldt[NLDT];   /* own: the program it belongs to, 0 free; one: 0002 has made it */
#define NBLK 256
static struct { u32 a, n; u8 own; } blk[NBLK]; static int nblk;         /* memory from 501, by address */
typedef struct { u16 sel; u32 ip; } PTR;
static PTR vec[256], exc[32];
static struct { PTR vec[256], exc[32]; u16 ss, sp, psp, env; u8 w32; int depth; } prog[5]; static int level;     /* programs that start others */
static struct { PTR to; u32 regs; u16 es; } cb[16];
typedef struct { C386 c; CPU r; u16 hi[8], fs, gs; u8 kind, was; u32 a; } FRAME;
#define is32 (prog[level].w32)
static FRAME fr[16]; static int depth;
enum { K_SIM, K_INT, K_IRQ, K_ALLOC, K_FREE, K_SIZE, K_RMIRQ, K_CALLB };
#define PTRREG(r) (is32 ? (r) : (r) & 0xffff)

/* ---- selectors ---- */
int dpmi_seg(int sel, u32 *base, u16 *big)
{
    int i = sel >> 3; if (!(sel & 4) || i >= NLDT || !ldt[i].own || !(ldt[i].acc & 0x80)) return 0;
    *base = ldt[i].b; *big = (u16)(ldt[i].big & 0x40 ? 1 : 0); return 1;
}
u32 dpmi_limit(int sel) { return sel >> 3 < NLDT ? ldt[sel >> 3].l : 0; }
int dpmi_rights(int sel) { return sel >> 3 < NLDT ? ldt[sel >> 3].acc | (ldt[sel >> 3].big & 0xf0) << 8 : 0; }
static int newsel(int n)        /* n of them, one after the other. 0: there are no more */
{
    int i, k;
    for (i = 16; i + n <= NLDT; i++)
    {
        for (k = 0; k < n && !ldt[i + k].own; k++) ;
        if (k < n) { i += k; continue; }
        for (k = 0; k < n; k++) { ldt[i + k].b = 0; ldt[i + k].l = 0; ldt[i + k].acc = 0xf2; ldt[i + k].big = is32 ? 0x40 : 0; ldt[i + k].own = (u8)level; ldt[i + k].one = 0; }
        return i << 3 | 7;
    }
    return 0;
}
static int mksel(u32 b, u32 l, int acc, int big) { int s = newsel(1); if (s) { ldt[s >> 3].b = b; ldt[s >> 3].l = l; ldt[s >> 3].acc = (u8)acc; ldt[s >> 3].big = (u8)big; } return s; }
static int good(int sel) { return sel & 4 && sel >> 3 < NLDT && sel >> 3 > 2 && ldt[sel >> 3].own; }
static void reload(void) { int i; u16 g; u32 b; for (i = 0; i < 6; i++) if (dpmi_seg(c3.s[i], &b, &g)) { c3.b[i] = b; if (i == 1) c3.big = g; else if (i == 2) c3.sbig = g; } }

/* ---- memory above the first megabyte ---- */
#define EXT0 0x110000UL
static u32 freemem(u32 *all)
{
    u32 a = EXT0, big = 0, sum = 0; int i;
    for (i = 0; i <= nblk; i++) { u32 e = i < nblk ? blk[i].a : (ramsize - vesa_frame) & ~0xfffUL; if (e > a) { sum += e - a; if (e - a > big) big = e - a; } if (i < nblk) a = blk[i].a + blk[i].n; }
    if (all) *all = sum; return big;
}
static u32 getmem(u32 n)        /* 0: there is not enough */
{
    u32 a = EXT0; int i, k; n = (n + 0xfff) & ~0xfffUL; if (!n || nblk >= NBLK) return 0;
    for (i = 0; i <= nblk; i++) { u32 e = i < nblk ? blk[i].a : (ramsize - vesa_frame) & ~0xfffUL; if (e > a && e - a >= n) break; if (i < nblk) a = blk[i].a + blk[i].n; }
    if (i > nblk) return 0;
    for (k = nblk; k > i; k--) blk[k] = blk[k - 1];
    blk[i].a = a; blk[i].n = n; blk[i].own = (u8)level; nblk++; return a;
}
static int findmem(u32 a) { int i; for (i = 0; i < nblk; i++) if (blk[i].a == a) return i; return -1; }
static void freeblk(int i) { nblk--; for (; i < nblk; i++) blk[i] = blk[i + 1]; }

/* ---- between the modes ---- */
static FRAME *keep(int kind) { FRAME *f = &fr[depth < 15 ? depth++ : 15]; f->kind = (u8)kind; f->was = pm; f->c = c3; f->r = cpu; memcpy(f->hi, hi16, 16); f->fs = fs16; f->gs = gs16; return f; }
static void rpush(int v) { rSP = (rSP - 2) & 0xffff; wrw(LIN(sSS, rSP), v); }
static void hoststack(void) { sSS = 0xf000; rSP = 0x8000 - (depth - 1 & 3) * 0x1400; }
static void rcall(int cs, int ip, int withfl)           /* real mode code, which comes back to 0F FF 40 */
{
    if (withfl) rpush(cpu.fl);
    rpush(0xf000); rpush(0x1000); sCS = (u16)cs; cpu.ip = (u16)ip; pm = 0;
}
static void rint_(int n) { int f = cpu.fl; rpush(f); cpu.fl &= ~(F_I | F_T); if (n == 0x2f && rAX == 0x1687) { dpmi_2f(); rpush(0xf000); rpush(0x1000); sCS = 0xf000; cpu.ip = 0x1014; pm = 0; return; } rcall(rdw((u32)n * 4 + 2), rdw((u32)n * 4), 0); }
/* INT n of a program in protected mode that nobody there wants: real mode's, with the same registers */
static void reflect(int n, int kind)
{
    FRAME *f = keep(kind); int i;
    for (i = 0; i < 8; i++) { cpu.r[i] = f->c.r[i] & 0xffff; hi16[i] = (u16)(f->c.r[i] >> 16); }
    cpu.fl = (u16)(f->c.fl & 0xfd5) | 2; sDS = sES = prog[level].psp; hoststack(); rint_(n);
}
static void simulate(int what, u32 a, int n)            /* 0300 0301 0302: the registers are at a */
{
    static const u8 at[8] = { 28, 24, 20, 16, 255, 8, 4, 0 }; int i, k = (int)(ECX & 0xffff); FRAME *f = keep(K_SIM); f->a = a;
    for (i = 0; i < 8; i++) if (i != 4) { u32 v = rl(a + at[i]); cpu.r[i] = v & 0xffff; hi16[i] = (u16)(v >> 16); }
    cpu.fl = (u16)((rw_(a + 0x20) & 0xdd5) | 2); sES = (u16)rw_(a + 0x22); sDS = (u16)rw_(a + 0x24); fs16 = (u16)rw_(a + 0x26); gs16 = (u16)rw_(a + 0x28);
    sSS = (u16)rw_(a + 0x30); rSP = (u32)(u16)rw_(a + 0x2e); if (!sSS && !rSP) hoststack();
    if (k > 512) k = 512; for (i = k - 1; i >= 0; i--) rpush(rw_(f->c.b[2] + (f->c.sbig ? f->c.r[4] : f->c.r[4] & 0xffff) + 2 * i));
    if (what == 0) { cpu.fl |= F_I; rint_(n); } else { cpu.fl |= F_I; rcall(rw_(a + 0x2c), rw_(a + 0x2a), what == 2); }
}
static void err(int v) { c3.fl |= F_C; EAX = (EAX & 0xffff0000UL) | (u32)v; }
static void back(void)          /* 0F FF 40: real mode has done it */
{
    FRAME *f; u32 a; int i, v; static const u8 at[8] = { 28, 24, 20, 16, 255, 8, 4, 0 };
    if (!depth) return;
    f = &fr[--depth]; c3 = f->c; pm = 1;
    switch (f->kind)
    {
    case K_SIM:
        a = f->a; for (i = 0; i < 8; i++) if (i != 4) wl(a + at[i], (u32)hi16[i] << 16 | (cpu.r[i] & 0xffff));
        ww_(a + 0x20, cpu.fl); ww_(a + 0x22, sES); ww_(a + 0x24, sDS); ww_(a + 0x26, fs16); ww_(a + 0x28, gs16); c3.fl &= ~(u32)F_C; break;
    case K_INT: for (i = 0; i < 8; i++) if (i != 4) c3.r[i] = (c3.r[i] & 0xffff0000UL) | (cpu.r[i] & 0xffff); c3.fl = (c3.fl & ~0x8d5UL) | (cpu.fl & 0x8d5); break;
    case K_IRQ: break;
    case K_ALLOC:
        if (cpu.fl & F_C) { err((int)rAX); EBX = (EBX & 0xffff0000UL) | (rBX & 0xffff); break; }
        i = (int)(f->a); v = 0; { u32 n = f->a, b = (u32)(rAX & 0xffff) << 4; int s = newsel((int)((n + 0xffff) >> 16)); v = s; for (a = 0; a < n; a += 0x10000UL, s += 8) { ldt[s >> 3].b = b + a; ldt[s >> 3].l = is32 || n - a < 0x10000UL ? n - a - 1 : 0xffff; } }
        EAX = (EAX & 0xffff0000UL) | (rAX & 0xffff); EDX = (EDX & 0xffff0000UL) | (u32)v; c3.fl &= ~(u32)F_C; break;
    case K_FREE: case K_SIZE: if (cpu.fl & F_C) { err((int)rAX); EBX = (EBX & 0xffff0000UL) | (rBX & 0xffff); break; } c3.fl &= ~(u32)F_C; if (f->kind == K_FREE) { v = (int)f->a; if (good(v)) ldt[v >> 3].own = 0; } break;
    }
    cpu = f->r; memcpy(hi16, f->hi, 16); fs16 = f->fs; gs16 = f->gs;
}
static void dos(int kind, u32 a, int ax, int bx, int es)        /* INT 21 for ourselves */
{
    FRAME *f = keep(kind); f->a = a; rAX = (u32)ax; rBX = (u32)(u16)bx; cpu.fl = F_I | 2; hoststack(); sES = (u16)es; rint_(0x21);
}

/* ---- the beginning and the end of a program ---- */
int dpmi_2f(void)               /* INT 2F, real mode. 1: it was for us */
{
    if (!use386 || full386) return 0;
    if (rAX == 0x1687 && level < 4) { rAX = 0; rBX = 1; rCX = (rCX & 0xff00) | 3; rDX = 0x5a; rSI = 0; sES = 0xf000; rDI = 0x1008; return 1; }
    if (rAX == 0x1680) { idles++; rAX = 0x1600; return 1; }
    return 0;
}
static void enter(void)         /* the far call of real mode that wants to be protected */
{
    int ip, cs, i, want = (int)rAX & 1; u32 e;
    ip = rdw(LIN(sSS, rSP)); cs = rdw(LIN(sSS, rSP + 2)); rSP = (rSP + 4) & 0xffff;
    if (level) { memcpy(prog[level].vec, vec, sizeof vec); memcpy(prog[level].exc, exc, sizeof exc); }
    level++; prog[level].w32 = (u8)want; prog[level].ss = sSS; prog[level].sp = (u16)rSP; prog[level].psp = sES; prog[level].depth = depth; prog[level].env = (u16)rdw(LIN(sES, 0x2c));
    memset(vec, 0, sizeof vec); memset(exc, 0, sizeof exc);
    ldt[1].b = 0xf0000UL; ldt[1].l = 0xffff; ldt[1].acc = 0xfa; ldt[1].big = 0x40; ldt[1].own = 1; ldt[2].b = 0xf0000UL; ldt[2].l = 0xffff; ldt[2].acc = 0xf2; ldt[2].big = 0x40; ldt[2].own = 1;
    for (i = 0; i < 8; i++) c3.r[i] = cpu.r[i]; c3.fl = (cpu.fl & ~F_C) | 2;
    c3.s[1] = (u16)mksel((u32)cs << 4, 0xffff, 0xfa, 0); c3.s[3] = (u16)mksel((u32)sDS << 4, 0xffff, 0xf2, 0); c3.s[2] = sSS == sDS ? c3.s[3] : (u16)mksel((u32)sSS << 4, 0xffff, 0xf2, 0);
    c3.s[0] = (u16)mksel((u32)sES << 4, 0xff, 0xf2, 0); c3.s[4] = c3.s[5] = 0; c3.b[4] = c3.b[5] = 0;
    if (prog[level].env) { e = (u32)prog[level].env << 4; wrw(LIN(sES, 0x2c), mksel(e, 0xffff, 0xf2, 0)); ram_changed(LIN(sES, 0x2c), 2); }
    c3.ip = (u32)ip; pm = 1; reload(); if (level == 1) fpu_reset();
}
static void leave(int code)
{
    int i;
    for (i = 3; i < NLDT; i++) if (ldt[i].own >= level) ldt[i].own = 0;
    for (i = nblk - 1; i >= 0; i--) if (blk[i].own >= level) freeblk(i);
    for (i = 0; i < 16; i++) if (level == 1) cb[i].to.sel = 0;
    depth = prog[level].depth; wrw(LIN(prog[level].psp, 0x2c), prog[level].env);
    sSS = prog[level].ss; rSP = prog[level].sp; sDS = sES = prog[level].psp; rAX = (u32)code; cpu.fl = F_I | 2; sCS = 0xf000; cpu.ip = 0x1018; pm = 0;
    if (--level) { memcpy(vec, prog[level].vec, sizeof vec); memcpy(exc, prog[level].exc, sizeof exc); }
}
void dpmi_reset(void)
{
    static const u8 traps[] = { 0x0f,0xff,0x40,0xf4, 0xcb,0xf4,0xf4,0xf4, 0x0f,0xff,0x47,0xf4, 0x0f,0xff,0x48,0xf4, 0x0f,0xff,0x4a,0xf4, 0xcf,0xf4,0xf4,0xf4, 0xcd,0x21,0xf4 };
    int i; u32 a;
    memset(ldt, 0, sizeof ldt); nblk = level = depth = 0; pm = 0; for (i = 0; i < 16; i++) cb[i].to.sel = 0; for (i = 0; i < 8; i++) hi16[i] = 0; fs16 = gs16 = 0; fpu_reset();
    if (!use386 || full386) return;
    memcpy(ram + 0xf1000UL, traps, sizeof traps);
    for (i = 0; i < 16; i++) { a = 0xf1040UL + i * 4; ram[a] = 0x0f; ram[a + 1] = 0xff; ram[a + 2] = 0x44; }
    for (i = 0; i < 256; i++) { a = 0xf2000UL + i * 4; ram[a] = 0x0f; ram[a + 1] = 0xff; ram[a + 2] = 0x41; }
    for (i = 0; i < 32; i++) { a = 0xf2400UL + i * 4; ram[a] = 0x0f; ram[a + 1] = 0xff; ram[a + 2] = 0x46; }
    a = 0xf2500UL; ram[a] = 0x0f; ram[a + 1] = 0xff; ram[a + 2] = 0x43; ram[a + 4] = 0x0f; ram[a + 5] = 0xff; ram[a + 6] = 0x42; ram[a + 8] = 0x0f; ram[a + 9] = 0xff; ram[a + 10] = 0x45; ram[a + 12] = 0x0f; ram[a + 13] = 0xff; ram[a + 14] = 0x49; ram[a + 16] = 0xcb;
}

/* ---- interrupts and exceptions in protected mode ---- */
static void enterpm(PTR *p) { push3(c3.fl | 2, is32); push3(c3.s[1], is32); push3(c3.ip, is32); c3.fl &= ~(u32)(F_I | F_T); seg386(1, p->sel); c3.ip = p->ip; }
static void die(int n)
{
    static const char hx[] = "0123456789ABCDEF"; static char s[] = "\r\nDoze: exception 00 at 0000:00000000. The program is ended.\r\n"; int i; u32 v = c3.ip;
    s[18] = hx[n >> 4 & 15]; s[19] = hx[n & 15]; for (i = 0; i < 4; i++) s[24 + i] = hx[c3.s[1] >> (12 - 4 * i) & 15]; for (i = 7; i >= 0; i--) { s[29 + i] = hx[v & 15]; v >>= 4; }
    leave(0x4cff); for (i = 0; s[i]; i++) tty(s[i]);
}
static void unwanted(int n)     /* an INT that the program has not taken */
{
    int f = (int)(EAX >> 8 & 255);
    if (n == 0x21 && f == 0x4c) { leave((int)(EAX & 0xffff)); return; }
    if (n == 0x2f) { f = (int)(EAX & 0xffff); if (f == 0x1686) { EAX &= 0xffff0000UL; return; } if (f == 0x1680) { idles++; EAX &= 0xffffff00UL; return; } if (f == 0x168a) return; }
    reflect(n, K_INT);
}
int faults;                     /* how many, for the tests */
void dpmi_fault(int n, u32 e)
{
    C386 old; PTR p; faults++; n &= 31; p = exc[n];
    if (!p.sel) { if (n < 6 && vec[n].sel) { enterpm(&vec[n]); return; } die(n); return; }
    old = c3; c3.s[2] = HSS; reload(); ESP = 0x9000;
    push3(old.s[2], is32); push3(old.r[4], is32); push3(old.fl, is32); push3(old.s[1], is32); push3(old.ip, is32); push3(e, is32); push3(HCS, is32); push3(0x2500, is32);
    c3.fl &= ~(u32)(F_I | F_T); seg386(1, p.sel); c3.ip = p.ip;
}
static void int31(void);
void dpmi_int(int n)
{
    if (n == 0x31) { int31(); return; }
    if (n == 3 && exc[3].sel) { dpmi_fault(3, 0); return; }
    if (vec[n].sel) { u32 f = c3.fl; enterpm(&vec[n]); if (n > 0x1c) c3.fl |= f & F_I; return; }
    unwanted(n);
}
int dpmi_irq(int n)
{
    if (!level) return 0;
    if (pm) { if (vec[n].sel) enterpm(&vec[n]); else reflect(n, K_IRQ); return 1; }
    if (!vec[n].sel || depth > 12) return 0;
    keep(K_RMIRQ); pm = 1; memset(c3.r, 0, 32); c3.fl = 2; c3.s[0] = c3.s[2] = c3.s[3] = HSS; c3.s[1] = HCS; c3.s[4] = c3.s[5] = 0; reload(); ESP = 0x8e00 - (depth - 1 & 3) * 0x300;
    c3.ip = 0x2504; enterpm(&vec[n]); return 1;
}
static void unkeep(void) { FRAME *f; if (!depth) return; f = &fr[--depth]; c3 = f->c; cpu = f->r; memcpy(hi16, f->hi, 16); fs16 = f->fs; gs16 = f->gs; pm = f->was; }

static void setrm(u32 a)                                /* cpu from a structure of registers */
{
    static const u8 at[8] = { 28, 24, 20, 16, 255, 8, 4, 0 }; int i;
    for (i = 0; i < 8; i++) if (i != 4) { u32 v = rl(a + at[i]); cpu.r[i] = v & 0xffff; hi16[i] = (u16)(v >> 16); }
    cpu.fl = (u16)((rw_(a + 0x20) & 0xfd5) | 2); sES = (u16)rw_(a + 0x22); sDS = (u16)rw_(a + 0x24); fs16 = (u16)rw_(a + 0x26); gs16 = (u16)rw_(a + 0x28);
    cpu.ip = (u16)rw_(a + 0x2a); sCS = (u16)rw_(a + 0x2c); rSP = (u32)(u16)rw_(a + 0x2e); sSS = (u16)rw_(a + 0x30);
}
static void callback(int i)                             /* real mode calls the program */
{
    static const u8 at[8] = { 28, 24, 20, 16, 255, 8, 4, 0 }; int k; u32 b, a; u16 g; static int ss;
    if (i < 0 || i > 15 || !cb[i].to.sel || !dpmi_seg(cb[i].es, &b, &g)) return;
    a = b + cb[i].regs; for (k = 0; k < 8; k++) if (k != 4) wl(a + at[k], (u32)hi16[k] << 16 | cpu.r[k]);
    ww_(a + 0x20, cpu.fl); ww_(a + 0x22, sES); ww_(a + 0x24, sDS); ww_(a + 0x26, fs16); ww_(a + 0x28, gs16); ww_(a + 0x2a, cpu.ip); ww_(a + 0x2c, sCS); ww_(a + 0x2e, (int)rSP); ww_(a + 0x30, sSS);
    keep(K_CALLB); if (!good(ss)) ss = newsel(1); ldt[ss >> 3].b = (u32)sSS << 4; ldt[ss >> 3].l = 0xffff;
    pm = 1; c3.fl = 2; c3.s[0] = cb[i].es; c3.s[3] = (u16)ss; c3.s[2] = HSS; c3.s[1] = HCS; c3.s[4] = c3.s[5] = 0; reload(); ESI = rSP; EDI = cb[i].regs; ESP = 0x8e00 - (depth - 1 & 3) * 0x300;
    c3.ip = 0x2508; enterpm(&cb[i].to);
}
void dpmi_trap(int n)
{
    int k; u32 a; u16 s;
    switch (n)
    {
    case 0x40: back(); break;
    case 0x41: k = (int)((c3.ip - 0x2003) >> 2) & 255; a = pop3(is32); s = (u16)pop3(is32); c3.fl = pop3(is32); seg386(1, s); c3.ip = a; unwanted(k); break;
    case 0x42: unkeep(); break;
    case 0x43: pop3(is32); a = pop3(is32); s = (u16)pop3(is32); c3.fl = pop3(is32); { u32 sp = pop3(is32); u16 ss = (u16)pop3(is32); seg386(2, ss); ESP = sp; } if (!seg386(1, s)) die(13); else c3.ip = a; break;
    case 0x44: callback((int)((cpu.ip - 0x1043) >> 2)); break;
    case 0x45: a = c3.b[0] + PTRREG(EDI); setrm(a); if (depth) depth--; pm = 0; break;
    case 0x46: die((int)((c3.ip - 0x2403) >> 2) & 31); break;
    case 0x47: enter(); break;
    case 0x48: for (k = 0; k < 8; k++) c3.r[k] = cpu.r[k]; c3.r[3] |= (u32)hi16[3] << 16; c3.r[7] |= (u32)hi16[7] << 16; c3.s[3] = (u16)rAX; c3.s[0] = (u16)rCX; c3.s[2] = (u16)rDX; c3.s[1] = (u16)rSI; c3.s[4] = c3.s[5] = 0; c3.r[4] = c3.r[3]; c3.ip = c3.r[7]; c3.fl = cpu.fl; pm = 1; reload(); break;
    case 0x49: for (k = 0; k < 8; k++) { cpu.r[k] = c3.r[k] & 0xffff; hi16[k] = (u16)(c3.r[k] >> 16); } sDS = (u16)EAX; sES = (u16)ECX; sSS = (u16)EDX; sCS = (u16)ESI; rSP = EBX & 0xffff; cpu.ip = (u16)EDI; cpu.fl = (u16)((c3.fl & 0xfd5) | 2); pm = 0; break;
    }
}

/* ---- INT 31 ---- */
#define AX_(v) (EAX = (EAX & 0xffff0000UL) | (u32)(u16)(v))
#define BX_(v) (EBX = (EBX & 0xffff0000UL) | (u32)(u16)(v))
#define CX_(v) (ECX = (ECX & 0xffff0000UL) | (u32)(u16)(v))
#define DX_(v) (EDX = (EDX & 0xffff0000UL) | (u32)(u16)(v))
#define SI_(v) (ESI = (ESI & 0xffff0000UL) | (u32)(u16)(v))
#define DI_(v) (EDI = (EDI & 0xffff0000UL) | (u32)(u16)(v))
#define CXDX ((ECX & 0xffff) << 16 | (EDX & 0xffff))
static void getd(int i, u32 a) { u32 l = ldt[i].l; int g = l > 0xfffffUL ? 0x80 : 0; if (g) l >>= 12; ww_(a, (int)(l & 0xffff)); ww_(a + 2, (int)(ldt[i].b & 0xffff)); wb_(a + 4, (int)(ldt[i].b >> 16)); wb_(a + 5, ldt[i].acc); wb_(a + 6, (int)(l >> 16 & 15) | (ldt[i].big & 0x70) | g); wb_(a + 7, (int)(ldt[i].b >> 24)); }
static void setd(int i, u32 a) { int g = rb_(a + 6); u32 l = (u32)rw_(a) | (u32)(g & 15) << 16; if (g & 0x80) l = l << 12 | 0xfff; ldt[i].l = l; ldt[i].b = (u32)rw_(a + 2) | (u32)rb_(a + 4) << 16 | (u32)rb_(a + 7) << 24; ldt[i].acc = (u8)rb_(a + 5); ldt[i].big = (u8)(g & 0xf0); }
static void int31(void)
{
    int f = (int)(EAX & 0xffff), b = (int)(EBX & 0xffff), c = (int)(ECX & 0xffff), i, n; u32 a, v, w;
    c3.fl &= ~(u32)F_C;
    switch (f)
    {
    case 0x0000: n = newsel(c); if (!c || !n) err(0x8011); else AX_(n); return;
    case 0x0001: if (!good(b)) { err(0x8022); return; } ldt[b >> 3].own = 0; for (i = 0; i < 6; i++) if (i != 1 && i != 2 && (c3.s[i] | 3) == (b | 3)) { c3.s[i] = 0; c3.b[i] = 0; } return;
    case 0x0002: for (i = 3; i < NLDT; i++) if (ldt[i].own && ldt[i].one && ldt[i].b == (u32)b << 4) { AX_(i << 3 | 7); return; } n = mksel((u32)b << 4, 0xffff, 0xf2, 0); if (!n) { err(0x8011); return; } ldt[n >> 3].one = 1; AX_(n); return;
    case 0x0003: AX_(8); return;
    case 0x0006: if (!(b & 4) || b >> 3 >= NLDT || !ldt[b >> 3].own) { err(0x8022); return; } CX_(ldt[b >> 3].b >> 16); DX_(ldt[b >> 3].b); return;
    case 0x0007: case 0x0008: case 0x0009: case 0x000c:
        if (!good(b)) { err(0x8022); return; }
        i = b >> 3; if (f == 7) ldt[i].b = CXDX; else if (f == 8) ldt[i].l = CXDX; else if (f == 9) { ldt[i].acc = (u8)c; if (is32) ldt[i].big = (u8)(c >> 8 & 0xf0); } else setd(i, c3.b[0] + PTRREG(EDI));
        reload(); return;
    case 0x000a: if (!good(b) || !(n = newsel(1))) { err(good(b) ? 0x8011 : 0x8022); return; } i = n >> 3; ldt[i].b = ldt[b >> 3].b; ldt[i].l = ldt[b >> 3].l; ldt[i].big = ldt[b >> 3].big; ldt[i].acc = 0xf2; AX_(n); return;
    case 0x000b: if (!good(b)) { err(0x8022); return; } getd(b >> 3, c3.b[0] + PTRREG(EDI)); return;
    case 0x000d: i = b >> 3; if (!(b & 4) || i < 3 || i > 15 || ldt[i].own) { err(0x8011); return; } ldt[i].own = (u8)level; ldt[i].acc = 0xf2; ldt[i].b = ldt[i].l = 0; ldt[i].big = is32 ? 0x40 : 0; return;
    case 0x000e: case 0x000f: a = c3.b[0] + PTRREG(EDI); for (n = 0; n < c; n++, a += 10) { i = rw_(a); if (!good(i)) { err(0x8022); CX_(n); return; } if (f == 14) getd(i >> 3, a + 2); else setd(i >> 3, a + 2); } reload(); return;
    case 0x0100: dos(K_ALLOC, (u32)b << 4, 0x4800, b, 0); return;
    case 0x0101: n = (int)(EDX & 0xffff); if (!good(n)) { err(9); return; } dos(K_FREE, (u32)n, 0x4900, 0, (int)(ldt[n >> 3].b >> 4)); return;
    case 0x0102: n = (int)(EDX & 0xffff); if (!good(n)) { err(9); return; } ldt[n >> 3].l = ((u32)b << 4) - 1; dos(K_SIZE, 0, 0x4a00, b, (int)(ldt[n >> 3].b >> 4)); return;
    case 0x0200: b &= 255; CX_(rdw((u32)b * 4 + 2)); DX_(rdw((u32)b * 4)); return;
    case 0x0201: b &= 255; wrw((u32)b * 4 + 2, c); wrw((u32)b * 4, (int)(EDX & 0xffff)); return;
    case 0x0202: case 0x0204: b &= 255; if (f == 0x202 && b > 31) { err(0x8021); return; } { PTR *p = f == 0x202 ? &exc[b] : &vec[b]; if (p->sel) { CX_(p->sel); v = p->ip; } else { CX_(HCS); v = (f == 0x202 ? 0x2400 : 0x2000) + b * 4; } if (is32) EDX = v; else DX_(v); } return;
    case 0x0203: case 0x0205: b &= 255; if ((f == 0x203 && b > 31) || (c && !(c & 4))) { err(0x8021); return; } { PTR *p = f == 0x203 ? &exc[b] : &vec[b]; v = PTRREG(EDX); if ((c | 3) == HCS && v >= 0x2000 && v < 0x2480) p->sel = 0; else { p->sel = (u16)c; p->ip = v; } } return;
    case 0x0300: case 0x0301: case 0x0302: simulate(f & 3, c3.b[0] + PTRREG(EDI), b & 255); return;
    case 0x0303: for (i = 0; i < 16; i++) if (!cb[i].to.sel) break; if (i == 16) { err(0x8015); return; } cb[i].to.sel = c3.s[3]; cb[i].to.ip = PTRREG(ESI); cb[i].es = c3.s[0]; cb[i].regs = PTRREG(EDI); CX_(0xf000); DX_(0x1040 + i * 4); return;
    case 0x0304: i = ((int)(EDX & 0xffff) - 0x1040) >> 2; if (c != 0xf000 || i < 0 || i > 15) { err(0x8024); return; } cb[i].to.sel = 0; return;
    case 0x0305: AX_(0); BX_(0xf000); CX_(0x1004); SI_(HCS); if (is32) EDI = 0x2510; else DI_(0x2510); return;
    case 0x0306: BX_(0xf000); CX_(0x100c); SI_(HCS); if (is32) EDI = 0x250c; else DI_(0x250c); return;
    case 0x0400: AX_(0x005a); BX_(5); CX_((ECX & 0xff00) | 3); DX_(0x0870); return;
    case 0x0500:
        a = c3.b[0] + PTRREG(EDI); v = freemem(&w); for (i = 0; i < 12; i++) wl(a + 4 * i, 0xffffffffUL); wl(a, v); wl(a + 4, v >> 12); wl(a + 8, v >> 12); wl(a + 12, (ramsize - vesa_frame) >> 12); wl(a + 16, (ramsize - vesa_frame) >> 12); wl(a + 20, w >> 12); wl(a + 24, (ramsize - vesa_frame) >> 12); wl(a + 28, w >> 12); return;
    case 0x0501: a = getmem((u32)b << 16 | (u32)c); if (!a) { err(0x8013); return; } BX_(a >> 16); CX_(a); SI_(a >> 16); DI_(a); return;
    case 0x0502: i = findmem((ESI & 0xffff) << 16 | (EDI & 0xffff)); if (i < 0) { err(0x8023); return; } freeblk(i); return;
    case 0x0503:
        i = findmem((ESI & 0xffff) << 16 | (EDI & 0xffff)); if (i < 0) { err(0x8023); return; } n = i; v = (((u32)b << 16 | (u32)c) + 0xfff) & ~0xfffUL; if (!v) { err(0x8021); return; }
        w = i + 1 < nblk ? blk[i + 1].a : (ramsize - vesa_frame) & ~0xfffUL; a = blk[i].a;
        if (a + v > w) { u32 o = blk[i].n; a = getmem(v); if (!a) { err(0x8013); return; } i = findmem((ESI & 0xffff) << 16 | (EDI & 0xffff)); memcpy(ram + a, ram + blk[i].a, o < v ? o : v); ram_changed(a, o < v ? o : v); freeblk(i); } else blk[i].n = v;
        BX_(a >> 16); CX_(a); SI_(a >> 16); DI_(a); return;
    case 0x0600: case 0x0601: case 0x0602: case 0x0603: case 0x0702: case 0x0703: return;
    case 0x0604: BX_(0); CX_(4096); return;
    case 0x0800: a = (u32)b << 16 | (u32)c; if (a >= ramsize) { err(0x8021); return; } return;
    case 0x0801: return;
    case 0x0900: case 0x0901: case 0x0902: i = c3.fl & F_I ? 1 : 0; if (f == 0x900) c3.fl &= ~(u32)F_I; else if (f == 0x901) c3.fl |= F_I; EAX = (EAX & 0xffffff00UL) | (u32)i; return;
    case 0x0e00: AX_(0x45); return;
    case 0x0e01: return;
    }
    err(0x8001);
}
