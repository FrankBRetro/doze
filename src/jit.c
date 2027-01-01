/* Doze: compiles 8086 and 286 code (real mode) to 68000 code, a block at a time.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE

   Registers in compiled code:
     d2 AX   d3 CX   d4 DX   d5 BX   d6 SI   d7 DI    the upper halves are always 0
     a2 where DS begins   a3 ES   a4 SS:SP   a5 SS:BP   a6 the CTX   d0 d1 a0 a1 free

   Memory has the PC's byte order. A 68020 or better reads a word from any address and turns it round;
   a 68000 fetches two bytes.

   Flags: N Z V C of the two processors agree, also for the borrow. A pass from the end of the block to its start finds
   which are used. PF and AF are kept as operands and result, and only where something can see them.

   A block belongs to a CS:IP and to one state of DF: with DF set there is another table of blocks, and strings go backwards.
   Changed code: stores, except to the stack, look at codemap, one byte for 8 of memory. */
#include "doze.h"
#include "jit.h"
#include "cores.h"
#include "pm.h"
#include "sys.h"

#define FC 1
#define FV 2
#define FZ 4
#define FN 8
#define FP 16
#define FA 32
#define NZVC 15
#define ALL 63
#define K_END 1
#define K_COND 2
#define K_ONE 4                 /* for the interpreter */
#define MAXI 40

typedef struct block
{
    struct block *next;
    u32 lin;
    u16 len, df;
    u32 csip;                   /* the last long before the code */
} BLOCK;
#define ENTRY(b) ((u16 *)((b) + 1))

CTX ctx;
u8 *codemap, code_hit, *jit_buf; long jit_size;
u8 opt_exact, opt_step, opt_link = 1, cpu020;
u32 jit_blocks, jit_flushes, jit_kills;
BLOCK *heads[4352];           /* by linear address / 256 */
u8 *tabs[2];
static u8 hot[8192];           /* how often code near here was thrown away */
#define HOT(l) hot[(l) >> 4 & 8191]
static u16 *ep, *jit_end, gen;

/* ---- decoding ---- */
static const u8 cls[256] = {    /* 0 nothing 1 modrm 2 imm8 3 imm16 4 modrm imm8 5 modrm imm16 7 imm32 8 imm16 imm8 9 F6 10 F7 11 0F 12 prefix */
    1,1,1,1,2,3,0,0, 1,1,1,1,2,3,0,11, 1,1,1,1,2,3,0,0, 1,1,1,1,2,3,0,0,
    1,1,1,1,2,3,12,0, 1,1,1,1,2,3,12,0, 1,1,1,1,2,3,12,0, 1,1,1,1,2,3,12,0,
    0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,
    0,0,1,0,0,0,0,0, 3,5,2,4,0,0,0,0, 2,2,2,2,2,2,2,2, 2,2,2,2,2,2,2,2,
    4,5,4,4,1,1,1,1, 1,1,1,1,1,1,1,1, 0,0,0,0,0,0,0,0, 0,0,7,0,0,0,0,0,
    3,3,3,3,0,0,0,0, 2,3,0,0,0,0,0,0, 2,2,2,2,2,2,2,2, 3,3,3,3,3,3,3,3,
    4,4,3,0,1,1,4,5, 8,0,3,0,0,2,0,0, 1,1,1,1,2,2,0,0, 1,1,1,1,1,1,1,1,
    2,2,2,2,2,2,2,2, 3,3,7,2,0,0,0,0, 12,0,12,12,0,0,9,10, 0,0,0,0,0,0,1,1 };
typedef struct
{
    u16 ip, next; u8 op, ovr, rep, k, use, def, live, ext; const u8 *m;          /* m: behind the opcode; ovr: 0-3, or 4 */
} INS;
static INS ins[MAXI + 1]; static int ni, idf;   /* idf: DF is set */
static INS *in; static INS D;
static int mlen(const u8 *m) { int r = *m & 7, d = *m >> 6; return d == 3 ? 1 : d == 0 ? (r == 6 ? 3 : 1) : d == 1 ? 2 : 3; }
/* the instruction at p, which is CS:ip */
static void decode(const u8 *p, u16 ip)
{
    const u8 *q = p; int o, c, n, r;
    D.ip = ip; D.ovr = 4; D.rep = 0; D.k = 0; D.use = D.def = 0; D.ext = 0;
    for (n = 0; n < 8; n++)
    {
        o = *q;
        if (o == 0x26) D.ovr = 0; else if (o == 0x2e) D.ovr = 1; else if (o == 0x36) D.ovr = 2; else if (o == 0x3e) D.ovr = 3; else if (o == 0xf2 || o == 0xf3) D.rep = (u8)o; else if (o != 0xf0) break;
        q++;
    }
    q++; D.op = (u8)o; D.m = q; c = cls[o]; r = *q >> 3 & 7; D.ext = (u8)r;
    switch (c)
    {
    case 1: q += mlen(q); break; case 2: q++; break; case 3: q += 2; break; case 4: q += mlen(q) + 1; break; case 5: q += mlen(q) + 2; break; case 7: q += 4; break; case 8: q += 3; break;
    case 9: q += mlen(q) + (r < 2); break; case 10: q += mlen(q) + (r < 2 ? 2 : 0); break; case 11: q += *q == 0xff ? 2 : 1; break;
    }
    D.next = (u16)(ip + (q - p));
    if (o < 0x40 && (o & 7) < 6)
    {
        r = o >> 3 & 7; D.def = ALL; if (r == 2 || r == 3) D.use = FC; return;
    }
    if (o >= 0x40 && o < 0x50) { D.def = ALL & ~FC; return; }
    if (o >= 0x50 && o < 0x60) return;
    if (o >= 0x70 && o < 0x80)
    {
        static const u8 u[8] = { FV, FC, FZ, FC | FZ, FN, FP, FN | FV, NZVC & ~FC };
        D.use = u[o >> 1 & 7]; D.k = K_COND; if ((o >> 1 & 7) == 5) D.k = K_ONE | K_END; return;
    }
    if (o >= 0xb0 && o < 0xc0) return;
    switch (o)
    {
    case 0x06: case 0x0e: case 0x16: case 0x1e: case 0x07: case 0x1f: case 0x17: case 0x68: case 0x6a: case 0x86: case 0x87: case 0x88: case 0x89: case 0x8a: case 0x8b: case 0x8c: case 0x8d: case 0x8e: case 0x8f:
    case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: case 0x98: case 0x99: case 0x9b: case 0xa0: case 0xa1: case 0xa2: case 0xa3: case 0xc4: case 0xc5: case 0xc6: case 0xc7: case 0xc9: break;
    case 0x69: case 0x6b: D.def = ALL; break;
    case 0x80: case 0x81: case 0x82: case 0x83: D.def = ALL; if (r == 2 || r == 3) D.use = FC; break;
    case 0x84: case 0x85: case 0xa8: case 0xa9: D.def = ALL; break;
    case 0x9a: case 0xea: case 0xe8: case 0xe9: case 0xeb: case 0xc2: case 0xc3: case 0xca: case 0xcb: D.k = K_END; break;
    case 0x9c: D.use = ALL; if (full386) D.k = K_ONE; break; case 0x9d: D.k = K_END; if (full386) { D.k |= K_ONE; D.use = ALL; } break;
    case 0xcd: if (q[-1] == 0x2f) { D.k = K_ONE | K_END; D.use = ALL; break; }    /* DPMI is asked for there */
    case 0xcf: case 0xfb: D.k = K_END; if (o != 0xfb) D.use = o == 0xcd ? ALL : 0; break;
    case 0xa4: case 0xa5: case 0xaa: case 0xab: case 0xe4: case 0xe6: case 0xe7: case 0xec: case 0xee: case 0xef: break;
    case 0xac: case 0xad: if (D.rep) D.k = K_ONE; break;
    case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xd2: case 0xd3:
        if (r < 4) { D.use = r >= 2 ? FC : 0; D.def = 0; D.use |= ALL & ~(FC | FV); D.use = r >= 2 ? FC : 0; break; }
        D.def = o == 0xd0 || o == 0xd1 ? ALL : 0;       /* a count of 0 changes nothing */
        if ((o == 0xc0 || o == 0xc1) && (q[-1] & 31)) D.def = ALL;
        break;
    case 0xe0: case 0xe1: D.use = FZ; D.k = K_COND; break; case 0xe2: case 0xe3: D.k = K_COND; break;
    case 0xf5: D.use = FC; D.def = FC; break; case 0xf8: case 0xf9: D.def = FC; break; case 0xfa: break;
    case 0xf6: case 0xf7: if (r != 2) D.def = ALL; if (r > 5) D.def = 0; break;
    case 0xfe: if (r < 2) D.def = ALL & ~FC; else D.k = K_ONE | K_END; break;
    case 0xff: if (r < 2) D.def = ALL & ~FC; else if (r < 6) D.k = K_END; else if (r == 7) D.k = K_ONE | K_END; break;
    case 0xfc: if (!idf) break; D.k = K_ONE | K_END; D.use = ALL; break;
    case 0xf4: case 0xfd: case 0xcc: case 0xce: case 0x0f: D.k = K_ONE | K_END; D.use = ALL; break;
    default: D.k = K_ONE; D.use = ALL; if (cls[o] == 12) D.k |= K_END;
    }
}
#define DEFLIVE (opt_exact ? ALL : FC | FZ | FN)
/* which flags the code at CS:ip uses before it sets them */
static int budget;
static u32 csl;                 /* where CS begins, linear */
static u16 cs;
static int follow(u16 ip, int dead, int deep)
{
    int live = 0, n, v;
    for (n = 0; n < 12 && budget > 0; n++)
    {
        budget--; decode(ram + csl + ip, ip); live |= D.use & ~dead; dead |= D.def;
        if ((dead & 15) == 15) break;
        if (D.k & K_END)
        {
            if (D.op == 0xeb) { ip = (u16)(D.next + (s8)D.m[0]); continue; }
            if (D.op == 0xe9 || D.op == 0xe8) { ip = (u16)(D.next + (D.m[0] | D.m[1] << 8)); continue; }
            break;
        }
        if (D.k & K_COND)
        {
            u16 a = D.next, t = (u16)(D.next + (s8)D.m[0]);
            if (!deep) break;
            v = follow(t, dead, deep - 1); live |= v; ip = a; continue;
        }
        ip = D.next;
    }
    return live | (DEFLIVE & ~dead);
}
static int peek(u16 ip) { if (opt_exact || opt_step) return ALL; budget = 40; return follow(ip, 0, 3); }

/* ---- blocks ---- */
#define W(x)    (*ep++ = (u16)(x))
#define L(x)    (*(long *)ep = (long)(x), ep += 2)
#define JSR(f)  (W(0x4eb9), L(f))
#define JMP(f)  (W(0x4ef9), L(f))
static void patch8(u16 *b) { *b |= (u16)(((u8 *)ep - (u8 *)b - 2) & 0xff); }
static u32 lin_of(u32 csip) { return ((csip >> 16) << 4) + (csip & 0xffff); }
static u8 *hash_at(int df, u32 csip) { return tabs[df] + ((lin_of(csip) & 0xfff) << 3); }
static void hash_set(int df, u32 csip, u16 *code) { u32 *h = (u32 *)hash_at(df, csip); h[0] = csip; h[1] = (u32)code; }
void jit_flush(void)
{
    int i; u32 *h;
    for (i = 0; i < 4352; i++) heads[i] = 0;
    h = (u32 *)codemap; for (i = 0; i < 34816; i++) *h++ = 0;
    if (full386) { h = (u32 *)(codemap + 0x18000UL); for (i = 0; i < 8192; i++) *h++ = 0x01010101UL; }        /* ROM: see rom_write */
    h = (u32 *)tabs[0]; for (i = 0; i < 4096; i++) { h[0] = 0xffffffffUL; h[1] = (u32)t_miss; h += 2; }
    h = (u32 *)tabs[1]; for (i = 0; i < 4096; i++) { h[0] = 0xffffffffUL; h[1] = (u32)t_miss; h += 2; }
    for (i = 0; i < 8192; i++) hot[i] = 0;
    ep = (u16 *)jit_buf; jit_end = (u16 *)(jit_buf + jit_size - 9000); gen++; jit_flushes++; code_hit = 1;
}
/* before the first run: codemap (139264 bytes) and room for the two tables (65536) are there */
extern u8 *jit_tabs;
void jit_init(void)
{
    tabs[0] = jit_tabs; tabs[1] = jit_tabs + 32768L; ctx.map = codemap; ctx.xmap = codemap - ((u32)ram >> 3); ctx.mem = ram; ctx.ht = tabs[0]; jit_flush();
}
u8 *jit_table(int df) { return tabs[df ? 1 : 0]; }
void kill(BLOCK *b, BLOCK **from)
{
    u16 *e = ENTRY(b); u8 *c = &HOT(b->lin); if (*c < 255) ++*c;
    u32 *h = (u32 *)hash_at(b->df, b->csip);
    *from = b->next;
    if (h[1] == (u32)e) { h[0] = 0xffffffffUL; h[1] = (u32)t_miss; }
    e[0] = 0x4eb9; *(long *)(e + 1) = (long)t_relink; jit_kills++; flush_cache();
}
/* memory from a on, n bytes, is not what it was */
static void changed(u32 a, u32 n)
{
    u32 e = a + n, c0 = a >> 3, c1 = (e - 1) >> 3, c; int any = 0; long p, p0, p1; BLOCK *b, **f;
    for (c = c0; c <= c1; c++) if (codemap[c]) { any = 1; break; }
    if (!any) return;
    p0 = (long)(a >> 8) - 1; if (p0 < 0) p0 = 0; p1 = (long)((c1 + 1) >> 5);
    if (n <= 2)                                         /* data beside code, mostly: then nothing happens */
    {
        for (p = p0; p <= p1; p++) for (b = heads[p]; b; b = b->next) if (b->lin < e && b->lin + b->len > a) goto hit;
        return;
    }
hit:
    for (c = c0; c <= c1; c++) codemap[c] = 0;
    for (p = p0; p <= p1; p++) for (f = &heads[p]; (b = *f) != 0; )
    {
        if (b->lin < e && b->lin + b->len > a) { kill(b, f); code_hit = 1; continue; }
        /* it stays: its cells are still code */
        if (b->lin <= (c1 + 1) << 3 && b->lin + b->len > c0 << 3) { u32 k; for (k = b->lin ? (b->lin - 1) >> 3 : 0; k <= (b->lin + b->len - 1) >> 3; k++) codemap[k] = 1; }
        f = &b->next;
    }
}
void code_write(u32 a) { if (core_me) return; if (full386 && rom_write(a, 1)) return; if (a >= LOW3) changed3(a, 1); else changed(a, 1); }
void ram_changed(u32 a, u32 n)
{
    if (!n || !codemap) return;
    if (full386 && rom_write(a, n)) { if (a >= 0xc0000UL) return; n = 0xc0000UL - a; }
    if (a + n > LOW3) { if (a >= LOW3) { changed3(a, n); return; } changed3(LOW3, a + n - LOW3); n = LOW3 - a; }
    changed(a, n);
}

/* ---- pieces ---- */
static int cur, la, acc, cvm, planar;
static u16 *patch[MAXI + 4]; static u32 ppc[MAXI + 4]; static int npatch;
static const s8 dreg[8] = { 2, 3, 4, 5, -1, -1, 6, 7 };         /* AX CX DX BX SP BP SI DI */
#define SR_FL() (W(op_movesr | 0x2e), W(C_FL))
#define FL_CCR() (W(0x44ee), W(C_FL))
static int imm16(const u8 *p) { return p[0] | p[1] << 8; }
static void words(void) { W(in->next); W(acc); }
static void one(void) { JSR(t_one); W(in->ip); W(in->next); W(acc); cvm = 0; }
/* The CCR has the flags in def. keep: they must be in memory, for the CCR will not last. */
static void finish(int def, int keep)
{
    int need = la & def & 15, rest = la & 15 & ~def; INS *n = in + 1;
    if (la & (FP | FA)) keep = 1;
    cvm = keep ? 0 : def;
    if (!need) return;
    if (!keep && cur + 1 < ni && n->k & K_COND && n->op < 0x80 && !(n->use & ~def) && !(n->live & def)) return;
    if (!rest) { SR_FL(); return; }
    W(op_movesr); W(0x0200); W(def); W(0x022e); W(~def & 15); W(C_FL + 1); W(0x812e); W(C_FL + 1); cvm = 0;
}
/* PF and AF: s and d are data registers with the operands, before; r the result, after */
static void pa_op(int d, int s) { if (la & (FP | FA)) { W(0x3d40 | d); W(C_OP1); W(0x3d40 | s); W(C_OP2); } }
static void pa_res(int r) { if (la & (FP | FA)) { W(0x3d40 | r); W(C_RES); cvm = 0; } }

/* 16-bit registers: the data register it is in, or d after it was put there */
static int rg(int i, int d)
{
    if (dreg[i] >= 0) return dreg[i];
    W(i == 4 ? 0x200c | d << 9 : 0x200d | d << 9); W(0x90ae | d << 9); W(C_SSB);        /* move.l a4/a5,d; sub.l ssb(a6),d */
    if (i == 4) { W(0x0280 | d); L(0xffffL); }
    return d;
}
static void rs(int i, int d)                            /* from data register d; for SP and BP d is lost */
{
    if (dreg[i] >= 0) { if (dreg[i] != d) W(0x3000 | dreg[i] << 9 | d); return; }
    W(0x0280 | d); L(0xffffL);
    if (i == 4) { u16 *b; b = ep; W(0x6600); W(0x4840 | d); W(0x5240 | d); W(0x4840 | d); patch8(b); }          /* 0 is the end of the 64K */
    W(0xd0ae | d << 9); W(C_SSB); W(i == 4 ? 0x2840 | d : 0x2a40 | d);
}
/* 8-bit registers */
static int rg8(int i, int d) { int r = dreg[i & 3]; if (i < 4) return r; W(0x3f00 | r); W(0x101f | d << 9); return d; }
static void rs8(int i, int d) { int r = dreg[i & 3]; if (i < 4) { if (r != d) W(0x1000 | r << 9 | d); return; } W(0x3f00 | r); W(0x1e80 | d); W(0x301f | r << 9); }

/* ---- operands in memory ---- */
enum { E_REG, E_MEM, E_CALL };                          /* E_CALL: a0 has the address, and a routine looks at it */
static int ek, em, ei, echk; static long ed;            /* em: mode and register; ei: extension word of an index; ed: displacement or address; echk: may be code */
static const u8 *eimm;                                  /* what follows it */
static void ext(int k) { int m = em >> 3; if (m == 5) W(ed + k); else if (m == 6) W(ei | ((ed + k) & 255)); else if (em == 0x39) L(ed + k); }
static int eam(int k) { return (em >> 3) == 2 && k ? (em & 7) | 0x28 : em; }
static void src(int op, int k) { int m = eam(k); W(op | m); if (m != em) W(k); else ext(k); }
static void dst(int op, int k) { int m = eam(k); W(op | (m & 7) << 9 | (m >> 3) << 6); if (m != em) W(k); else ext(k); }
static void to_a0(void) { if (ek == E_MEM && em != 0x10) { src(0x41c0, 0); em = 0x10; } }
/* the operand: the address of [index register x (or -1), base b (or -1)] + d in segment s */
static void at(int s, int b, int x, int d, int big)
{
    static const u8 areg[4] = { 3, 0, 0, 2 }; int r, a, bp = b == 5;
    ek = E_MEM; echk = !(bp && s == 2);
    if (bp && x < 0 && s == 2 && d >= -0x4000) { em = 0x2d; ed = d; echk = 0; goto look; }
    if (s == 1) a = -1; else if (s == 2) { W(0x206e); W(C_SSB); a = 0; } else a = areg[s];
    if (b < 0 && x < 0)
    {
        d &= 0xffff;
        if (s == 1) { em = 0x39; ed = (long)(ram + csl + (u16)d); goto look; }
        if (d < 0x7ff0) { em = 0x28 | a; ed = d; goto look; }
        W(0x203c); L((long)(u16)d); r = 0; d = 0;
    }
    else
    {
        if (b < 0) { b = x; x = -1; }
        r = rg(b, 0);
        if (x >= 0 || big)
        {
            if (r) W(0x2000 | r);
            if (x >= 0) W(0xd040 | dreg[x]);
            if (big || d < -120 || d > 120) { if (d) { W(0x0640); W(d); } d = 0; }
            r = 0;
        }
    }
    if (a < 0) { W(0x207c); L(ram + csl); a = 0; }
    em = 0x30 | a; ei = r << 12 | 0x800; ed = d;
    if (r == 0) to_a0();
look:
    if (planar && !(bp && s == 2) && s != 1) { to_a0(); ek = E_CALL; }
}
static int emod, ereg, erm;
static void ea(void)
{
    const u8 *p = in->m; int b = *p++, d = 0, s, big = 0; static const s8 ba[8] = { 3, 3, 5, 5, -1, -1, 5, 3 }, xa[8] = { 6, 7, 6, 7, 6, 7, -1, -1 };
    emod = b >> 6; ereg = b >> 3 & 7; erm = b & 7;
    if (emod == 3) { ek = E_REG; eimm = p; return; }
    s = in->ovr < 4 ? in->ovr : erm == 2 || erm == 3 || (erm == 6 && emod) ? 2 : 3;
    if (emod == 1) d = (s8)*p++; else if (emod == 2 || erm == 6) { if (emod == 2 || (emod == 0 && erm == 6)) { d = (short)imm16(p); p += 2; big = 1; } }
    eimm = p;
    if (emod == 0 && erm == 6) at(s, -1, -1, d, 0); else at(s, ba[erm], xa[erm], d, big);
}
/* a word in d the other way round */
static void ror8(int d) { W(0xe058 | d); }
static void ld8(int d)
{
    if (ek == E_CALL) { JSR(t_rb); if (d) W(0x1000 | d << 9); return; }
    src(0x1000 | d << 9, 0);
}
static void ld16(int d)
{
    int t = d;
    if (ek == E_CALL) { JSR(t_rw); if (d) W(0x3000 | d << 9); return; }
    if (cpu020) { src(0x3000 | d << 9, 0); ror8(d); return; }
    if ((em >> 3) == 6 && (ei >> 12) == d) t = 0;
    src(0x1000 | t << 9, 1); W(0xe148 | t); src(0x1000 | t << 9, 0); if (t != d) W(0x3000 | d << 9 | t);
}
/* after a store: was that code? Everything else about the instruction must be done */
static void look(void)
{
    if (!echk || ek != E_MEM) return;
    to_a0(); W(0x2008); W(0xe688); W(0x2240); W(0xd3ee); W(C_XMAP); W(0x4a11); W(0x670a);     /* codemap[address / 8] */
    JSR(t_wchk); words();
}
static void st8(int d)
{
    if (echk && ek == E_MEM) to_a0();
    if (ek == E_CALL) { if (d != 1) W(0x1200 | d); JSR(t_wb); words(); return; }
    dst(0x1000 | d, 0);
}
static void st16(int d)
{
    if (echk && ek == E_MEM) to_a0();
    if (ek == E_CALL) { if (d != 1) W(0x3200 | d); JSR(t_ww); words(); return; }
    if (cpu020) { if (d > 1) { W(0x3000 | d); d = 0; } ror8(d); dst(0x3000 | d, 0); return; }
    dst(0x1000 | d, 0); W(0x3f00 | d); dst(0x101f, 1);
}

/* ---- the stack ---- */
static void push(int d)
{
    if (cpu020) { if (d > 1) { W(0x3000 | d); d = 0; } ror8(d); W(0x3900 | d); return; }
    W(0x3f00 | d); W(0x191f); W(0x1900 | d);
}
static void pushi(int v) { if (cpu020) { W(0x393c); W((v & 255) << 8 | (v >> 8 & 255)); return; } W(0x193c); W(v >> 8 & 255); W(0x193c); W(v & 255); }
static void pop(int d)
{
    if (cpu020) { W(0x301c | d << 9); ror8(d); return; }
    W(0x102c | d << 9); W(1); W(0xe148 | d); W(0x101c | d << 9); W(0x524c);
}

/* ---- the way out ---- */
static void charge(int t) { if (t > 0 && t <= 8) W(0x516e | (t & 7) << 9); else { W(0x046e); W(t); } W(C_CYC); }
static void leave(u32 to, int t)
{
    u16 ip = (u16)to;
    charge(t);
    if (opt_step || !opt_link) { W(0x203c); L(to); JMP(t_disp); return; }
    if ((to >> 16) != cs || ip <= in->ip || (ip ^ in->ip) & 0xf800)
    {
        W(0x6a00); patch[npatch] = ep; ppc[npatch++] = to; W(0); W(0x203c); L(to); JMP(t_exit);
    }
    else { W(0x6000); patch[npatch] = ep; ppc[npatch++] = to; W(0); }
}
#define NEAR(ip) ((u32)cs << 16 | (u16)(ip))
static void indirect(void) { W(0x203c); L((u32)cs << 16); }    /* the upper half of d0 for t_disp */

/* ---- instructions ---- */
static const u16 aop[8] = { 0xd000, 0x8000, 0xd100, 0x9100, 0xc000, 0x9000, 0xb100, 0xb000 };  /* add or addx subx and sub eor cmp: .b, <ea> or Dy to Dn */
static void get_x(void) { W(0x122e); W(C_FL + 1); W(0xe209); }  /* X = C, through d1 */
/* op on data register d with data register s, size w. For ADC and SBB X must be set and d, s not d1 */
static void op_rr(int op, int d, int s, int w)
{
    int z = w ? 0x40 : 0;
    if (op == 2 || op == 3) { W(0xb000 | z); W(aop[op] | z | d << 9 | s); return; }    /* cmp d0,d0: Z on, X stays */
    if (op == 6) { W(0xb100 | z | s << 9 | d); return; }
    W(aop[op] | z | d << 9 | s);
}
static void op_ri(int op, int d, int v, int w)
{
    static const u16 io[8] = { 0x0600, 0x0000, 0, 0, 0x0200, 0x0400, 0x0a00, 0x0c00 };
    int z = w ? 0x40 : 0; long sv = w ? (short)v : (s8)v;
    if ((op == 0 || op == 5) && sv > 0 && sv <= 8) { W((op ? 0x5100 : 0x5000) | z | (int)(sv & 7) << 9 | d); return; }
    if (op == 7 && !sv) { W(0x4a00 | z | d); return; }
    W(io[op] | z | d); W(w ? v : v & 255);
}
/* d, a data register, op= s (a data register, or -1: the number v) */
static void alu(int op, int d, int s, int v, int w)
{
    int def = NZVC;
    if (op == 2 || op == 3)
    {
        if (s < 0) { W(0x303c); W(v); s = 0; } else if (s == 1) { W(0x3001); s = 0; }
        pa_op(d, s); if (d == 1) { W(0x3f01); get_x(); W(0x321f); } else get_x();
        op_rr(op, d, s, w); finish(def, 0); return;
    }
    if (la & (FP | FA)) { if (s < 0) { W(0x3d40 | d); W(C_OP1); W(0x3d7c); W(v); W(C_OP2); } else pa_op(d, s); }
    if (op == 7 && la & (FP | FA)) { if (s < 0) { W(0x303c); W(v); s = 0; } W(0x3f00 | d); op_rr(5, d, s, w); W(op_movesr | 0x27); W(0x3d40 | d); W(C_RES); W(0x44df); W(0x301f | d << 9); FL_CCR(); return; }
    if (s < 0) op_ri(op, d, v, w); else op_rr(op, d, s, w);
    finish(def, 0);
}
static void cmp_exact(int d, int s, int v, int w)       /* CMP where PF or AF is seen: a real subtraction on a copy */
{
    if (s < 0) { W(0x303c); W(v); } else if (s) W(0x3000 | s);
    W(0x3f00 | d); W(0x3d40 | d); W(C_OP1); W(0x3d40); W(C_OP2); W(0x9000 | (w ? 0x40 : 0) | d << 9); SR_FL(); W(0x3d40 | d); W(C_RES); W(0x301f | d << 9); cvm = 0;
}
static void do_alu(int op, int d, int s, int v, int w)
{
    if (op == 7 && la & (FP | FA)) { cmp_exact(d, s, v, w); return; }
    alu(op, d, s, v, w); if (op != 7) pa_res(d);
}
static void group_alu(int o)                            /* 00-3F */
{
    int op = o >> 3 & 7, f = o & 7, w = f & 1, d, s;
    if (f >= 4)
    {
        do_alu(op, 2, -1, w ? imm16(in->m) : in->m[0], w); return;
    }
    ea();
    if (ek == E_REG)
    {
        int a = f < 2 ? erm : ereg, b = f < 2 ? ereg : erm;
        if ((op == 6 || op == 5) && a == b && w && dreg[a] >= 0 && !(la & (FP | FA))) { W(0x7000 | dreg[a] << 9); finish(NZVC, 0); return; }
        if (w) { s = rg(b, 0); d = rg(a, 1); if (d == 1 && (op == 2 || op == 3)) { one(); return; } do_alu(op, d, s, 0, 1); if (op != 7 && dreg[a] < 0) { if (cvm && la & NZVC) { SR_FL(); cvm = 0; } rs(a, d); cvm = 0; } }
        else { s = rg8(b, 0); d = rg8(a, 1); do_alu(op, d, s, 0, 0); if (op != 7 && a > 3) { if (cvm) { SR_FL(); } rs8(a, d); cvm = 0; } }
        return;
    }
    if (f >= 2)                                         /* register op= memory */
    {
        if (w) { ld16(0); d = rg(ereg, 1); do_alu(op, d, 0, 0, 1); if (op != 7 && dreg[ereg] < 0) { SR_FL(); rs(ereg, d); cvm = 0; } }
        else { ld8(0); d = rg8(ereg, 1); do_alu(op, d, 0, 0, 0); if (op != 7 && ereg > 3) { SR_FL(); rs8(ereg, d); cvm = 0; } }
        return;
    }
    if (w) ld16(1); else ld8(1);
    s = w ? rg(ereg, 0) : rg8(ereg, 0); do_alu(op, 1, s, 0, w);
    if (op != 7) { if (cvm && la & NZVC) SR_FL(); if (w) st16(1); else st8(1); look(); cvm = 0; }
}
static void group_80(int o)
{
    int op, w = o & 1, d, v;
    ea(); op = ereg; v = o == 0x81 ? imm16(eimm) : o == 0x83 ? (short)(s8)eimm[0] : eimm[0];
    if (ek == E_REG)
    {
        if (w && erm == 4 && (op == 0 || op == 5) && !(la & ALL)) { W(0x49ec); W(op ? -v : v); return; }        /* add sp,n */
        d = w ? rg(erm, 1) : rg8(erm, 1); do_alu(op, d, -1, v, w);
        if (op != 7 && (w ? dreg[erm] < 0 : erm > 3)) { if (cvm && la & NZVC) SR_FL(); if (w) rs(erm, d); else rs8(erm, d); cvm = 0; }
        return;
    }
    if (w) ld16(1); else ld8(1);
    do_alu(op, 1, -1, v, w); if (op != 7) { if (cvm && la & NZVC) SR_FL(); if (w) st16(1); else st8(1); look(); cvm = 0; }
}
static void incdec(int d, int dec, int w)
{
    if (la & (FP | FA)) { W(0x3d40 | d); W(C_OP1); W(0x3d7c); W(1); W(C_OP2); }
    W((dec ? 0x5300 : 0x5200) | (w ? 0x40 : 0) | d); finish(NZVC & ~FC, 0);
}
static void test(int d, int s, int v, int w)            /* AND without a result; d may be lost if it is d1 */
{
    if (s == d) W(0x4a00 | (w ? 0x40 : 0) | d);
    else if (s < 0) { W(w ? 0x303c : 0x103c); W(w ? v : v & 255); W(0xc000 | (w ? 0x40 : 0) | d); }
    else { if (s) W(0x3000 | s); W(0xc000 | (w ? 0x40 : 0) | d); s = 0; }
    finish(NZVC, 0); if (la & FP) { if (s == d) W(0x3000 | d); W(0x3d40); W(C_RES); cvm = 0; }
}
static void shift(int o)
{
    int w = o & 1, op, n, d, z = w ? 0x40 : 0; u16 *b = 0; static const u16 t[8] = { 0xe118, 0xe018, 0xe110, 0xe010, 0xe108, 0xe008, 0xe108, 0xe000 };
    op = in->ext; n = o < 0xd0 ? in->m[mlen(in->m)] & 31 : o < 0xd2 ? 1 : -1;
    if (n == 0) return;
    if ((op == 2 || op == 3) && n != 1) { one(); return; }
    if (la & FV && (op < 4 || (op == 5 && n == 1) || opt_exact) && !(op == 4 && n == 1)) { one(); return; }
    if (opt_exact && (n > (w ? 16 : 8) || n < 0)) { one(); return; }
    ea();
    if (ek == E_REG) d = w ? rg(erm, 1) : rg8(erm, 1); else { d = 1; if (w) ld16(1); else ld8(1); }
    if (n < 0) { W(0x701f); W(0xc003); b = ep; W(0x6700); }
    else if (op == 2 || op == 3) { if (d == 1) W(0x3f01); get_x(); if (d == 1) W(0x321f); }
    else if (n > 8) W(0x7000 | n);
    if (op == 4 && n == 1) W(0xe300 | z | d);           /* asl: its V is the OF */
    else if (n > 0 && n <= 8) W(t[op] | z | (n & 7) << 9 | d);
    else W(t[op] | 0x20 | z | d);
    if (op >= 4) { finish(NZVC, n < 0 || d == 1); if (la & (FP | FA)) { W(0x3d40 | d); W(C_RES); cvm = 0; } }
    else finish(FC, 1);
    if (ek == E_REG) { if (d == 1) { if (w) rs(erm, 1); else rs8(erm, 1); cvm = 0; } }
    else { if (w) st16(1); else st8(1); look(); cvm = 0; }      /* a count of 0 writes nothing new: patched below */
    if (b) { if (ek != E_REG || d == 1) { patch8(b); } else patch8(b); cvm = 0; }
}
static void set_seg(int s)                              /* from d0, a clean long */
{
    if (s == 2) { JSR(t_setss); return; }
    W(0x3d40); W(C_ES + s * 2); W(0xe988); W(0xd0ae); W(C_MEM); W(s ? 0x2440 : 0x2640);
}
static void group_f6(int o)
{
    int w = o & 1, d, r = in->ext; u16 *b, *c;
    if (r > 5) { if (!w || r == 7) { one(); return; } }
    if (opt_exact && r > 3) { one(); return; }
    ea();
    if (r < 2) { if (ek == E_REG) d = w ? rg(erm, 1) : rg8(erm, 1); else { d = 1; if (w) ld16(1); else ld8(1); } test(d, -1, w ? imm16(eimm) : eimm[0], w); return; }
    if (r < 4)
    {
        if (ek == E_REG) d = w ? rg(erm, 1) : rg8(erm, 1); else { d = 1; if (w) ld16(1); else ld8(1); }
        if (r == 3) { if (la & (FP | FA)) { W(0x3d7c); W(0); W(C_OP1); W(0x3d40 | d); W(C_OP2); } W(0x4400 | (w ? 0x40 : 0) | d); finish(NZVC, d == 1); pa_res(d); }
        else { W(0x4600 | (w ? 0x40 : 0) | d); cvm = 0; }
        if (ek == E_REG) { if (d == 1) { if (w) rs(erm, 1); else rs8(erm, 1); cvm = 0; } } else { if (w) st16(1); else st8(1); look(); cvm = 0; }
        return;
    }
    if (ek == E_REG) { d = w ? rg(erm, 1) : rg8(erm, 1); if (d != 1) W(0x3200 | d); } else if (w) ld16(1); else ld8(1);
    if (!w)
    {
        if (r == 4) { W(0x0241); W(255); W(0x7000); W(0x1002); W(0xc0c1); W(0x3400); if (la & (FC | FV)) { W(0x0240); W(0xff00); SR_FL(); W(0x4eb9); L(t_mulf); } }
        else { W(0x4881); W(0x3002); W(0x4880); W(0xc1c1); W(0x3400); if (la & (FC | FV)) { W(0x3200); W(0x4881); W(0xb041); SR_FL(); W(0x4eb9); L(t_mulf); } }
    }
    else if (r < 6)
    {
        W(0x3002); W(r == 4 ? 0xc0c1 : 0xc1c1); W(0x3400);
        if (la & (FC | FV)) { if (r == 4) { W(0x4840); W(0x3800); W(0x4a40); } else { W(0x3200); W(0x48c1); W(0xb081); W(op_movesr | 0x27); W(0x4840); W(0x3800); W(0x44df); } SR_FL(); W(0x4eb9); L(t_mulf); }
        else { W(0x4840); W(0x3800); }
    }
    else                                                /* DIV: DX AX / d1 */
    {
        W(0x3004); W(0x4840); W(0x3002); W(0x4a41); b = ep; W(0x6700); W(0x80c1); c = ep; W(0x6900); W(0x3400); W(0x4840); W(0x3800); { u16 *e = ep; W(0x6000); patch8(b); patch8(c); one(); patch8(e); }
    }
    cvm = 0;
}
static int jcc(int k) { static const u8 cc[8] = { 9, 5, 7, 3, 11, 0, 13, 15 }; return cc[k >> 1] ^ (k & 1); }
static void branch(int o)
{
    int cv = cvm; u32 to = NEAR(in->next + (s8)in->m[0]); u16 *b;
    if (o < 0x80)
    {
        if (in->use & ~cv) { FL_CCR(); cv = 15; }
        b = ep; W(0x6000 | (jcc(o & 15) ^ 1) << 8); leave(to, acc); patch8(b); cvm = cv; return;
    }
    if (o == 0xe3) { W(0x4a43); b = ep; W(0x6600); leave(to, acc); patch8(b); cvm = 0; return; }
    W(0x5343);
    if (o == 0xe2) { b = ep; W(0x6700); leave(to, acc); patch8(b); }
    else { u16 *c; b = ep; W(0x6700); FL_CCR(); c = ep; W(o == 0xe1 ? 0x6600 : 0x6700); leave(to, acc); patch8(b); patch8(c); }
    cvm = 0;
}
static void strings(int o)
{
    int w = o & 1, s = in->ovr < 4 ? in->ovr : 3, k = o & 0xfe, n = w ? 0x5440 : 0x5240;
    if (idf) { one(); return; }
    if (in->rep)
    {
        if (k == 0xa4) { at(s, -1, 6, 0, 0); src(0x41c0, 0); W(0x43f3); W(0x7800); JSR(t_movs); }
        else { W(0x43f3); W(0x7800); JSR(t_stos); }
        W(w); W(in->ip); words(); cvm = 0; return;
    }
    if (k == 0xac) { at(s, -1, 6, 0, 0); if (w) ld16(2); else ld8(2); W(n | 6); cvm = 0; return; }
    if (k == 0xa4) { at(s, -1, 6, 0, 0); if (w) ld16(1); else ld8(1); W(n | 6); }
    at(0, -1, 7, 0, 0); to_a0(); if (w) st16(k == 0xa4 ? 1 : 2); else st8(k == 0xa4 ? 1 : 2); W(n | 7); echk = 1; look(); cvm = 0;
}
static void compile_one(void)
{
    int o = in->op, d, s, w = o & 1, r = in->ext;
    if (in->k & K_ONE) { one(); return; }
    if (o < 0x40 && (o & 7) < 6) { group_alu(o); return; }
    if (o >= 0x40 && o < 0x50) { d = rg(o & 7, 1); incdec(d, o & 8, 1); if (la & (FP | FA)) pa_res(d); if (d == 1) { if (cvm && la & 14) finish(NZVC & ~FC, 1); rs(o & 7, 1); cvm = 0; } return; }
    if (o >= 0x50 && o < 0x58) { d = rg(o & 7, 0); push(d); cvm = 0; return; }
    if (o >= 0x58 && o < 0x60) { d = dreg[o & 7]; if (d >= 0) pop(d); else { pop(0); rs(o & 7, 0); } cvm = 0; return; }
    if (o >= 0x70 && o < 0x80) { branch(o); return; }
    if (o >= 0xb0 && o < 0xb8) { if (o < 0xb4) { W(0x103c | dreg[o & 3] << 9); W(in->m[0]); } else { d = dreg[o & 3]; W(0x3f00 | d); W(0x1ebc); W(in->m[0]); W(0x301f | d << 9); } cvm = 0; return; }
    if (o >= 0xb8 && o < 0xc0)
    {
        int v = imm16(in->m); d = dreg[o & 7];
        if (d < 0) { W(0x203c); L((long)(u16)v); rs(o & 7, 0); } else if (v < 128) W(0x7000 | d << 9 | v); else { W(0x303c | d << 9); W(v); }
        cvm = 0; return;
    }
    if (o >= 0x91 && o < 0x98)
    {
        d = dreg[o & 7]; if (d >= 0) W(0xc540 | d); else { d = rg(o & 7, 1); W(0x3002); W(0x3401); rs(o & 7, 0); } cvm = 0; return;
    }
    switch (o)
    {
    case 0xe4: case 0xe6: case 0xe7: case 0xec: case 0xee: case 0xef:
        if (o < 0xe8) { W(0x303c); W(in->m[0]); } else W(0x3004);
        JSR((o & 7) == 4 ? t_in : o & 1 ? t_outw : t_out); W(in->ip); words(); cvm = 0; break;
    case 0x06: case 0x0e: case 0x16: case 0x1e: if (o == 0x0e) pushi(cs); else { W(0x302e); W(C_ES + (o >> 3) * 2); push(0); } cvm = 0; break;
    case 0x07: case 0x17: case 0x1f: W(0x7000); pop(0); set_seg(o >> 3); cvm = 0; break;
    case 0x68: pushi(imm16(in->m)); cvm = 0; break; case 0x6a: pushi((s8)in->m[0]); cvm = 0; break;
    case 0x69: case 0x6b:
        if (opt_exact) { one(); break; }
        ea(); if (ek == E_REG) { d = rg(erm, 1); if (d != 1) W(0x3200 | d); } else ld16(1);
        W(0xc3fc); W(o == 0x69 ? imm16(eimm) : (s8)eimm[0]); if (dreg[ereg] >= 0) W(0x3001 | dreg[ereg] << 9);
        if (la & (FC | FV)) { W(0x3001); W(0x48c0); W(0xb081); SR_FL(); JSR(t_mulf); }
        if (dreg[ereg] < 0) rs(ereg, 1); cvm = 0; break;
    case 0x80: case 0x81: case 0x82: case 0x83: group_80(o); break;
    case 0x84: case 0x85: ea(); if (ek == E_REG) d = w ? rg(erm, 1) : rg8(erm, 1); else { d = 1; if (w) ld16(1); else ld8(1); } s = w ? rg(ereg, 0) : rg8(ereg, 0); test(d, s, 0, w); break;
    case 0xa8: case 0xa9: test(2, -1, w ? imm16(in->m) : in->m[0], w); break;
    case 0x86: case 0x87:
        ea();
        if (ek == E_REG)
        {
            if (w && dreg[erm] >= 0 && dreg[ereg] >= 0) { W(0xc140 | dreg[erm] << 9 | dreg[ereg]); cvm = 0; break; }
            if (w) { d = rg(erm, 0); if (d) W(0x3000 | d); s = rg(ereg, 1); if (s != 1) W(0x3200 | s); W(0x3f00); rs(erm, 1); W(0x301f); rs(ereg, 0); }
            else { d = rg8(erm, 0); if (d) W(0x1000 | d); s = rg8(ereg, 1); if (s != 1) W(0x1200 | s); W(0x3f00); rs8(erm, 1); W(0x301f); rs8(ereg, 0); }
        }
        else if (ek == E_CALL) { one(); break; }
        else { to_a0(); if (w) { ld16(1); W(0x3f01); d = rg(ereg, 1); st16(d); W(0x321f); rs(ereg, 1); } else { ld8(1); W(0x3f01); d = rg8(ereg, 1); st8(d); W(0x321f); rs8(ereg, 1); } look(); }
        cvm = 0; break;
    case 0x88: case 0x89: ea(); if (ek == E_REG) { if (w) { if (erm == 5 && ereg == 4) W(0x2a4c); else if (erm == 4 && ereg == 5) W(0x284d); else { s = rg(ereg, 0); if (dreg[erm] < 0 && s) { W(0x3000 | s); s = 0; } rs(erm, s); } } else { s = rg8(ereg, 0); rs8(erm, s); } } else { if (w) st16(rg(ereg, 1)); else st8(rg8(ereg, 1)); look(); } cvm = 0; break;
    case 0x8a: case 0x8b:
        ea();
        if (ek == E_REG) { if (w) { if (ereg == 5 && erm == 4) W(0x2a4c); else if (ereg == 4 && erm == 5) W(0x284d); else { s = rg(erm, 0); if (dreg[ereg] < 0 && s) { W(0x3000 | s); s = 0; } rs(ereg, s); } } else { s = rg8(erm, 0); rs8(ereg, s); } }
        else if (w) { if (dreg[ereg] >= 0) ld16(dreg[ereg]); else { ld16(0); rs(ereg, 0); } } else if (ereg < 4) ld8(dreg[ereg]); else { ld8(0); rs8(ereg, 0); }
        cvm = 0; break;
    case 0x8c: ea(); if (ereg > 3) { one(); break; } W(0x322e); W(C_ES + ereg * 2); if (ek == E_REG) rs(erm, 1); else { st16(1); look(); } cvm = 0; break;
    case 0x8e: ea(); if (ereg > 3 || ereg == 1) { one(); break; } if (ek == E_REG) { d = rg(erm, 0); if (d) W(0x2000 | d); } else { W(0x7000); ld16(0); } set_seg(ereg); cvm = 0; break;
    case 0x8d:
        if ((in->m[0] >> 6) == 3) { one(); break; }
        { int m = in->m[0] >> 6, rm = in->m[0] & 7, v = m == 1 ? (s8)in->m[1] : m == 2 || (!m && rm == 6) ? imm16(in->m + 1) : 0, b2; static const s8 ba[8] = { 3, 3, 5, 5, 6, 7, 5, 3 }, xa[8] = { 6, 7, 6, 7, -1, -1, -1, -1 };
          if (!m && rm == 6) { W(0x203c); L((long)(u16)v); }
          else { b2 = rg(ba[rm], 0); if (b2) W(0x2000 | b2); if (xa[rm] >= 0) W(0xd040 | dreg[xa[rm]]); if (v) { if (v > 0 && v <= 8) W(0x5040 | (v & 7) << 9); else if (v < 0 && v >= -8) W(0x5140 | (-v & 7) << 9); else { W(0x0640); W(v); } } }
          rs(r, 0); } cvm = 0; break;
    case 0x8f: one(); break;
    case 0x90: case 0x9b: break;
    case 0x98: W(0x4882); cvm = 0; break;
    case 0x99: W(0x3802); W(0x48c4); W(0x4844); W(0x0284); L(0xffffL); cvm = 0; break;
    case 0x9a: pushi(cs); pushi(in->next); W(0x3d7c); W(imm16(in->m + 2)); W(C_CS); leave((u32)(u16)imm16(in->m + 2) << 16 | (u16)imm16(in->m), acc); break;
    case 0xea: W(0x3d7c); W(imm16(in->m + 2)); W(C_CS); leave((u32)(u16)imm16(in->m + 2) << 16 | (u16)imm16(in->m), acc); break;
    case 0x9c: JSR(t_getfl); push(0); cvm = 0; break;
    case 0x9d: W(0x7000); pop(0); JSR(t_setfl); charge(acc); W(0x203c); L(NEAR(in->next)); JMP(t_dispi); break;
    case 0xa0: case 0xa1: at(in->ovr < 4 ? in->ovr : 3, -1, -1, imm16(in->m), 0); if (w) ld16(2); else ld8(2); cvm = 0; break;
    case 0xa2: case 0xa3: at(in->ovr < 4 ? in->ovr : 3, -1, -1, imm16(in->m), 0); if (w) st16(2); else st8(2); look(); cvm = 0; break;
    case 0xa4: case 0xa5: case 0xaa: case 0xab: case 0xac: case 0xad: strings(o); break;
    case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xd2: case 0xd3: shift(o); break;
    case 0xc2: case 0xc3: indirect(); pop(0); if (o == 0xc2) { W(0x49ec); W(imm16(in->m)); } charge(acc); JMP(t_disp); break;
    case 0xca: case 0xcb: charge(acc); W(0x323c); W(o == 0xca ? imm16(in->m) : 0); JMP(t_retf); break;
    case 0xc4: case 0xc5:
        if ((in->m[0] >> 6) == 3) { one(); break; }
        ea();
        if (ek == E_CALL) { W(0x5488); JSR(t_rw); W(0x2f00); W(0x5588); JSR(t_rw); if (dreg[ereg] >= 0) W(0x3000 | dreg[ereg] << 9); else rs(ereg, 0); W(0x201f); set_seg(o == 0xc4 ? 0 : 3); cvm = 0; break; }
        to_a0(); W(0x7000); ed = 0; em = 0x28; ed = 2; ld16(0); em = 0x10; W(0x2f00); if (dreg[ereg] >= 0) ld16(dreg[ereg]); else { ld16(0); rs(ereg, 0); } W(0x201f); set_seg(o == 0xc4 ? 0 : 3); cvm = 0; break;
    case 0xc6: case 0xc7:
        ea(); { int v = w ? imm16(eimm) : eimm[0]; if (ek == E_REG) { W(0x323c); W(v); if (w) rs(erm, 1); else rs8(erm, 1); } else { W(0x323c); W(v); if (w) st16(1); else st8(1); look(); } } cvm = 0; break;
    case 0xc9: W(0x284d); W(0x7000); pop(0); rs(5, 0); cvm = 0; break;
    case 0xcd: JSR(t_int); W(in->m[0]); words(); break;
    case 0xcf: charge(acc); JMP(t_iret); break;
    case 0xe0: case 0xe1: case 0xe2: case 0xe3: branch(o); break;
    case 0xe8: pushi(in->next); leave(NEAR(in->next + imm16(in->m)), acc); break;
    case 0xe9: leave(NEAR(in->next + imm16(in->m)), acc); break; case 0xeb: leave(NEAR(in->next + (s8)in->m[0]), acc); break;
    case 0xf5: W(0x0a2e); W(1); W(C_FL + 1); cvm = 0; break; case 0xf8: W(0x022e); W(14); W(C_FL + 1); cvm = 0; break; case 0xf9: W(0x002e); W(1); W(C_FL + 1); cvm = 0; break;
    case 0xfc: break;
    case 0xfa: W(0x426e); W(C_IFF); cvm = 0; break;
    case 0xfb: W(0x3d7c); W(512); W(C_IFF); charge(acc); W(0x203c); L(NEAR(in->next)); JMP(t_dispi); break;
    case 0xf6: case 0xf7: group_f6(o); break;
    case 0xfe: ea(); if (ek == E_REG) { d = rg8(erm, 1); incdec(d, r, 0); if (la & (FP | FA)) pa_res(d); if (d == 1) { if (cvm && la & 14) finish(NZVC & ~FC, 1); rs8(erm, 1); cvm = 0; } } else { ld8(1); incdec(1, r, 0); if (la & (FP | FA)) pa_res(1); if (cvm && la & 14) finish(NZVC & ~FC, 1); st8(1); look(); cvm = 0; } break;
    case 0xff:
        if (r < 2) { ea(); if (ek == E_REG) { d = rg(erm, 1); incdec(d, r, 1); if (la & (FP | FA)) pa_res(d); if (d == 1) { if (cvm && la & 14) finish(NZVC & ~FC, 1); rs(erm, 1); cvm = 0; } } else { ld16(1); incdec(1, r, 1); if (la & (FP | FA)) pa_res(1); if (cvm && la & 14) finish(NZVC & ~FC, 1); st16(1); look(); cvm = 0; } break; }
        ea();
        if (r == 6) { if (ek == E_REG) { d = rg(erm, 0); push(d); } else { ld16(1); push(1); } cvm = 0; break; }
        if (r == 2 || r == 4) { if (ek == E_REG) { d = rg(erm, 1); if (d != 1) W(0x3200 | d); } else ld16(1); if (r == 2) { if (cpu020) pushi(in->next); else pushi(in->next); } charge(acc); indirect(); W(0x3001); JMP(t_disp); break; }
        if (ek == E_REG) { one(); break; }
        to_a0(); W(0x323c); W(r == 3 ? 1 : 0); JSR(t_callf); words(); break;
    }
}

/* ---- a block ---- */
extern u8 *sp_now;              /* a4, when the block was asked for */
static BLOCK *compile(u32 csip)
{
    BLOCK *b, **h; u16 *e, ip = (u16)csip, p; int i, live; u32 l; long d;
    if (ep >= jit_end) jit_flush();
    b = (BLOCK *)ep; e = ENTRY(b); cs = (u16)(csip >> 16); csl = (u32)cs << 4; idf = ctx.df != 0; planar = vplanar;
    /* changed all the time, or on the stack (GEM makes its INTs there): for the interpreter */
    if (HOT(csl + ip) >= 12 || (cs == ctx.s[2] && ctx.ssb + ip >= sp_now))
    {
        ep = e; JSR(t_slow); l = csl + ip; b->csip = csip; b->lin = l; b->len = 0; b->df = (u16)idf; hash_set(idf, csip, e); h = &heads[l >> 8]; b->next = *h; *h = b; flush_cache(); return b;
    }
    for (ni = 0, p = ip; ni < MAXI; )
    {
        decode(ram + csl + p, p); ins[ni] = D; ni++;
        if (D.next <= p && !(D.k & K_END)) { ins[ni - 1].k = K_ONE | K_END; }
        p = D.next;
        if (ins[ni - 1].k & K_END || opt_step || (u16)(p - ip) > 230) break;
    }
    in = &ins[ni - 1]; live = in->k & K_END ? DEFLIVE : peek(p);
    if (in->k & K_END && !(in->k & K_ONE)) { if (in->op == 0xeb) live = peek((u16)(in->next + (s8)in->m[0])); else if (in->op == 0xe9 || in->op == 0xe8) live = peek((u16)(in->next + imm16(in->m))); }
    if (in->op == 0xcd || in->k & K_ONE) live = ALL;
    for (i = ni - 1; i >= 0; i--)
    {
        if (ins[i].k & K_COND) live |= peek((u16)(ins[i].next + (s8)ins[i].m[0]));
        if (opt_exact) live = ALL;
        ins[i].live = (u8)live; live = (live & ~ins[i].def) | ins[i].use;
    }
    ep = e; npatch = 0; acc = 0; cvm = 0;
    for (cur = 0; cur < ni; cur++)
    {
        in = &ins[cur]; la = in->live; acc++; compile_one();
    }
    in = &ins[ni - 1];
    if (!(in->k & K_END)) leave(NEAR(p), acc); else if (in->k & K_ONE) { charge(acc); W(0x203c); L(NEAR(in->next)); JMP(t_dispi); }
    while (ep < e + 3) W(0x4e71);
    l = csl + ip; b->csip = csip; b->lin = l; b->len = (u16)(p - ip); b->df = (u16)idf; hash_set(idf, csip, e);
    for (i = 0; i < npatch; i++)
    {
        u16 *at = patch[i], *to = 0; u32 *q = (u32 *)hash_at(idf, ppc[i]);
        if (q[0] == ppc[i]) to = (u16 *)q[1];
        d = (u8 *)to - (u8 *)at; if (to && d >= -32768L && d < 32768L) { *at = (u16)d; continue; }
        *at = (u16)((u8 *)ep - (u8 *)at);
        if (to) { JMP(to); continue; }
        JSR(t_link); L(ppc[i]); d = (u8 *)(ep + 1) - (u8 *)at; W(d);
    }
    h = &heads[l >> 8]; b->next = *h; *h = b;
    for (l = l ? (l - 1) >> 3 : 0; l <= (b->lin + b->len - 1) >> 3; l++) codemap[l] = 1;
    jit_blocks++; flush_cache(); return b;
}
u8 *jit_lookup(u32 csip)
{
    BLOCK *b; u32 l = lin_of(csip); int df = ctx.df != 0;
    for (b = heads[l >> 8]; b; b = b->next) if (b->csip == csip && b->df == df) { hash_set(df, csip, ENTRY(b)); return (u8 *)ENTRY(b); }
    return (u8 *)ENTRY(compile(csip));
}
/* an exit asks for its block. stub: CS:IP, and how far back the branch is */
u8 *jit_link(u16 *stub)
{
    u16 g = gen, *at = (u16 *)((u8 *)(stub + 3) - stub[2]); u8 *to = jit_lookup(*(u32 *)stub); long d;
    if (g == gen)
    {
        d = to - (u8 *)at; if (d >= -32768L && d < 32768L) *at = (u16)d; else { stub[-3] = 0x4ef9; *(u8 **)(stub - 2) = to; }
        flush_cache();
    }
    return to;
}
/* a block that is gone was entered: from now on it leads to the new one. entry: 6 bytes after its start */
u8 *jit_relink(u16 *entry)
{
    u16 g = gen; u8 *to = jit_lookup(*(u32 *)(entry - 5));
    if (g == gen) { entry[-3] = 0x4ef9; *(u8 **)(entry - 2) = to; flush_cache(); }
    return to;
}
