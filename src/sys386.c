/* Doze: the whole 386, for an operating system: descriptors with limits and rights, rings, gates, tasks, paging, virtual 8086 mode.
   An instruction that fails has done nothing, so it can be tried again. The small brother, for DPMI, is cpu386.c.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "jit.h"
#include "pm.h"
#include "sys.h"
#include "cores.h"
#include <string.h>
#ifdef HOST
#include <setjmp.h>
static jmp_buf jb;
#define MARK() _setjmp(jb)      /* without the signals: saving them is a call of the system on a Mac */
#define BACK() _longjmp(jb, 1)
#else
int sys_mark(void); void sys_back(void);                /* hw386.s: they keep d2-d7, a2-a6 and the stack */
#define MARK() sys_mark()
#define BACK() sys_back()
#endif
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
#define FT 0x100
#define FI 0x200
#define FD 0x400
#define FIOPL 0x3000
#define FNT 0x4000
#define FRF 0x10000UL
#define FVM 0x20000UL
#define PE (cr0 & 1)
#define PG (cr0 >> 31)
#ifdef HOST
#define PAE (PG && cr4 & 32)     /* of long mode, too */
#else
#define PAE 0
#endif
#define VM (c3.fl & FVM)
#define IOPL ((int)(c3.fl >> 12 & 3))

typedef struct { u32 lim; u8 acc, g; } SEG;             /* acc: present, DPL, kind; g: 40 for 32 bits */
static SEG sg[6];
static u32 cr0, cr2, cr3, dr[8], tr6[2], gdtb, idtb, ldtb, trb, ldtl, trl; static u16 gdtl, idtl, ldts, trs; static u8 trt, cpl;
u8 cpu486 = 1;                  /* what a 486 has more: WP and AC */
u8 full386;                     /* this 386 is used, and not the DPMI host's */
static struct { u32 r[8], ip, fl; } sv;                 /* as the instruction began */
static struct { C386 c; SEG g[6]; u8 cpl; } hv; static u8 heavy;        /* before a change of segments */
static int xn, dn; static u32 xe; static u8 delivering, ext, hold;      /* hold: no interrupt after MOV SS and STI */
static u8 lk; static u32 lkv;           /* an instruction with LOCK, while there are other cores; what it has read */
static u8 bvm;                  /* the BIOS works for a program in virtual 8086 mode, with paging */
long sys_faults[32];

#ifdef HOST
/* ---- 64 bits: see long64.h ---- */
typedef unsigned long long u64; typedef long long s64;
static u64 q[16], rip, efer, cr2q, fsq, gsq, kgsq, star, lstar, sfmask, pat = 0x0007040600070406ULL, sv_rip, sv_rsp;
static u32 cr4;
static u8 lma, l64, cs64;       /* long mode; the registers are in q; the code segment has code with 64 bits */
static u8 quiet, in_frame, frame_cpl;
u8 cpu64;                       /* there is such a processor: CPUID says so */
#else
#define lma 0
#define l64 0
#define cs64 0
#define cpu64 0
#endif
static void exc(int n, u32 e) { xn = n; xe = e; BACK(); }
#define gp(e) exc(13, e)
#define ud() exc(6, 0)

/* The PC's cores see each other's writes in their order, and a long all at once. An Arm processor has to be told so */
#if defined(HOST) && defined(__aarch64__)
#define SEEN() do { if (cores_n > 1) __asm__ __volatile__ ("dmb ishld" : : : "memory"); } while (0)
#define ORDER() do { if (cores_n > 1) __asm__ __volatile__ ("dmb ishst" : : : "memory"); } while (0)
#else
#define SEEN()
#define ORDER()
#endif

/* ---- paging. The TLB has an entry for each kind of access: user or not, write or not ---- */
#define NTLB 2048
static struct { u32 tag, phys; } tlb[NTLB];
static u32 fpage; static u8 *fwin;        /* the page that instructions come from: its address with 1 for ring 3 and 2 for valid, and where it is */
#ifdef HOST
static void tlb64(void);
#else
#define tlb64()
#endif
static void tlb_flush(void) { int i; fpage = 0; for (i = 0; i < NTLB; i++) tlb[i].tag = 0; tlb64(); }
static void pw(u32 a, u32 v) { u8 *p = ram + a; ORDER(); p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static u32 walk(u32 lin, int user, int wr)
{
    u32 d, t, e, a = (cr3 & 0xfffff000UL) + (lin >> 20 & 0xffc), b;
    d = rl(a); if (!(d & 1)) goto none;
    b = (d & 0xfffff000UL) + (lin >> 10 & 0xffc); t = rl(b); if (!(t & 1)) goto none;
    e = d & t; if (user && (!(e & 4) || (wr && !(e & 2)))) { cr2 = lin; exc(14, 5 | wr << 1); }
    if (wr && !user && cr0 & 0x10000UL && !(e & 2)) { cr2 = lin; exc(14, 3); }
    if (!(d & 32) && a < ramsize - 4) pw(a, d | 32);
    if ((t & (wr ? 96 : 32)) != (u32)(wr ? 96 : 32) && b < ramsize - 4) pw(b, t | (wr ? 96 : 32));
    return t & 0xfffff000UL;
none:
    cr2 = lin; exc(14, (u32)(wr << 1 | user << 2)); return 0;
}
#ifdef HOST
static u32 walk4(u64 lin, int user, int wr, int ex)     /* four levels, with NX, and pages of 4K, 2M and 1G. quiet: ffffffff instead of an exception */
{
    u32 at, b = cr3 & 0xfffff000UL, code = (u32)(wr << 1 | user << 2) | (ex && efer & 0x800 ? 16 : 0);
    u64 e, rights = 6, nx = 0;
    int k, sh;
    if (!lma)                                   /* PAE without long mode: three levels, and the first one has four entries without rights */
    {
        b = cr3 & 0xffffffe0UL;
    }
    else if ((lin + (1ULL << 47)) >> 48)
    {
        if (quiet)
        {
            return 0xffffffffUL;
        }
        gp(0);
    }
    for (k = lma ? 3 : 2; ; k--)
    {
        sh = 12 + 9 * k;
        at = b + ((u32)(lin >> sh & 511) << 3);
        e = (u64)rl(at + 4) << 32 | rl(at);
        if (!(e & 1))
        {
            break;
        }
        if (k == 2 && !lma)
        {
            if (e & 0x1e6)
            {
                gp(0);                          /* the real one says that when CR3 is loaded */
            }
            b = (u32)e & 0xfffff000UL;
            continue;
        }
        rights &= e;
        nx |= efer & 0x800 ? e >> 63 : 0;
        if (!k || (k < 3 && e & 128))
        {
            if ((user && !(rights & 4)) || (wr && !(rights & 2) && (user || cr0 & 0x10000UL)) || (ex && nx))
            {
                code |= 1;
                break;
            }
            if (!quiet && (e & (wr ? 96 : 32)) != (u32)(wr ? 96 : 32) && at < ramsize - 4)
            {
                pw(at, (u32)e | (wr ? 96 : 32));
            }
            return (u32)((e & 0xffffffffff000ULL & ~((1ULL << sh) - 1)) | (lin & ((1ULL << sh) - 1)));
        }
        if (!quiet && !(e & 32) && at < ramsize - 4)
        {
            pw(at, (u32)e | 32);
        }
        b = (u32)e & 0xfffff000UL;
    }
    if (quiet)
    {
        return 0xffffffffUL;
    }
    cr2q = lin;
    cr2 = (u32)lin;
    exc(14, code);
    return 0;
}
#else
#define walk4(a, b, c, d) walk(a, b, c)
#endif
static u32 phys(u32 lin, int user, int wr)
{
    u32 i, t; if (!PG) return lin;
    i = (lin >> 12 & 511) << 2 | user << 1 | wr; t = (lin & 0xfffff000UL) | 4 | user << 1 | wr;
    if (tlb[i].tag != t) { u32 p = PAE ? walk4(lin, user, wr, 0) & 0xfffff000UL : walk(lin, user, wr); tlb[i].phys = p; tlb[i].tag = t; }
    return tlb[i].phys | (lin & 0xfff);
}
/* memory as the processor's pins see it. C0000-FFFFF is ROM or nothing */
static void pb(u32 a, int v) { if (a >= 0xc0000UL && a < 0x100000UL) return; wb_(a, v); }
static u32 lrd(u32 a, int z, int user)
{
    u32 p, v; int i, n = 1 << z;
    if (PG && (a & 0xfff) + n > 0x1000) { for (v = 0, i = 0; i < n; i++) v |= (u32)rb_(phys(a + i, user, 0)) << (8 * i); return v; }
    p = phys(a, user, 0);
    if (p < ramsize - 4 && !vplanar) 
    {
        u8 *q = ram + p;
#ifdef HOST
        if (z == 2) memcpy(&v, q, 4); else if (z) { u16 w; memcpy(&w, q, 2); v = w; } else v = *q;
        SEEN(); return v;
#else
        return z == 2 ? (u32)(q[0] | q[1] << 8) | (u32)(q[2] | q[3] << 8) << 16 : (u32)(z ? q[0] | q[1] << 8 : q[0]);
#endif
    }
    if (IN_APIC(p)) return apic_rd(p);
    if (p >= 0xfe000000UL && chip_is(p)) return chip_rd(p, z);
    return z == 2 ? rl(p) : (u32)(z ? rw_(p) : rb_(p));
}
static void lwr(u32 a, u32 v, int z, int user)
{
    u32 p, q; int i, n = 1 << z;
    if (PG && (a & 0xfff) + n > 0x1000)
    {
        q = phys((a + n) & 0xfffff000UL, user, 1); (void)q; p = phys(a, user, 1);
        for (i = 0; i < n; i++) pb(phys(a + i, user, 1), (int)(v >> (8 * i) & 255));
        return;
    }
    p = phys(a, user, 1);
    if (p < ramsize - 4 && !vplanar && !codemap[p >> 3] && !codemap[(p + 3) >> 3])
    {
        u8 *q = ram + p;
#ifdef HOST
        ORDER(); if (z == 2) memcpy(q, &v, 4); else if (z) { u16 w = (u16)v; memcpy(q, &w, 2); } else *q = (u8)v;
#else
        q[0] = (u8)v; if (z) { q[1] = (u8)(v >> 8); if (z == 2) { v >>= 16; q[2] = (u8)v; q[3] = (u8)(v >> 8); } }
#endif
        return;
    }
    if (p >= 0xc0000UL && p < 0x100000UL) return;
    if (IN_APIC(p)) { apic_wr(p, v); return; }
    if (p >= 0xfe000000UL && chip_is(p)) { chip_wr(p, v, z); return; }
    if (z == 2) wl(p, v); else if (z) ww_(p, (int)(v & 0xffff)); else wb_(p, (int)(v & 255));
}
#define US (cpl == 3)
#define srd(a, z) lrd(a, z, 0)          /* the processor's own tables */
#define swr(a, v, z) lwr(a, v, z, 0)

/* ---- segments ---- */
static u32 ck(int s, u32 off, u32 n, int wr)
{
    SEG *g = &sg[s]; u32 last = off + n - 1; int a = g->acc;
    if (!(a & 0x80)) goto bad;
    if (a & 8) { if (wr || !(a & 2)) goto bad; } else if (wr && !(a & 2)) goto bad;
    if ((a & 12) == 4) { if (off <= g->lim || last < off || (!(g->g & 0x40) && last > 0xffff)) goto bad; }
    else if (last > g->lim || last < off) goto bad;
    return c3.b[s] + off;
bad:
    exc(s == 2 ? 12 : 13, 0); return 0;
}
/* z: 0 a byte, 1 a word, 2 a long */
static u32 rs(int s, u32 o, int z) { return lrd(ck(s, o, 1UL << z, 0), z, US); }
static void ws(int s, u32 o, u32 v, int z) { lwr(ck(s, o, 1UL << z, 1), v, z, US); }
static u32 getr(int i, int z) { return z == 2 ? c3.r[i] : z ? c3.r[i] & 0xffff : c3.r[i & 3] >> (i & 4 ? 8 : 0) & 255; }
static void setr(int i, u32 v, int z)
{
    if (z == 2) c3.r[i] = v; else if (z) c3.r[i] = (c3.r[i] & 0xffff0000UL) | (v & 0xffff);
    else if (i & 4) c3.r[i & 3] = (c3.r[i & 3] & 0xffff00ffUL) | (v & 255) << 8; else c3.r[i] = (c3.r[i] & 0xffffff00UL) | (v & 255);
}
/* the instruction's bytes come from one page nearly always. at: linear, in the page at fwin afterwards, or 0 if it is not memory */
static int window(u32 at)
{
    u32 p = (PAE ? walk4(at, US, 0, 1) : phys(at, US, 0)) & 0xfffff000UL;
    if (p >= ramsize - 4096 || (vplanar && (p & 0xffff0000UL) == 0xa0000UL)) { fpage = 0; return 0; }
    fwin = ram + p; fpage = (at & 0xfffff000UL) | 2 | US; return 1;
}
#define INWIN(a) (((a & 0xfffff000UL) | 2 | US) == fpage || window(a))
static u32 f8(void)
{
    u32 a = c3.b[1] + c3.ip; int n;
    if (c3.ip > sg[1].lim) gp(0);
    n = INWIN(a) ? fwin[a & 0xfff] : rb_(phys(a, US, 0)); c3.ip++; if (c3.ip - sv.ip > 15) gp(0); return (u32)n;
}
static u32 f16(void)
{
    u32 a = c3.b[1] + c3.ip, l;
    if ((a & 0xfff) < 0xffc && c3.ip - sv.ip < 13 && c3.ip < sg[1].lim && INWIN(a)) { u8 *p = fwin + (a & 0xfff); c3.ip += 2; return (u32)(p[0] | p[1] << 8); }
    l = f8(); return l | f8() << 8;
}
static u32 f32(void)
{
    u32 a = c3.b[1] + c3.ip, l;
    if ((a & 0xfff) < 0xffc && c3.ip - sv.ip < 11 && c3.ip + 3 <= sg[1].lim && c3.ip < 0xfffffff0UL && INWIN(a)) { u8 *p = fwin + (a & 0xfff); c3.ip += 4; return (u32)(p[0] | p[1] << 8) | (u32)(p[2] | p[3] << 8) << 16; }
    l = f16(); return l | f16() << 16;
}
#define SX8(v) ((u32)(s32)(s8)(v))
#define SX16(v) ((u32)(s32)(short)(v))
static u32 fimm(int z) { return z == 2 ? f32() : z ? f16() : f8(); }
static void push(u32 v, int big)
{
    u32 sp = ESP - (big ? 4 : 2);
    if (!c3.sbig) sp &= 0xffff;
    ws(2, sp, v, big ? 2 : 1); if (c3.sbig) ESP = sp; else setr(4, sp, 1);
}
/* the stack without taking away: n values deep */
static u32 peek(int n, int big) { u32 sp = ESP + (u32)n * (big ? 4 : 2); if (!c3.sbig) sp &= 0xffff; return rs(2, sp, big ? 2 : 1); }
static void addsp(u32 n) { if (c3.sbig) ESP += n; else setr(4, ESP + n, 1); }
static u32 pop(int big) { u32 v = peek(0, big); addsp(big ? 4 : 2); return v; }

/* ---- descriptors ---- */
typedef struct { u32 lo, hi, at; } DESC;
#define D_ACC(d) ((int)((d).hi >> 8 & 255))
#define D_DPL(d) ((int)((d).hi >> 13 & 3))
#define D_BASE(d) ((d).lo >> 16 | ((d).hi & 255) << 16 | ((d).hi & 0xff000000UL))
static u32 d_lim(DESC *d) { u32 l = (d->lo & 0xffff) | (d->hi & 0xf0000UL); return d->hi & 0x800000UL ? l << 12 | 0xfff : l; }
static int fetch(int sel, DESC *d)              /* 0: the table is not so long */
{
    u32 b, l, i = (u32)(sel & 0xfff8);
    if (sel & 4) { b = ldtb; l = ldts & 0xfffc ? ldtl : 0; if (!l) return 0; } else { b = gdtb; l = gdtl; }
    if (i + 7 > l) return 0;
    d->at = b + i; d->lo = srd(b + i, 2); d->hi = srd(b + i + 4, 2); return 1;
}
static void put(int s, int sel, DESC *d)
{
    if (!(d->hi & 0x100)) { d->hi |= 0x100; swr(d->at + 5, d->hi >> 8 & 255, 0); }
    c3.s[s] = (u16)sel; c3.b[s] = D_BASE(*d); sg[s].lim = d_lim(d); sg[s].acc = (u8)D_ACC(*d); sg[s].g = (u8)(d->hi >> 16 & 0xf0);
    if (s == 1)
    {
        c3.big = (u16)(d->hi >> 22 & 1);
#ifdef HOST
        cs64 = (u8)(lma && d->hi & 0x200000UL);
#endif
    } else if (s == 2) c3.sbig = (u16)(d->hi >> 22 & 1);
}
static void nullseg(int s, int sel) { c3.s[s] = (u16)sel; c3.b[s] = 0; sg[s].acc = 0; sg[s].lim = 0; sg[s].g = 0; }
static void realseg(int s, int sel)             /* real mode keeps the limit, virtual 8086 mode has its own */
{
    c3.s[s] = (u16)sel; c3.b[s] = (u32)(u16)sel << 4;
    if (VM) { sg[s].lim = 0xffff; sg[s].acc = 0xf3; sg[s].g = 0; if (s == 1) c3.big = 0; else if (s == 2) c3.sbig = 0; } else sg[s].acc = 0x93;
}
#define SEL(s) ((u32)((s) & 0xfffc))
static void stackseg(int sel, int pl, int x)    /* x: the exception if it is no good: 13, or 10 for one from a TSS */
{
    DESC d;
    if (!SEL(sel)) exc(x, 0);
    if (!fetch(sel, &d) || (sel & 3) != pl || D_DPL(d) != pl || (D_ACC(d) & 0x1a) != 0x12) exc(x, SEL(sel));
    if (!(d.hi & 0x8000)) exc(12, SEL(sel));
    put(2, sel, &d);
}
static void dataseg(int s, int sel, int x)
{
    DESC d; int a;
    if (!SEL(sel)) { nullseg(s, sel); return; }
    if (!fetch(sel, &d)) exc(x, SEL(sel));
    a = D_ACC(d); if (!(a & 16) || (a & 10) == 8 || ((a & 12) != 12 && ((sel & 3) > D_DPL(d) || cpl > D_DPL(d)))) exc(x, SEL(sel));
    if (!(a & 0x80)) exc(11, SEL(sel));
    put(s, sel, &d);
}
static void load(int s, int sel)
{
    sel &= 0xffff; if (!PE || VM) { realseg(s, sel); return; }
    if (s == 2) stackseg(sel, cpl, 13); else dataseg(s, sel, 13);
}
static void begin(void) { hv.c = c3; memcpy(hv.g, sg, sizeof sg); hv.cpl = cpl; heavy = 1; }
#define DONE() (heavy = 0)

/* ---- tasks ---- */
static void ldt_load(int sel, int x)
{
    DESC d;
    if (!SEL(sel)) { ldts = (u16)sel; ldtl = 0; ldtb = 0; return; }
    if (sel & 4 || !fetch(sel, &d) || (D_ACC(d) & 31) != 2) exc(x, SEL(sel));
    if (!(d.hi & 0x8000)) exc(x == 10 ? 10 : 11, SEL(sel));
    ldts = (u16)sel; ldtb = D_BASE(d); ldtl = d_lim(&d);
}
enum { T_JMP, T_CALL, T_IRET };
static void task(int sel, DESC *d, int how, int haserr, u32 e)
{
    int big = D_ACC(*d) & 8, obig = trt & 8, i, z = big ? 2 : 1; u32 b = D_BASE(*d), l = d_lim(d), n[8], ip, f, cr = cr3; int sr[6], ld, old = trs;
    static const u8 order[8] = { 0, 1, 2, 3, 4, 5, 6, 7 }; DESC cs;
    if (!(d->hi & 0x8000)) exc(11, SEL(sel));
    if (l < (u32)(big ? 0x67 : 0x2b)) exc(10, SEL(sel));
    /* the old one is kept */
    f = c3.fl; if (how == T_IRET) f &= ~(u32)FNT;
    if (obig)
    {
        swr(trb + 0x20, c3.ip, 2); swr(trb + 0x24, f, 2); for (i = 0; i < 8; i++) swr(trb + 0x28 + 4 * order[i], c3.r[i], 2);
        for (i = 0; i < 6; i++) swr(trb + 0x48 + 4 * i, c3.s[i], 1);
    }
    else
    {
        swr(trb + 0x0e, c3.ip, 1); swr(trb + 0x10, f, 1); for (i = 0; i < 8; i++) swr(trb + 0x12 + 2 * i, c3.r[i], 1);
        for (i = 0; i < 4; i++) swr(trb + 0x22 + 2 * i, c3.s[i], 1);
    }
    if (big)
    {
        cr = srd(b + 0x1c, 2); ip = srd(b + 0x20, 2); f = srd(b + 0x24, 2); for (i = 0; i < 8; i++) n[i] = srd(b + 0x28 + 4 * i, 2);
        for (i = 0; i < 6; i++) sr[i] = (int)srd(b + 0x48 + 4 * i, 1); ld = (int)srd(b + 0x60, 1);
    }
    else
    {
        ip = srd(b + 0x0e, 1); f = srd(b + 0x10, 1); for (i = 0; i < 8; i++) n[i] = srd(b + 0x12 + 2 * i, 1) | 0xffff0000UL;
        for (i = 0; i < 4; i++) sr[i] = (int)srd(b + 0x22 + 2 * i, 1); sr[4] = sr[5] = 0; ld = (int)srd(b + 0x2a, 1);
    }
    if (how != T_CALL) { u32 at = gdtb + SEL(old) + 5; swr(at, srd(at, 0) & ~2UL, 0); }
    if (how == T_CALL) { swr(b, (u32)old, 1); f |= FNT; }
    if (how != T_IRET) { d->hi |= 0x200; swr(d->at + 5, d->hi >> 8 & 255, 0); }
    trs = (u16)sel; trb = b; trl = l; trt = (u8)(D_ACC(*d) & 15); cr0 |= 8;
    if (big && PG && cr != cr3) { cr3 = cr; tlb_flush(); }
    /* from here on, what goes wrong belongs to the new one */
    for (i = 0; i < 8; i++) c3.r[i] = n[i];
    c3.ip = ip; c3.fl = (f & 0x77fd5UL) | 2; for (i = 0; i < 6; i++) nullseg(i, sr[i]); cpl = (u8)(VM ? 3 : sr[1] & 3);
    for (i = 0; i < 8; i++) sv.r[i] = c3.r[i]; sv.ip = ip; sv.fl = c3.fl; begin();
    ldt_load(ld, 10);
    if (VM) for (i = 0; i < 6; i++) realseg(i, sr[i]);
    else
    {
        if (!SEL(sr[1]) || !fetch(sr[1], &cs) || (D_ACC(cs) & 0x18) != 0x18 || (D_ACC(cs) & 4 ? D_DPL(cs) > (sr[1] & 3) : D_DPL(cs) != (sr[1] & 3))) exc(10, SEL(sr[1]));
        if (!(cs.hi & 0x8000)) exc(11, SEL(sr[1]));
        stackseg(sr[2], cpl, 10); put(1, sr[1], &cs); dataseg(0, sr[0], 10); dataseg(3, sr[3], 10); dataseg(4, sr[4], 10); dataseg(5, sr[5], 10);
    }
    if (haserr) push(e, z == 2);
    if (c3.ip > sg[1].lim) gp(0);
    DONE();
}
static void taskgate(DESC *g, int how, int haserr, u32 e)
{
    DESC d; int sel = (int)(g->lo >> 16);
    if (sel & 4 || !fetch(sel, &d) || (D_ACC(d) & 0x17) != 1) exc(how == T_JMP || !delivering ? 13 : 10, SEL(sel));
    task(sel, &d, how, haserr, e);
}
/* the stack for ring pl, from the TSS */
static void inner(int pl, int *ss, u32 *sp)
{
    u32 a = trt & 8 ? 4 + 8UL * pl : 2 + 4UL * pl;
    if (a + (trt & 8 ? 5 : 3) > trl) exc(10, SEL(trs));
    if (trt & 8) { *sp = srd(trb + a, 2); *ss = (int)srd(trb + a + 4, 1); } else { *sp = srd(trb + a, 1); *ss = (int)srd(trb + a + 2, 1); }
}

/* ---- interrupts ---- */
static void intr32(int n, int soft, int haserr, u32 e);
#ifdef HOST
static void intr64(int n, int soft, int haserr, u32 e);
#endif
static void intr(int n, int soft, int haserr, u32 e)
{
#ifdef HOST
    if (lma)
    {
        intr64(n, soft, haserr, e);
        return;
    }
#endif
    intr32(n, soft, haserr, e);
}
static void intr32(int n, int soft, int haserr, u32 e)
{
    DESC g, d; int t, big, sel, pl, ss; u32 off, sp, f = c3.fl, osp = ESP, x = ext; int os_ = c3.s[2], ocs = c3.s[1]; u16 v86[4];
    if (!PE)
    {
        if ((u32)n * 4 + 3 > idtl) exc(13, 0);
        begin(); push(f, 0); push(c3.s[1], 0); push(c3.ip, 0); c3.fl &= ~(u32)(FI | FT); off = srd(idtb + (u32)n * 4, 2); c3.ip = off & 0xffff; realseg(1, (int)(off >> 16)); DONE(); return;
    }
    if ((u32)n * 8 + 7 > idtl) gp((u32)n * 8 + 2 + x);
    g.at = idtb + (u32)n * 8; g.lo = srd(g.at, 2); g.hi = srd(g.at + 4, 2); t = D_ACC(g) & 31;
    if (t != 5 && t != 6 && t != 7 && t != 14 && t != 15) gp((u32)n * 8 + 2 + x);
    if (soft && D_DPL(g) < cpl) gp((u32)n * 8 + 2);
    if (!(g.hi & 0x8000)) exc(11, (u32)n * 8 + 2 + x);
    if (t == 5) { taskgate(&g, T_CALL, haserr, e); return; }
    big = t & 8; sel = (int)(g.lo >> 16); off = (g.lo & 0xffff) | (big ? g.hi & 0xffff0000UL : 0);
    if (!SEL(sel)) gp(x);
    if (!fetch(sel, &d) || (D_ACC(d) & 0x18) != 0x18 || D_DPL(d) > cpl) gp(SEL(sel) + x);
    if (!(d.hi & 0x8000)) exc(11, SEL(sel) + x);
    pl = D_ACC(d) & 4 ? cpl : D_DPL(d); begin();
    if (VM && pl) gp(SEL(sel) + x);
    if (pl < cpl)
    {
        inner(pl, &ss, &sp); v86[0] = c3.s[5]; v86[1] = c3.s[4]; v86[2] = c3.s[3]; v86[3] = c3.s[0]; c3.fl &= ~FVM; cpl = (u8)pl;
        stackseg(ss, pl, 10); ESP = sp;
        if (f & FVM) { for (t = 0; t < 4; t++) push(v86[t], big); nullseg(0, 0); nullseg(3, 0); nullseg(4, 0); nullseg(5, 0); }
        push((u32)os_, big); push(osp, big);
    }
    push(f, big); push((u32)ocs, big); push(c3.ip, big); if (haserr) push(e, big);
    if (!(g.hi & 0x100)) c3.fl &= ~(u32)FI;
    c3.fl &= ~(FT | FNT | FRF | FVM);
    put(1, (sel & 0xfffc) | pl, &d); c3.ip = off; if (off > sg[1].lim) gp(x);
    DONE();
}
static const u8 has_err[32] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 0 };
/* the exception xn: from a fault, or on the way to another one */
static void restore(void)
{
    int i;
#ifdef HOST
    if (in_frame)
    {
        cpl = frame_cpl;
        in_frame = 0;
    }
    quiet = 0;
    if (l64)
    {
        rip = sv_rip;
        q[4] = sv_rsp;
        c3.fl = sv.fl;
        heavy = 0;
        return;
    }
#endif
    if (heavy) { c3 = hv.c; memcpy(sg, hv.g, sizeof sg); cpl = hv.cpl; heavy = 0; }
    for (i = 0; i < 8; i++) c3.r[i] = sv.r[i]; c3.ip = sv.ip; c3.fl = sv.fl;
}
static int contrib(int n) { return n == 0 || (n >= 10 && n <= 13); }
#ifdef FAULTLOG
int fault_log(int n, u32 e, u32 cr2, u32 cs, u32 ip, int cpl, int again);
#endif
static void deliver(void)
{
    restore();
    if (xn < 0) { xn = 0; return; }             /* LOCK: another core was there first. Once more */
#ifdef FAULTLOG
    fault_log(xn, xe, cr2, c3.s[1], c3.ip, cpl, delivering);
#endif
    if (delivering)
    {
        if (dn == 8 && core_me) { cores->init[core_me] = 1; halted = 1; delivering = 0; return; }
        if (dn == 8) { pc_boot(); delivering = 0; return; }                     /* the third: a real PC starts again */
        if ((contrib(dn) && contrib(xn)) || (dn == 14 && (xn == 14 || contrib(xn)))) { xn = 8; xe = 0; }
    }
    delivering = 1; dn = xn; ext = 1; sys_faults[xn & 31]++;
    if (has_err[xn] || xn == 14) c3.fl |= FRF;
    intr(xn, 0, PE && has_err[xn], xe); delivering = 0; ext = 0;
}
/* 0-255 from outside */
static void outside(int n)
{
    int i;
#ifdef HOST
    sv_rip = rip;
    sv_rsp = q[4];
#endif
    for (i = 0; i < 8; i++) sv.r[i] = c3.r[i]; sv.ip = c3.ip; sv.fl = c3.fl; delivering = 1; dn = 32; ext = 1; intr(n, 0, 0, 0); delivering = 0; ext = 0; }

/* ---- far ways ---- */
static int os, as, ovr;
static void codeseg(int sel, u32 ip, int how)   /* the same ring: JMP and CALL */
{
    DESC d, t; int a, pl, big, n, i, ss, oss; u32 off, sp, osp, back = c3.ip; u32 par[32]; int ocs = c3.s[1];
    if (!SEL(sel)) gp(0);
    if (!fetch(sel, &d)) gp(SEL(sel));
    a = D_ACC(d);
    if ((a & 0x18) == 0x18)
    {
        if (a & 4 ? D_DPL(d) > cpl : (sel & 3) > cpl || D_DPL(d) != cpl) gp(SEL(sel));
        if (!(a & 0x80)) exc(11, SEL(sel));
        if (!os) ip &= 0xffff;
        if (ip > d_lim(&d)) gp(0);
        begin(); if (how == T_CALL) { push((u32)ocs, os); push(back, os); }
        put(1, (sel & 0xfffc) | cpl, &d); c3.ip = ip; DONE(); return;
    }
    if (a & 16) gp(SEL(sel));
    if (D_DPL(d) < cpl || D_DPL(d) < (sel & 3)) gp(SEL(sel));
    switch (a & 15)
    {
    case 1: case 9: if (sel & 4) gp(SEL(sel)); task(sel, &d, how, 0, 0); return;
    case 5: if (!(a & 0x80)) exc(11, SEL(sel)); taskgate(&d, how, 0, 0); return;
    case 4: case 12: break;
    default: gp(SEL(sel));
    }
    if (!(a & 0x80)) exc(11, SEL(sel));
    big = a & 8; sel = (int)(d.lo >> 16); off = (d.lo & 0xffff) | (big ? d.hi & 0xffff0000UL : 0); n = (int)(d.hi & 31);
    if (!SEL(sel)) gp(0);
    if (!fetch(sel, &t) || (D_ACC(t) & 0x18) != 0x18 || D_DPL(t) > cpl) gp(SEL(sel));
    if (!(t.hi & 0x8000)) exc(11, SEL(sel));
    if (how == T_JMP && !(D_ACC(t) & 4) && D_DPL(t) != cpl) gp(SEL(sel));
    begin(); pl = D_ACC(t) & 4 ? cpl : D_DPL(t);
    if (how == T_CALL)
    {
        if (pl < cpl)
        {
            oss = c3.s[2]; osp = ESP; for (i = 0; i < n; i++) par[i] = peek(i, big);
            inner(pl, &ss, &sp); cpl = (u8)pl; stackseg(ss, pl, 10); ESP = sp; push((u32)oss, big); push(osp, big); for (i = n - 1; i >= 0; i--) push(par[i], big);
        }
        push((u32)ocs, big); push(back, big);
    }
    put(1, (sel & 0xfffc) | cpl, &t); c3.ip = off; if (off > sg[1].lim) gp(0);
    DONE();
}
static void farto(int sel, u32 ip, int call)
{
    sel &= 0xffff;
    if (PE && !VM) { codeseg(sel, ip, call ? T_CALL : T_JMP); return; }
    if (!os) ip &= 0xffff;
    if (ip > sg[1].lim) gp(0);
    begin(); if (call) { push(c3.s[1], os); push(c3.ip, os); } realseg(1, sel); c3.ip = ip; DONE();
}
static void setfl(u32 v, int big)
{
    u32 m = 0x0dd5; if (cpl == 0) m |= FIOPL; if (cpl <= IOPL || !PE) m |= FI;
    m |= FNT; if (big && cpu486) m |= 0x40000UL; if (big && cpu64) m |= 0x200000UL; c3.fl = ((c3.fl & ~m) | (v & m) | 2) & ~FRF;
}
/* after a way out: segments that the outer ring must not have */
static void strip(void) { int i; for (i = 0; i < 6; i++) if (i != 1 && i != 2 && (sg[i].acc & 0x1c) != 0x1c && sg[i].acc & 0x80 && (sg[i].acc >> 5 & 3) < cpl) nullseg(i, 0); }
/* RETF and IRET: CS:IP and the flags are taken from the stack. k: bytes to drop */
static void farback(int iret, u32 k)
{
    u32 ip = peek(0, os), f = iret ? peek(2, os) : 0, sp; int cs = (int)(peek(1, os) & 0xffff), n = iret ? 3 : 2, pl, ss, i; DESC d; u16 v[4];
    if (!os) ip &= 0xffff;
    if (!PE || VM)
    {
        if (iret && VM && IOPL < 3) gp(0);
        if (ip > sg[1].lim) gp(0);
        begin(); addsp((u32)n * (os ? 4 : 2) + k); realseg(1, cs); c3.ip = ip; if (iret) setfl(f, os); DONE(); return;
    }
    if (iret && c3.fl & FNT) { int b = (int)srd(trb, 1); if (b & 4 || !fetch(b, &d) || (D_ACC(d) & 0x17) != 3) exc(10, SEL(b)); task(b, &d, T_IRET, 0, 0); return; }
    if (iret && os && f & FVM && cpl == 0)
    {
        sp = peek(3, 1); ss = (int)(peek(4, 1) & 0xffff); for (i = 0; i < 4; i++) v[i] = (u16)peek(5 + i, 1);       /* ES DS FS GS */
        c3.fl = (f & 0x77fd5UL) | 2; cpl = 3; realseg(1, cs); realseg(2, ss); realseg(0, v[0]); realseg(3, v[1]); realseg(4, v[2]); realseg(5, v[3]); ESP = sp; c3.ip = ip & 0xffff; return;
    }
    if (!SEL(cs)) gp(0);
    pl = cs & 3; if (!fetch(cs, &d) || (D_ACC(d) & 0x18) != 0x18 || pl < cpl || (D_ACC(d) & 4 ? D_DPL(d) > pl : D_DPL(d) != pl)) gp(SEL(cs));
    if (!(d.hi & 0x8000)) exc(11, SEL(cs));
    if (ip > d_lim(&d)) gp(0);
    begin();
    if (pl > cpl)
    {
        u32 at = (u32)n + (k >> (os ? 2 : 1)); sp = peek((int)at, os); ss = (int)(peek((int)at + 1, os) & 0xffff);
        if (iret) setfl(f, os);
        cpl = (u8)pl; stackseg(ss, pl, 13); if (c3.sbig) ESP = os ? sp : sp; else setr(4, sp, 1);
        if (k) addsp(k);
        put(1, cs, &d); strip();
    }
    else { if (iret) setfl(f, os); addsp((u32)n * (os ? 4 : 2) + k); put(1, cs, &d); }
    c3.ip = ip; DONE();
}

static void go(u32 ip) { if (!os) ip &= 0xffff; if (ip > sg[1].lim) gp(0); c3.ip = ip; }

/* ---- operands ---- */
static int m_mod, m_reg, m_rm, m_seg; static u32 m_off;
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
    m_off = o; m_seg = ovr >= 0 ? ovr : s;
}
static void mem(void) { modrm(); if (m_mod == 3) ud(); }
/* LOCK: writes v, if what was read is still there. Else the instruction is done again */
static u32 as_stored(u32 v, int z)
{
#ifndef HOST
    return z == 2 ? v >> 24 | (v >> 8 & 0xff00) | (v << 8 & 0xff0000UL) | v << 24 : z ? (v >> 8 & 255) | (v & 255) << 8 : v;
#else
    return v;
#endif
}
static void atomic(u32 v, int z)
{
    u32 at = ck(m_seg, m_off, 1UL << z, 1), p;
    if ((at & 0xfff) + (1U << z) > 0x1000 || (z && at & 1)) { lwr(at, v, z, US); return; }        /* nobody's lock is there */
    p = phys(at, US, 1);
    if (p >= ramsize - 4 || (p >= 0xa0000UL && p < 0x100000UL) || codemap[p >> 3]) { lwr(at, v, z, US); return; }
    if (!core_cas(ram + p, as_stored(lkv, z), as_stored(v, z), z)) { xn = -1; BACK(); }
}
static u32 ge(int z)
{
    if (m_mod == 3) return getr(m_rm, z);
    if (lk) return lkv = rs(m_seg, m_off, z);
    return rs(m_seg, m_off, z);
}
static void pe(u32 v, int z) { if (m_mod == 3) setr(m_rm, v, z); else if (lk) atomic(v, z); else ws(m_seg, m_off, v, z); }
static void fl(u32 mask, u32 v) { c3.fl = (c3.fl & ~mask) | (v & mask); }
static const u32 msk[3] = { 0xff, 0xffff, 0xffffffffUL };

/* ---- ports ---- */
static void iock(int port, int n)
{
    u32 b, w;
    if (!PE || (!VM && cpl <= IOPL)) return;
    if (!(trt & 8) || trl < 0x67) gp(0);
    b = srd(trb + 0x66, 1) + (port >> 3); if (b + 1 > trl) gp(0);
    w = srd(trb + b, 1) >> (port & 7); if (w & ((1 << n) - 1)) gp(0);
}
static u32 in(int p, int z) { iock(p, 1 << z); return sys_in(p, z); }
static void out(int p, u32 v, int z) { iock(p, 1 << z); sys_out(p, v, z); }

/* ---- strings ---- */
static u32 xreg(int i) { return as ? c3.r[i] : c3.r[i] & 0xffff; }
static void xadd(int i, u32 d) { if (as) c3.r[i] += d; else setr(i, c3.r[i] + d, 1); }
static void strop(int o, int s, int z)
{
    u32 d = c3.fl & FD ? (u32)0 - (1 << z) : 1UL << z, v;
    switch (o & 0xfe)
    {
    case 0xa4: v = rs(s, xreg(6), z); ws(0, xreg(7), v, z); xadd(6, d); xadd(7, d); break;
    case 0xa6: v = rs(s, xreg(6), z); alu386(7, v, rs(0, xreg(7), z), z); xadd(6, d); xadd(7, d); break;
    case 0xaa: ws(0, xreg(7), EAX, z); xadd(7, d); break;
    case 0xac: setr(0, rs(s, xreg(6), z), z); xadd(6, d); break;
    case 0xae: alu386(7, EAX, rs(0, xreg(7), z), z); xadd(7, d); break;
    case 0x6c: iock((int)(EDX & 0xffff), 1 << z); phys(ck(0, xreg(7), 1UL << z, 1), US, 1); v = sys_in((int)(EDX & 0xffff), z); ws(0, xreg(7), v, z); xadd(7, d); break;
    case 0x6e: iock((int)(EDX & 0xffff), 1 << z); v = rs(s, xreg(6), z); sys_out((int)(EDX & 0xffff), v, z); xadd(6, d); break;
    }
}
/* REP MOVS and STOS, up to the end of a page at once. 0: one by one, please */
static int many(int o, int s, int z)
{
    int mov = (o & 0xfe) == 0xa4; u32 k = xreg(1), n, a = 0, b, i, la = 0, lb; u8 *p;
    if (c3.fl & FD || k < 4) return 0;
    lb = c3.b[0] + xreg(7); n = 0x1000 - (lb & 0xfff);
    if (mov) { la = c3.b[s] + xreg(6); if (0x1000 - (la & 0xfff) < n) n = 0x1000 - (la & 0xfff); }
    if (k < n >> z) n = k; else n >>= z;
    if (n < 4) return 0;
    k = n; n <<= z;
    if (mov) a = phys(ck(s, xreg(6), n, 0), US, 0);
    b = phys(ck(0, xreg(7), n, 1), US, 1);
    if (b + n > ramsize || (b < 0x100000UL && b + n > 0xa0000UL) || (mov && (a + n > ramsize || (a < 0xc0000UL && a + n > 0xa0000UL) || (b > a && b < a + n)))) return 0;
    p = ram + b;
    if (mov) { memmove(p, ram + a, n); xadd(6, n); }
    else if (!z || EAX == 0) memset(p, (int)(EAX & 255), n);
    else for (i = 0; i < n; i++) p[i] = (u8)(EAX >> (8 * (i & ((1 << z) - 1))));
    xadd(7, n); xadd(1, (u32)0 - k); ram_changed(b, n); return 1;
}
static void again(void) { int i; for (i = 0; i < 8; i++) sv.r[i] = c3.r[i]; sv.fl = c3.fl; }
static void strings(int o, int rep, int z)
{
    int s = ovr >= 0 ? ovr : 3, n = 0;
    if (!rep) { strop(o, s, z); return; }
    while (xreg(1))
    {
        if (((o & 0xfe) == 0xa4 || (o & 0xfe) == 0xaa) && many(o, s, z)) n += 16;
        else { strop(o, s, z); xadd(1, (u32)-1); n++; }
        again(); if ((o & 0xf6) == 0xa6 && !(c3.fl & Z) == (rep == 0xf3)) break;
        if (n >= 64 && xreg(1)) { c3.ip = sv.ip; break; }      /* an interrupt may come in between */
    }
}

/* ---- the 387: its operand where fpu.c finds it ---- */
static int fpu(int o)
{
    static const u8 len[8][8] = { { 4, 4, 4, 4, 4, 4, 4, 4 }, { 4, 0, 4, 4, 28, 2, 28, 2 }, { 4, 4, 4, 4, 4, 4, 4, 4 }, { 4, 4, 4, 4, 0, 10, 0, 10 }, { 8, 8, 8, 8, 8, 8, 8, 8 }, { 8, 8, 8, 8, 108, 0, 108, 2 }, { 2, 2, 2, 2, 2, 2, 2, 2 }, { 2, 2, 2, 2, 10, 8, 10, 8 } };
    static const u8 wrs[8] = { 0, 0xcc, 0, 0x8e, 0, 0xce, 0, 0xce };
    u32 n, i, l, p, buf = ramsize; int w;
    if (cr0 & 12) exc(7, 0);
    modrm(); fpu16 = (u8)!os;
    if (m_mod == 3) return fpu_op(o, m_mod << 6 | m_reg << 3 | m_rm, 0);
    n = len[o & 7][m_reg]; if (!n) return 0;
    if (!os && n >= 28) n -= 14;
    w = wrs[o & 7] >> m_reg & 1; l = ck(m_seg, m_off, n, w);
    if (w) { phys(l, US, 1); phys(l + n - 1, US, 1); }
    if ((l & 0xfff) + n <= 0x1000 && (p = phys(l, US, w)) + n < ramsize && (p < 0xa0000UL || p >= 0x100000UL)) return fpu_op(o, m_mod << 6 | m_reg << 3 | m_rm, p);
    ramsize += 4096; for (i = 0; i < n; i++) ram[buf + i] = (u8)(w ? 0 : lrd(l + i, 0, US));
    w |= fpu_op(o, m_mod << 6 | m_reg << 3 | m_rm, buf) ? 0 : 2; ramsize -= 4096;           /* there is a page more, for this */
    if (w == 1) for (i = 0; i < n; i++) lwr(l + i, ram[buf + i], 0, US);
    return w < 2;
}

/* ---- the BIOS, which is in C: 0F FF n in F000, from real or virtual 8086 mode ---- */
u8 sys_again;                   /* the BIOS has started the PC again */
u8 *sys_bios(u32 lin) { u32 p = bvm ? phys(lin, 1, 1) : lin; return ram + (p < ramsize ? p : ramsize); }
static void bios(int n)
{
    int i; CPU b;
    for (i = 0; i < 8; i++) cpu.r[i] = c3.r[i] & 0xffff;
    for (i = 0; i < 4; i++) cpu.s[i] = c3.s[i];
    cpu.ip = (u16)c3.ip; cpu.fl = (u16)((c3.fl & 0xfd5) | 2); b = cpu; bvm = (u8)(PG != 0);
    pc_trap(n); bvm = 0; if (sys_again) { sys_again = 0; return; }
    for (i = 0; i < 8; i++) c3.r[i] = (c3.r[i] & 0xffff0000UL) | (cpu.r[i] & 0xffff);
    for (i = 0; i < 4; i++) if (cpu.s[i] != b.s[i]) realseg(i, cpu.s[i]);
    c3.ip = cpu.ip; if (!VM) c3.fl = (c3.fl & ~0xfd5UL) | (cpu.fl & 0xfd5);
}

static int vsel(int sel, DESC *d)               /* LAR LSL VERR VERW: may this be seen? */
{
    if (!SEL(sel) || !fetch(sel, d)) return 0;
    if ((D_ACC(*d) & 0x1c) == 0x1c) return 1;
    return D_DPL(*d) >= cpl && D_DPL(*d) >= (sel & 3);
}
static void zf(int on) { if (on) c3.fl |= Z; else c3.fl &= ~(u32)Z; }
static void ring0(void) { if (cpl) gp(0); }
#ifdef HOST
#include "long64.h"
static void tlb64(void)
{
    int i;
    ctag = 0;
    for (i = 0; i < NTQ; i++)
    {
        tr[i].tag = tw[i].tag = 0;
    }
}
#endif
static void two(void)           /* 0F ... */
{
    int o = (int)f8(), z = os ? 2 : 1, n, r; u32 v, t, a; DESC d;
    if (o >= 0x80 && o < 0x90) { v = os ? f32() : SX16(f16()); if (cond386(o & 15)) go(c3.ip + v); return; }
    if (o >= 0x90 && o < 0xa0) { modrm(); pe((u32)cond386(o & 15), 0); return; }
    if (o >= 0xc8 && o < 0xd0) { v = c3.r[o & 7]; if (!os) setr(o & 7, 0, 1); else c3.r[o & 7] = v >> 24 | (v >> 8 & 0xff00) | (v << 8 & 0xff0000UL) | v << 24; return; }
    switch (o)
    {
    case 0xff: if ((PE && !VM) || c3.b[1] != 0xf0000UL) break; n = (int)f8(); bios(n); return;
    case 0x00:
        if (!PE || VM) break;
        modrm();
        switch (m_reg)
        {
        case 0: pe(ldts, m_mod == 3 ? z : 1); return; case 1: pe(trs, m_mod == 3 ? z : 1); return;
        case 2: ring0(); ldt_load((int)ge(1), 13); return;
        case 3: ring0(); n = (int)ge(1); if (!SEL(n)) gp(0); if (n & 4 || !fetch(n, &d) || (D_ACC(d) & 0x17) != 1) gp(SEL(n)); if (!(d.hi & 0x8000)) exc(11, SEL(n));
            swr(d.at + 5, (d.hi >> 8 & 255) | 2, 0); trs = (u16)n; trb = D_BASE(d); trl = d_lim(&d); trt = (u8)((D_ACC(d) & 15) | 2); return;
        case 4: case 5: n = (int)ge(1); if (!vsel(n, &d)) { zf(0); return; } r = D_ACC(d); zf(r & 16 && (m_reg == 4 ? (r & 10) != 8 : (r & 10) == 2)); return;
        }
        break;
    case 0x01:
        modrm();
        switch (m_reg)
        {
        case 0: case 1: if (m_mod == 3) break; ws(m_seg, m_off, m_reg ? idtl : gdtl, 1); ws(m_seg, m_off + 2, m_reg ? idtb : gdtb, 2); return;
        case 2: case 3: if (m_mod == 3) break; ring0(); if (VM) gp(0); t = rs(m_seg, m_off, 1); v = rs(m_seg, m_off + 2, 2); if (!os) v &= 0xffffffUL; if (m_reg == 2) { gdtl = (u16)t; gdtb = v; } else { idtl = (u16)t; idtb = v; } return;
        case 4: pe(cr0, m_mod == 3 ? z : 1); return;
        case 6: ring0(); v = ge(1); if (!PE && v & 1) tlb_flush(); cr0 = (cr0 & ~14UL) | (v & 15); return;
        case 7: if (m_mod == 3) break; ring0(); tlb_flush(); return;
        }
        break;
    case 0x02: case 0x03:
        if (!PE || VM) break;
        modrm(); n = (int)ge(1); if (!vsel(n, &d)) { zf(0); return; }
        r = D_ACC(d) & 31; if (!(r & 16) && (r == 0 || r == 8 || r == 10 || r == 13 || (o == 3 ? r >= 4 && r != 9 && r != 11 : r == 6 || r == 7 || r == 14 || r == 15))) { zf(0); return; }
        zf(1); setr(m_reg, o == 2 ? d.hi & 0xf0ff00UL : d_lim(&d), z); return;
    case 0x06: ring0(); cr0 &= ~8UL; return; case 0x08: case 0x09: ring0(); return;
    case 0x20: modrm(); ring0(); if (VM) gp(0); switch (m_reg) { case 0: v = cr0; break; case 2: v = cr2; break; case 3: v = cr3; break;
#ifdef HOST
        case 4: if (cpu64) { v = cr4; break; }      /* or none */
            /* fall through */
#endif
        default: ud(); v = 0; } c3.r[m_rm] = v; return;
    case 0x22:
        modrm(); ring0(); if (VM) gp(0); v = c3.r[m_rm];
        switch (m_reg)
        {
#ifdef HOST
        case 0: if (cpu64) { set_cr0(v); return; } if (v >> 31 && !(v & 1)) gp(0);
#else
        case 0: if (v >> 31 && !(v & 1)) gp(0);
#endif
            cr0 = (v & (cpu486 ? 0xe005002fUL : 0x8000000fUL)) | 16; tlb_flush(); if (!PE) cpl = 0; return;
        case 2: cr2 = v; return; case 3: cr3 = v; tlb_flush(); return;
#ifdef HOST
        case 4: if (cpu64) { set_cr4(v); return; } break;
#endif
        }
        break;
    case 0x21: modrm(); ring0(); c3.r[m_rm] = dr[m_reg]; return; case 0x23: modrm(); ring0(); dr[m_reg] = c3.r[m_rm]; return;
    case 0x24: modrm(); ring0(); if (m_reg < 6) break; c3.r[m_rm] = tr6[m_reg & 1]; return; case 0x26: modrm(); ring0(); if (m_reg < 6) break; tr6[m_reg & 1] = c3.r[m_rm]; return;
    case 0xa0: case 0xa8: push(c3.s[o == 0xa0 ? 4 : 5], os); return;
    case 0xa1: case 0xa9: v = pop(os); load(o == 0xa1 ? 4 : 5, (int)v); return;
    case 0xa4: case 0xac: modrm(); v = ge(z); n = (int)f8(); pe(shd386(o == 0xac, v, getr(m_reg, z), n, z), z); return;
    case 0xa5: case 0xad: modrm(); v = ge(z); if (ECX & 31) pe(shd386(o == 0xad, v, getr(m_reg, z), (int)(ECX & 31), z), z); return;
    case 0xa3: case 0xab: case 0xb3: case 0xbb: case 0xba:
        modrm(); if (o == 0xba) { if (m_reg < 4) break; t = f8(); r = m_reg & 3; } else { r = o >> 3 & 3; t = getr(m_reg, z); if (m_mod != 3) { m_off += (u32)((z == 2 ? (s32)t : (s32)(short)t) >> (z + 3)) << z; if (!as) m_off &= 0xffff; } }
        v = ge(z); t &= (8 << z) - 1; fl(C, v >> t & 1);
        if (r) { a = 1UL << t; pe(r == 1 ? v | a : r == 2 ? v & ~a : v ^ a, z); } return;
    case 0xaf: { s32 x, y; modrm(); v = ge(z); t = getr(m_reg, z); if (z == 1) { x = (s32)(short)v * (s32)(short)t; setr(m_reg, (u32)x, 1); y = x != (s32)(short)x; } else { u32 h, l; smul64(v, t, &h, &l); c3.r[m_reg] = l; y = h != (l >> 31 ? 0xffffffffUL : 0); } fl(C | O, y ? C | O : 0); return; }
    case 0xb0: case 0xb1: modrm(); if (o == 0xb0) z = 0; v = ge(z); alu386(7, EAX, v, z); if (c3.fl & Z) pe(getr(m_reg, z), z); else setr(0, v, z); return;
    case 0xb2: case 0xb4: case 0xb5: mem(); v = rs(m_seg, m_off, z); load(o & 7, (int)rs(m_seg, m_off + (1 << z), 1)); setr(m_reg, v, z); return;
    case 0xb6: case 0xb7: modrm(); setr(m_reg, ge(o & 1), z); return;
    case 0xbe: modrm(); v = ge(0); setr(m_reg, SX8(v), z); return; case 0xbf: modrm(); v = ge(1); setr(m_reg, SX16(v), z); return;
    case 0xbc: modrm(); v = ge(z); if (!v) { zf(1); return; } for (n = 0; !(v >> n & 1); n++) ; zf(0); setr(m_reg, (u32)n, z); return;
    case 0xbd: modrm(); v = ge(z); if (!v) { zf(1); return; } for (n = 31; !(v >> n & 1); n--) ; zf(0); setr(m_reg, (u32)n, z); return;
    case 0xc0: case 0xc1: modrm(); if (o == 0xc0) z = 0; v = ge(z); t = getr(m_reg, z); a = alu386(0, v, t, z); pe(a, z); setr(m_reg, v, z); if (m_mod == 3) pe(a, z); return;
    }
#ifdef HOST
    if (cpu64 && newer(o, z)) return;
#endif
    ud();
}
/* LOCK is for few instructions, and only if they change memory */
static void locked(int o)
{
    u32 ip = c3.ip; int o2 = o == 15 ? (int)f8() : 0, m = (int)f8(), r = m >> 3 & 7, ok; c3.ip = ip;
    if (o < 0x40) ok = o == 15 ? o2 == 0xa3 || o2 == 0xab || o2 == 0xb3 || o2 == 0xbb || (o2 == 0xba && r > 3) || (o2 & 0xfe) == 0xb0 || (o2 & 0xfe) == 0xc0 : o < 0x38 && (o & 7) < 2;
    else ok = (o >= 0x80 && o < 0x84 && r != 7) || o == 0x86 || o == 0x87 || ((o == 0xf6 || o == 0xf7) && (r == 2 || r == 3)) || (o >= 0xfe && r < 2);
    if (!ok || m >> 6 == 3) ud();
}
static void step(void)
{
    int o, rep = 0, w, z, n, lock = 0; u32 v, t; ovr = -1; lk = 0; os = as = c3.big;
    for (;;)
    {
        o = (int)f8(); if (o & 0x80 ? o < 0xf0 || o > 0xf3 : (o & 0xe7) != 0x26 && (o < 0x64 || o > 0x67)) break;          /* no prefix */
        switch (o)
        {
        case 0x26: ovr = 0; continue; case 0x2e: ovr = 1; continue; case 0x36: ovr = 2; continue; case 0x3e: ovr = 3; continue; case 0x64: ovr = 4; continue; case 0x65: ovr = 5; continue;
        case 0x66: os = !c3.big; continue; case 0x67: as = !c3.big; continue; case 0xf2: case 0xf3: rep = o; continue; case 0xf0: lock = 1; continue;
        }
        break;
    }
    if (lock) { locked(o); lk = cores_on; }
    w = o & 1; z = w ? os ? 2 : 1 : 0;
    if (o < 0x40 && (o & 7) < 6)
    {
        int op = o >> 3 & 7;
        switch (o & 7)
        {
        case 0: case 1: modrm(); t = ge(z); v = alu386(op, t, getr(m_reg, z), z); if (op != 7) pe(v, z); break;
        case 2: case 3: modrm(); v = alu386(op, getr(m_reg, z), ge(z), z); if (op != 7) setr(m_reg, v, z); break;
        case 4: case 5: v = alu386(op, EAX, fimm(z), z); if (op != 7) setr(0, v, z); break;
        }
        return;
    }
    n = o & 7;
    if (o >= 0x40 && o < 0x50) { z = os ? 2 : 1; setr(n, incdec386(c3.r[n], o & 8, z), z); return; }
    if (o >= 0x50 && o < 0x58) { push(c3.r[n], os); return; }
    if (o >= 0x58 && o < 0x60) { v = pop(os); setr(n, v, os ? 2 : 1); return; }
    if (o >= 0x70 && o < 0x80) { v = f8(); if (cond386(o & 15)) go(c3.ip + SX8(v)); return; }
    if (o >= 0xb0 && o < 0xb8) { setr(n, f8(), 0); return; }
    if (o >= 0xb8 && o < 0xc0) { setr(n, fimm(os ? 2 : 1), os ? 2 : 1); return; }
    if (o >= 0x91 && o < 0x98) { z = os ? 2 : 1; v = getr(0, z); setr(0, getr(n, z), z); setr(n, v, z); return; }
    switch (o)
    {
    case 0x06: case 0x0e: case 0x16: case 0x1e: push(c3.s[o >> 3], os); break;
    case 0x07: case 0x1f: v = pop(os); load(o >> 3, (int)v); break; case 0x17: v = peek(0, os); n = os ? 4 : 2; { int b = c3.sbig; load(2, (int)v); if (b) ESP += n; else setr(4, ESP + n, 1); } hold = 1; break;
    case 0x0f:
#ifdef HOST
        rep386 = rep;
#endif
        two(); break;
    case 0x27: case 0x2f: { u32 al = EAX & 255, c = c3.fl & 1, a = 0, old = al, s = o == 0x2f ? (u32)-6 : 6; if ((al & 15) > 9 || c3.fl & A) { al += s; a = A; } if (old > 0x99 || c) { al += s * 16; c = 1; } else c = o == 0x2f && a && old < 6; setr(0, al, 0); fl(C | A | S | Z | P, szp386(al, 0) | c | a); break; }
    case 0x37: case 0x3f: { u32 ax = EAX & 0xffff; if ((ax & 15) > 9 || c3.fl & A) { ax = o == 0x37 ? ax + 0x106 : ax - 0x106; fl(C | A, C | A); } else fl(C | A, 0); setr(0, ax & 0xff0f, 1); break; }
    case 0x60: t = ESP; for (n = 0; n < 8; n++) push(n == 4 ? t : c3.r[n], os); break;
    case 0x61: { u32 r[8]; for (n = 0; n < 8; n++) r[n] = peek(7 - n, os); addsp(os ? 32 : 16); for (n = 0; n < 8; n++) if (n != 4) setr(n, r[n], os ? 2 : 1); break; }
    case 0x62: { s32 lo, hi, i; mem(); z = os ? 2 : 1; lo = (s32)rs(m_seg, m_off, z); hi = (s32)rs(m_seg, m_off + (1 << z), z); i = (s32)getr(m_reg, z); if (z == 1) { lo = (short)lo; hi = (short)hi; i = (short)i; } if (i < lo || i > hi) exc(5, 0); break; }
    case 0x63: if (!PE || VM) ud(); modrm(); v = ge(1); if ((v & 3) < (getr(m_reg, 1) & 3)) { pe((v & ~3UL) | (getr(m_reg, 1) & 3), 1); zf(1); } else zf(0); break;
    case 0x68: push(fimm(os ? 2 : 1), os); break; case 0x6a: v = f8(); push(SX8(v), os); break;
    case 0x69: case 0x6b:
        modrm(); z = os ? 2 : 1; v = ge(z); if (o == 0x69) t = fimm(z); else { t = f8(); t = SX8(t); }
        if (z == 1) { s32 x = (s32)(short)v * (s32)(short)t; setr(m_reg, (u32)x, 1); fl(C | O, x != (s32)(short)x ? C | O : 0); } else { u32 h, l; smul64(v, t, &h, &l); c3.r[m_reg] = l; fl(C | O, h != (l >> 31 ? 0xffffffffUL : 0) ? C | O : 0); } break;
    case 0x6c: case 0x6d: case 0x6e: case 0x6f: case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf: strings(o, rep, z); break;
    case 0x80: case 0x82: modrm(); t = ge(0); v = alu386(m_reg, t, f8(), 0); if (m_reg != 7) pe(v, 0); break;
    case 0x81: modrm(); t = ge(z); v = alu386(m_reg, t, fimm(z), z); if (m_reg != 7) pe(v, z); break;
    case 0x83: modrm(); t = ge(z); v = f8(); v = alu386(m_reg, t, SX8(v), z); if (m_reg != 7) pe(v, z); break;
    case 0x84: case 0x85: modrm(); alu386(4, ge(z), getr(m_reg, z), z); break;
    case 0x86: case 0x87: modrm(); lk = cores_on; v = ge(z); pe(getr(m_reg, z), z); setr(m_reg, v, z); break;
    case 0x88: case 0x89: modrm(); pe(getr(m_reg, z), z); break; case 0x8a: case 0x8b: modrm(); setr(m_reg, ge(z), z); break;
    case 0x8c: modrm(); if (m_reg > 5) ud(); if (m_mod == 3) setr(m_rm, c3.s[m_reg], os ? 2 : 1); else ws(m_seg, m_off, c3.s[m_reg], 1); break;
    case 0x8e: modrm(); if (m_reg > 5 || m_reg == 1) ud(); load(m_reg, (int)ge(1)); if (m_reg == 2) hold = 1; break;
    case 0x8d: mem(); setr(m_reg, m_off, os ? 2 : 1); break;
    case 0x8f: v = pop(os); modrm(); if (m_reg) ud(); pe(v, os ? 2 : 1); break;
    case 0x90: break;
    case 0x98: if (os) EAX = SX16(EAX); else setr(0, SX8(EAX), 1); break; case 0x99: if (os) EDX = EAX >> 31 ? 0xffffffffUL : 0; else setr(2, EAX & 0x8000 ? 0xffff : 0, 1); break;
    case 0x9a: v = fimm(os ? 2 : 1); n = (int)f16(); farto(n, v, 1); break; case 0xea: v = fimm(os ? 2 : 1); n = (int)f16(); farto(n, v, 0); break;
    case 0x9b: if ((cr0 & 10) == 10) exc(7, 0); break;
    case 0x9c: if (VM && IOPL < 3) gp(0); push((c3.fl & (cpu64 ? 0x247fd5UL : 0x47fd5UL)) | 2, os); break; case 0x9d: if (VM && IOPL < 3) gp(0); v = pop(os); setfl(v, os); break;
    case 0x9e: fl(0xd5, EAX >> 8); break; case 0x9f: setr(4, (c3.fl & 0xd5) | 2, 0); break;
    case 0xa0: case 0xa1: v = fimm(as ? 2 : 1); setr(0, rs(ovr >= 0 ? ovr : 3, v, z), z); break;
    case 0xa2: case 0xa3: v = fimm(as ? 2 : 1); ws(ovr >= 0 ? ovr : 3, v, EAX, z); break;
    case 0xa8: case 0xa9: alu386(4, EAX, fimm(z), z); break;
    case 0xc0: case 0xc1: modrm(); t = ge(z); pe(shift386(m_reg, t, (int)f8(), z), z); break;
    case 0xd0: case 0xd1: modrm(); pe(shift386(m_reg, ge(z), 1, z), z); break; case 0xd2: case 0xd3: modrm(); pe(shift386(m_reg, ge(z), (int)(ECX & 31), z), z); break;
    case 0xc2: v = f16(); t = pop(os); addsp(v); go(t); break; case 0xc3: go(pop(os)); break;
    case 0xc4: case 0xc5: mem(); z = os ? 2 : 1; v = rs(m_seg, m_off, z); load(o == 0xc4 ? 0 : 3, (int)rs(m_seg, m_off + (1 << z), 1)); setr(m_reg, v, z); break;
    case 0xc6: case 0xc7: modrm(); if (m_reg) ud(); pe(fimm(z), z); break;
    case 0xc8:
    {
        u32 k = f16(), f; int l = (int)(f8() & 31), i; push(EBP, os); f = ESP;
        if (l) { for (i = 1; i < l; i++) { u32 b = EBP - (os ? 4 : 2); if (c3.sbig) EBP = b; else setr(5, b, 1); push(rs(2, c3.sbig ? EBP : EBP & 0xffff, os ? 2 : 1), os); } push(f, os); }
        setr(5, f, c3.sbig ? 2 : 1); addsp((u32)0 - k); phys(ck(2, c3.sbig ? ESP : ESP & 0xffff, 1, 1), US, 1); break;
    }
    case 0xc9: if (c3.sbig) ESP = EBP; else setr(4, EBP, 1); v = pop(os); setr(5, v, os ? 2 : 1); break;
    case 0xca: case 0xcb: v = o == 0xca ? f16() : 0; farback(0, v); break;
    case 0xcc: intr(3, 1, 0, 0); break; case 0xcd: n = (int)f8(); if (VM && IOPL < 3) gp(0); intr(n, 1, 0, 0); break; case 0xce: if (c3.fl & O) intr(4, 1, 0, 0); break;
    case 0xcf: farback(1, 0); break;
    case 0xd4: v = f8(); if (!v) exc(0, 0); t = EAX & 255; t = (t / v) << 8 | t % v; setr(0, t, 1); fl(S | Z | P, szp386(t, 0)); break;
    case 0xd5: v = f8(); t = ((EAX & 255) + (EAX >> 8 & 255) * v) & 255; setr(0, t, 1); fl(S | Z | P, szp386(t, 0)); break;
    case 0xd6: setr(0, c3.fl & 1 ? 255 : 0, 0); break; case 0xd7: t = EBX + (EAX & 255); if (!as) t &= 0xffff; setr(0, rs(ovr >= 0 ? ovr : 3, t, 0), 0); break;
    case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf: if (!fpu(o)) ud(); break;
    case 0xe0: case 0xe1: case 0xe2: v = f8(); xadd(1, (u32)-1); if (xreg(1) && (o == 0xe2 || !(c3.fl & Z) == (o == 0xe0))) go(c3.ip + SX8(v)); break; case 0xe3: v = f8(); if (!xreg(1)) go(c3.ip + SX8(v)); break;
    case 0xe4: case 0xe5: case 0xec: case 0xed: n = o < 0xe8 ? (int)f8() : (int)(EDX & 0xffff); setr(0, in(n, z), z); break;
    case 0xe6: case 0xe7: case 0xee: case 0xef: n = o < 0xe8 ? (int)f8() : (int)(EDX & 0xffff); out(n, EAX & msk[z], z); break;
    case 0xe8: v = os ? f32() : SX16(f16()); push(c3.ip, os); go(c3.ip + v); break; case 0xe9: v = os ? f32() : SX16(f16()); go(c3.ip + v); break; case 0xeb: v = f8(); go(c3.ip + SX8(v)); break;
    case 0xf4: ring0(); halted = 1; break; case 0xf5: c3.fl ^= C; break; case 0xf8: fl(C, 0); break; case 0xf9: fl(C, 1); break;
    case 0xfa: if (PE && cpl > IOPL) gp(0); c3.fl &= ~(u32)FI; break; case 0xfb: if (PE && cpl > IOPL) gp(0); if (!(c3.fl & FI)) hold = 1; c3.fl |= FI; break;
    case 0xfc: c3.fl &= ~(u32)FD; break; case 0xfd: c3.fl |= FD; break;
    case 0xf6: case 0xf7:
        modrm(); v = ge(z);
        switch (m_reg)
        {
        case 0: case 1: alu386(4, v, fimm(z), z); break; case 2: pe(~v, z); break; case 3: pe(alu386(5, 0, v, z), z); break;
        case 4: if (z == 2) { umul64(EAX, v, &EDX, &t); EAX = t; fl(C | O, EDX ? C | O : 0); } else if (z) { t = (EAX & 0xffff) * v; setr(0, t, 1); setr(2, t >> 16, 1); fl(C | O, t >> 16 ? C | O : 0); } else { t = (EAX & 255) * v; setr(0, t, 1); fl(C | O, t > 255 ? C | O : 0); } break;
        case 5: if (z == 2) { smul64(EAX, v, &EDX, &t); EAX = t; fl(C | O, EDX != (t >> 31 ? 0xffffffffUL : 0) ? C | O : 0); } else { s32 x = z ? (s32)(short)EAX * (s32)(short)v : (s32)(s8)EAX * (s32)(s8)v; setr(0, (u32)x, 1); if (z) setr(2, (u32)x >> 16, 1); fl(C | O, x != (z ? (s32)(short)x : (s32)(s8)x) ? C | O : 0); } break;
        case 6: { u32 q, r; if (z == 2) { if (!v || !udiv64(EDX, EAX, v, &q, &r)) exc(0, 0); EAX = q; EDX = r; break; } t = z ? (EDX & 0xffff) << 16 | (EAX & 0xffff) : EAX & 0xffff; if (!v || t / v > msk[z]) exc(0, 0); q = t / v; r = t % v; if (z) { setr(0, q, 1); setr(2, r, 1); } else setr(0, q | r << 8, 1); break; }
        case 7: { u32 q, r; if (z == 2) { if (!v || !sdiv64(EDX, EAX, v, &q, &r)) exc(0, 0); EAX = q; EDX = r; break; }
            { s32 a = z ? (s32)((EDX & 0xffff) << 16 | (EAX & 0xffff)) : (s32)(short)EAX, b = z ? (s32)(short)v : (s32)(s8)v, l = z ? 32767 : 127; if (!b || (b == -1 && a < -l) || a / b > l || a / b < -l - 1) exc(0, 0); q = (u32)(a / b); r = (u32)(a % b); if (z) { setr(0, q, 1); setr(2, r, 1); } else setr(0, (q & 255) | (r & 255) << 8, 1); } break; }
        } break;
    case 0xfe: modrm(); if (m_reg > 1) ud(); pe(incdec386(ge(0), m_reg, 0), 0); break;
    case 0xff:
        modrm(); z = os ? 2 : 1;
        switch (m_reg)
        {
        case 0: case 1: pe(incdec386(ge(z), m_reg, z), z); break; case 2: v = ge(z); push(c3.ip, os); go(v); break; case 4: go(ge(z)); break; case 6: push(ge(z), os); break;
        case 3: case 5: if (m_mod == 3) ud(); v = rs(m_seg, m_off, z); farto((int)rs(m_seg, m_off + (1 << z), 1), v, m_reg == 3); break;
        case 7: ud();
        } break;
    default: ud();
    }
}

/* ---- from and to the engine for real mode ---- */
void sys_reset(void)
{
    int i; cr0 = 16; cr2 = cr3 = 0; gdtb = idtb = ldtb = trb = 0; gdtl = 0; idtl = 0x3ff; ldts = trs = 0; ldtl = trl = 0; trt = 0; cpl = 0; heavy = delivering = ext = hold = bvm = 0; for (i = 0; i < 8; i++) dr[i] = 0;
#ifdef HOST
    efer = cr4 = 0; lma = l64 = cs64 = quiet = in_frame = 0; mxcsr = 0x1f80;
#endif
   
    for (i = 0; i < 6; i++) { sg[i].lim = 0xffff; sg[i].acc = 0x93; sg[i].g = 0; } c3.big = c3.sbig = 0; c3.fl = 2; fl386 = 0; pm = 0; tlb_flush();
}
/* real mode without anything special: the compiler for it may go on */
static int plain(void)
{
    int i; if (cr0 & 1 || idtb || c3.big || c3.sbig || c3.ip > 0xffff || c3.fl & FT) return 0;
    for (i = 0; i < 6; i++) if (c3.b[i] != (u32)c3.s[i] << 4) return 0;
    return 1;
}
static void leave(void)
{
    int i;
    for (i = 0; i < 8; i++) { cpu.r[i] = c3.r[i] & 0xffff; hi16[i] = (u16)(c3.r[i] >> 16); }
    for (i = 0; i < 4; i++) cpu.s[i] = c3.s[i];
    fs16 = c3.s[4]; gs16 = c3.s[5]; cpu.ip = (u16)c3.ip; cpu.fl = (u16)((c3.fl & 0xfd5) | 2); fl386 = c3.fl & 0x247000UL; pm = 0;
}
void sys_enter(void)
{
    int i;
    for (i = 0; i < 8; i++) c3.r[i] = (u32)hi16[i] << 16 | (cpu.r[i] & 0xffff);
    for (i = 0; i < 4; i++) c3.s[i] = cpu.s[i];
    c3.s[4] = fs16; c3.s[5] = gs16; for (i = 0; i < 6; i++) { c3.b[i] = (u32)c3.s[i] << 4; sg[i].acc = 0x93; }
    c3.ip = cpu.ip; c3.fl = (u32)(fl386 | cpu.fl | 2); c3.big = c3.sbig = 0; pm = 1;
}
/* up to n instructions. What is left of n */
int sys_run(int n)
{
    static int left; int i;
    left = n;
    if (MARK()) deliver();                      /* and again, if delivering it fails */
    while (left > 0 && pm && !quit_pc)
    {
        if ((hw_poke || *core_poke) && c3.fl & FI && !hold && (i = pc_int()) >= 0) { halted = 0; outside(i); }
        if (halted) break;
        hold = 0; sv.ip = c3.ip; sv.fl = c3.fl; sv.r[0] = c3.r[0]; sv.r[1] = c3.r[1]; sv.r[2] = c3.r[2]; sv.r[3] = c3.r[3]; sv.r[4] = c3.r[4]; sv.r[5] = c3.r[5]; sv.r[6] = c3.r[6]; sv.r[7] = c3.r[7];
#ifdef FAULTLOG
        { extern u32 hist_[256][3]; extern int hi_; hist_[hi_ & 255][0] = c3.ip; hist_[hi_ & 255][1] = c3.r[0]; hist_[hi_++ & 255][2] = c3.r[4]; }
#endif
        left--;
#ifdef HOST
        if (l64)
        {
            sv_rip = rip;
            sv_rsp = q[4];
            step64();
        }
        else
        {
            step();
        }
        if (cs64 != l64)
        {
            if (cs64)
            {
                to_high();
            }
            else
            {
                to_low();
            }
        }
#else
        step();
#endif
        if (sv.fl & FT && c3.fl & FT && !hold) { dr[6] |= 0x4000; outside(1); }
        if (!PE && !core_me && plain()) leave();
    }
    return left;
}
/* one instruction that real mode's engine does not know */
void sys_real(void) { sys_enter(); sys_run(1); }
