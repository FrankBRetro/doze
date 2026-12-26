/* Doze: compiles 386 code (protected mode, 32 bits) for a 68020 or better. The brother of jit.c, which has real mode.
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE

   Registers in compiled code:
     d2 EAX   d3 ECX   d4 EDX   d5 EBX   d6 ESI   d7 EDI
     a2 where DS begins   a3 ES   a4 SS:ESP   a5 SS:EBP   a6 the CTX   d0 d1 a0 a1 free
   A long is read at once and turned round: ror.w #8, swap, ror.w #8.

   A block belongs to an EIP; if CS begins somewhere else, all are thrown away. The direction flag is clear, or the interpreter works.
   Flags and changed code: see jit.c. What GS, FS and overrides reach may be the display, so routines look at the address. */
#include "doze.h"
#include "jit.h"
#include "pm.h"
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
#define K_ONE 4
#define MAXI 40
typedef struct block { struct block *next; u32 lin; u16 len, x; u32 ip; } BLOCK;
#define ENTRY(b) ((u16 *)((b) + 1))
u32 cs3, jit3_blocks, jit3_flushes, jit3_kills; u8 *jit3_buf, *tab3, slow3; long jit3_size; void **heads3;
#define heads ((BLOCK **)heads3)
#define HEAD(l) ((l) - LOW3 >> 8)
static u8 hot[8192];
#define HOT(l) hot[(l) >> 4 & 8191]
static u16 *ep, *jit_end, gen;

/* ---- decoding ---- */
/* 0 nothing 1 modrm 2 imm8 3 immz 4 modrm imm8 5 modrm immz 6 imm32 of an address 7 far 8 imm16 imm8 9 F6 10 F7 11 0F 13 imm16 */
static const u8 cls[256] = {
    1,1,1,1,2,3,0,0, 1,1,1,1,2,3,0,11, 1,1,1,1,2,3,0,0, 1,1,1,1,2,3,0,0,
    1,1,1,1,2,3,0,0, 1,1,1,1,2,3,0,0, 1,1,1,1,2,3,0,0, 1,1,1,1,2,3,0,0,
    0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,
    0,0,1,1,0,0,0,0, 3,5,2,4,0,0,0,0, 2,2,2,2,2,2,2,2, 2,2,2,2,2,2,2,2,
    4,5,4,4,1,1,1,1, 1,1,1,1,1,1,1,1, 0,0,0,0,0,0,0,0, 0,0,7,0,0,0,0,0,
    6,6,6,6,0,0,0,0, 2,3,0,0,0,0,0,0, 2,2,2,2,2,2,2,2, 3,3,3,3,3,3,3,3,
    4,4,13,0,1,1,4,5, 8,0,13,0,0,2,0,0, 1,1,1,1,2,2,0,0, 1,1,1,1,1,1,1,1,
    2,2,2,2,2,2,2,2, 3,3,7,2,0,0,0,0, 0,0,0,0,0,0,9,10, 0,0,0,0,0,0,1,1 };
typedef struct { u32 ip, next, to; const u8 *m; u16 op; u8 ovr, rep, w16, k, use, def, live, ext; } INS;     /* op: 100-1FF is 0F xx; ovr: 0-5 or 9; m: behind the opcode */
static INS ins[MAXI + 1]; static int ni; static INS *in; static INS D;
static u32 imm32(const u8 *p) { return (u32)(p[0] | p[1] << 8) | (u32)(p[2] | p[3] << 8) << 16; }
static int imm16(const u8 *p) { return p[0] | p[1] << 8; }
static int mlen(const u8 *m)
{
    int r = *m & 7, d = *m >> 6, n = 1; if (d == 3) return 1;
    if (r == 4) { n = 2; if (!d && (m[1] & 7) == 5) return 6; }
    return d == 1 ? n + 1 : d == 2 || r == 5 ? n + 4 : n;
}
static void decode(u32 ip)
{
    const u8 *p = ram + cs3 + ip, *q = p; int o, c, n, r, z; static const u8 u[8] = { FV, FC, FZ, FC | FZ, FN, FP, FN | FV, NZVC & ~FC };
    D.ip = ip; D.ovr = 9; D.rep = D.w16 = D.k = D.use = D.def = 0;
    for (n = 0; n < 14; n++, q++)
    {
        o = *q;
        if (o == 0x26) D.ovr = 0; else if (o == 0x2e) D.ovr = 1; else if (o == 0x36) D.ovr = 2; else if (o == 0x3e) D.ovr = 3; else if (o == 0x64) D.ovr = 4; else if (o == 0x65) D.ovr = 5;
        else if (o == 0x66) D.w16 = 1; else if (o == 0xf2 || o == 0xf3) D.rep = (u8)o; else if (o != 0xf0) break;
    }
    if (o == 0x67) { D.op = 0x67; D.k = K_ONE | K_END; D.use = ALL; D.next = ip + 1; return; }
    q++; z = D.w16 ? 2 : 4; c = cls[o];
    if (o == 0x0f)
    {
        o = *q++; D.m = q; r = *q >> 3 & 7; D.ext = (u8)r; D.op = (u16)(0x100 | o);
        if (o >= 0x80 && o < 0x90) { D.next = ip + (u32)(q - p) + 4; D.to = D.next + imm32(q); D.op = (u16)(0x70 | (o & 15)); D.use = u[o >> 1 & 7]; D.k = K_COND; if (D.w16) { D.next -= 2; D.k = K_ONE | K_END; D.use = ALL; } return; }
        if (o >= 0x90 && o < 0xa0) { q += mlen(q); D.next = ip + (u32)(q - p); D.use = u[o >> 1 & 7]; return; }
        if (o >= 0xc8 && o < 0xd0) { D.next = ip + (u32)(q - p); return; }
        switch (o)
        {
        case 0xa4: case 0xac: D.def = q[mlen(q)] & 31 ? ALL : 0; q += mlen(q) + 1; break; case 0xa5: case 0xad: q += mlen(q); D.use = ALL; break;
        case 0xaf: q += mlen(q); D.def = ALL; break;
        case 0xb6: case 0xb7: case 0xbe: case 0xbf: q += mlen(q); break;
        case 0xa3: case 0xab: case 0xb3: case 0xbb: case 0xbc: case 0xbd: case 0xb0: case 0xb1: case 0xc0: case 0xc1: q += mlen(q); D.k = K_ONE; D.use = ALL; break; case 0xba: q += mlen(q) + 1; D.k = K_ONE; D.use = ALL; break;
        case 0xa0: case 0xa8: D.k = K_ONE; D.use = 0; break;
        default: D.k = K_ONE | K_END; D.use = ALL;
        }
        D.next = ip + (u32)(q - p); return;
    }
    D.op = (u16)o; D.m = q; r = *q >> 3 & 7; D.ext = (u8)r;
    switch (c)
    {
    case 1: q += mlen(q); break; case 2: q++; break; case 3: q += z; break; case 4: q += mlen(q) + 1; break; case 5: q += mlen(q) + z; break; case 6: q += 4; break; case 7: q += z + 2; break; case 8: q += 3; break;
    case 9: q += mlen(q) + (r < 2); break; case 10: q += mlen(q) + (r < 2 ? z : 0); break; case 13: q += 2; break;
    }
    D.next = ip + (u32)(q - p);
    if (o < 0x40 && (o & 7) < 6) { r = o >> 3 & 7; D.def = ALL; if (r == 2 || r == 3) D.use = FC; return; }
    if (o >= 0x40 && o < 0x50) { D.def = ALL & ~FC; return; }
    if (o >= 0x50 && o < 0x60) return;
    if (o >= 0x70 && o < 0x80) { D.use = u[o >> 1 & 7]; D.k = K_COND; D.to = D.next + (s32)(s8)q[-1]; return; }
    if (o >= 0xb0 && o < 0xc0) return;
    if (o >= 0xd8 && o < 0xe0) { D.k = K_ONE; if (o == 0xdf || o == 0xdb) D.use = 0; return; }           /* FNSTSW AX, too, leaves the flags alone */
    switch (o)
    {
    case 0x68: case 0x6a: case 0x86: case 0x87: case 0x88: case 0x89: case 0x8a: case 0x8b: case 0x8c: case 0x8d: case 0x8f: case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: case 0x98: case 0x99: case 0x9b:
    case 0xa0: case 0xa1: case 0xa2: case 0xa3: case 0xc6: case 0xc7: case 0xc9: case 0x06: case 0x0e: case 0x16: case 0x1e: break;
    case 0x07: case 0x1f: case 0x8e: D.k = K_ONE; break;
    case 0x60: case 0x61: case 0xc8: D.k = K_ONE; break;
    case 0x69: case 0x6b: D.def = ALL; break;
    case 0x80: case 0x81: case 0x82: case 0x83: D.def = ALL; if (r == 2 || r == 3) D.use = FC; break;
    case 0x84: case 0x85: case 0xa8: case 0xa9: D.def = ALL; break;
    case 0xe8: case 0xe9: D.k = K_END; D.to = D.next + imm32(D.m); if (D.w16) { D.k |= K_ONE; D.use = ALL; } break; case 0xeb: D.k = K_END; D.to = D.next + (s32)(s8)D.m[0]; break;
    case 0xc2: case 0xc3: D.k = K_END; if (D.w16) { D.k |= K_ONE; D.use = ALL; } break;
    case 0x9c: D.k = K_ONE; D.use = ALL; break;
    case 0xa4: case 0xa5: case 0xaa: case 0xab: break;
    case 0xac: case 0xad: if (D.rep) D.k = K_ONE; break;
    case 0xa6: case 0xa7: case 0xae: case 0xaf: D.k = K_ONE; D.use = D.rep ? ALL : 0; break;
    case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xd2: case 0xd3:
        D.use = r == 2 || r == 3 ? FC : 0; if (r < 4) break;
        if (o == 0xd0 || o == 0xd1 || (o < 0xc2 && q[-1] & 31)) D.def = ALL;
        break;
    case 0xe0: case 0xe1: D.use = FZ; D.k = K_COND; D.to = D.next + (s32)(s8)D.m[0]; break; case 0xe2: case 0xe3: D.k = K_COND; D.to = D.next + (s32)(s8)D.m[0]; break;
    case 0xf5: D.use = FC; D.def = FC; break; case 0xf8: case 0xf9: D.def = FC; break; case 0xfc: break;
    case 0xf6: case 0xf7: if (r != 2) D.def = ALL; if (r > 5) D.def = 0; break;
    case 0xfe: if (r < 2) D.def = ALL & ~FC; else { D.k = K_ONE | K_END; D.use = ALL; } break;
    case 0xff: if (r < 2) D.def = ALL & ~FC; else if (r == 2 || r == 4) { D.k = K_END; if (D.w16) { D.k |= K_ONE; D.use = ALL; } } else if (r != 6) { D.k = K_ONE | K_END; D.use = ALL; } break;
    default: D.k = K_ONE | K_END; D.use = ALL;          /* INT, IRET, far ways, STD, STI, POPF, ports ... */
    }
    if (o == 0x9e) { D.k = K_ONE; D.use = 0; D.def = 0; }
    else if (o == 0x9f || o == 0x27 || o == 0x2f || o == 0x37 || o == 0x3f || o == 0xd4 || o == 0xd5 || o == 0xd7 || o == 0x62 || o == 0x63 || o == 0xe4 || o == 0xe5 || o == 0xe6 || o == 0xe7 || (o >= 0xec && o < 0xf0) || o == 0xfa) { D.k = K_ONE; D.use = ALL; }
}
#define DEFLIVE (opt_exact ? ALL : FC | FZ | FN)
static int budget;
static int follow(u32 ip, int dead, int deep)
{
    int live = 0, n, v;
    for (n = 0; n < 12 && budget > 0; n++)
    {
        if (cs3 + ip >= ramsize - 16) return ALL;
        budget--; decode(ip); live |= D.use & ~dead; dead |= D.def; if ((dead & 15) == 15) break;
        if (D.k & K_END) { if (D.k & K_ONE || (D.op != 0xeb && D.op != 0xe9 && D.op != 0xe8)) break; ip = D.to; continue; }
        if (D.k & K_COND) { u32 a = D.next; if (!deep) break; v = follow(D.to, dead, deep - 1); live |= v; ip = a; continue; }
        ip = D.next;
    }
    return live | (DEFLIVE & ~dead);
}
static int peek(u32 ip) { if (opt_exact || opt_step) return ALL; budget = 40; return follow(ip, 0, 3); }

/* ---- blocks ---- */
#define W(x)    (*ep++ = (u16)(x))
#define L(x)    (*(long *)ep = (long)(x), ep += 2)
#define JSR(f)  (W(0x4eb9), L(f))
#define JMP(f)  (W(0x4ef9), L(f))
static void patch8(u16 *b) { *b |= (u16)(((u8 *)ep - (u8 *)b - 2) & 0xff); }
#define HASH(ip) ((u32 *)(tab3 + (((ip) & 0x3fff) << 3)))
static void hash_set(u32 ip, u16 *code) { u32 *h = HASH(ip); h[0] = ip; h[1] = (u32)code; }
void jit3_flush(void)
{
    u32 i, n = ramsize - LOW3 >> 8, *h, k;
    for (i = 0; i <= n; i++) if (heads[i]) { heads[i] = 0; h = (u32 *)(codemap + (LOW3 >> 3) + (i << 5)); for (k = 0; k < 9; k++) h[k] = 0; }
    h = (u32 *)tab3; for (i = 0; i < 16384; i++) { h[0] = 0xffffffffUL; h[1] = (u32)t3_miss; h += 2; }
    for (i = 0; i < 8192; i++) hot[i] = 0;
    ep = (u16 *)jit3_buf; jit_end = (u16 *)(jit3_buf + jit3_size - 12000); gen++; jit3_flushes++; code_hit = 1;
}
void jit3_init(void) { u32 i, n = ramsize - LOW3 >> 8; for (i = 0; i <= n; i++) heads[i] = 0; for (i = LOW3 >> 3; i < mapsize; i++) codemap[i] = 0; ctx.ht3 = tab3; jit3_flush(); }
static void kill3(BLOCK *b, BLOCK **from)
{
    u16 *e = ENTRY(b); u32 *h = HASH(b->ip); u8 *c = &HOT(b->lin); if (*c < 255) ++*c;
    *from = b->next; if (h[1] == (u32)e) { h[0] = 0xffffffffUL; h[1] = (u32)t3_miss; }
    e[0] = 0x4eb9; *(long *)(e + 1) = (long)t3_relink; jit3_kills++; flush_cache();
}
void changed3(u32 a, u32 n)
{
    u32 e = a + n, c0 = a >> 3, c1 = (e - 1) >> 3, c, k; int any = 0; long p, p0, p1; BLOCK *b, **f; const u8 *m;
    if (!heads3) return;
    if (c1 >= mapsize) c1 = mapsize - 1;
    for (m = codemap + c0, c = c1 - c0 + 1; c && (long)m & 3; c--) if (*m++) { any = 1; break; }
    if (!any) { for (; c >= 4; c -= 4, m += 4) if (*(u32 *)m) { any = 1; break; } for (; c && !any; c--) if (*m++) any = 1; }
    if (!any) return;
    p0 = (long)HEAD(a) - 1; if (p0 < 0) p0 = 0; p1 = (long)HEAD((c1 + 1) << 3); if (p1 > (long)HEAD(ramsize)) p1 = (long)HEAD(ramsize);
    if (n <= 4)
    {
        for (p = p0; p <= p1; p++) for (b = heads[p]; b; b = b->next) if (b->lin < e && b->lin + b->len > a) goto hit;
        return;
    }
hit:
    for (c = c0; c <= c1; c++) codemap[c] = 0;
    for (p = p0; p <= p1; p++) for (f = &heads[p]; (b = *f) != 0; )
    {
        if (b->lin < e && b->lin + b->len > a) { kill3(b, f); code_hit = 1; continue; }
        if (b->lin <= (c1 + 1) << 3 && b->lin + b->len > c0 << 3) for (k = b->lin >> 3; k <= (b->lin + b->len - 1) >> 3; k++) codemap[k] = 1;
        f = &b->next;
    }
}

/* ---- pieces ---- */
static int cur, la, acc, cvm;
static u16 *patch[MAXI + 4]; static u32 ppc[MAXI + 4]; static int npatch;
static const s8 dreg[8] = { 2, 3, 4, 5, -1, -1, 6, 7 };
static const u16 sz[3] = { 0, 0x40, 0x80 }, mv[3] = { 0x1000, 0x3000, 0x2000 };
#define SR_FL() (W(op_movesr | 0x2e), W(C_FL))
#define FL_CCR() (W(0x44ee), W(C_FL))
#define BSW(d) (W(0xe058 | (d)), W(0x4840 | (d)), W(0xe058 | (d)))
static void words(void) { L(in->next); W(acc); }
static void one(void) { JSR(t3_one); L(in->ip); words(); cvm = 0; }
static void finish(int def, int keep)           /* as in jit.c */
{
    int need = la & def & 15, rest = la & 15 & ~def; INS *n = in + 1;
    if (la & (FP | FA)) keep = 1;
    cvm = keep ? 0 : def; if (!need) return;
    if (!keep && cur + 1 < ni && n->k & K_COND && n->op < 0x80 && !(n->use & ~def) && !(n->live & def)) return;
    if (!rest) { SR_FL(); return; }
    W(op_movesr); W(0x0200); W(def); W(0x022e); W(~def & 15); W(C_FL + 1); W(0x812e); W(C_FL + 1); cvm = 0;
}
static void pa_op(int d, int s) { if (la & (FP | FA)) { W(0x3d40 | d); W(C_OP1); W(0x3d40 | s); W(C_OP2); } }
static void pa_res(int r) { if (la & (FP | FA)) { W(0x3d40 | r); W(C_RES); cvm = 0; } }
static void movl(int d, int s) { if (d != s) W(0x2000 | d << 9 | s); }
/* the data register that has register i, or d after it was put there. z: 0 a byte, 1 a word, 2 a long */
static int rg(int i, int d, int z)
{
    int r;
    if (z == 0) { r = dreg[i & 3]; if (i < 4) return r; W(0x3f00 | r); W(0x101f | d << 9); return d; }
    if (dreg[i] >= 0) return dreg[i];
    W(i == 4 ? 0x200c | d << 9 : 0x200d | d << 9); W(0x90ae | d << 9); W(C_SSB); return d;
}
static void rs(int i, int d, int z)             /* d is lost for ESP and EBP */
{
    int r;
    if (z == 0) { r = dreg[i & 3]; if (i < 4) { if (r != d) W(0x1000 | r << 9 | d); return; } W(0x3f00 | r); W(0x1e80 | d); W(0x301f | r << 9); return; }
    r = dreg[i]; if (r >= 0) { if (r != d) W(mv[z] | r << 9 | d); return; }
    if (z == 1) { r = d ? 0 : 1; W(0x3f00 | d); rg(i, d, 2); W(0x301f | d << 9); }                     /* the upper half stays */
    W(0xd0ae | d << 9); W(C_SSB); W(i == 4 ? 0x2840 | d : 0x2a40 | d);
}
/* ---- operands in memory ---- */
enum { E_REG, E_MEM, E_CALL };
static int ek, em, echk, nex; static u16 ex[4]; static const u8 *eimm; static int emod, ereg, erm;
static void put(void) { int i; for (i = 0; i < nex; i++) W(ex[i]); }
static void src(int op) { W(op | em); put(); }
static void dst(int op) { W(op | (em & 7) << 9 | (em >> 3) << 6); put(); }
static void to_a0(void) { if (em != 0x10) { src(0x41c0); em = 0x10; nex = 0; } }
/* (bd, An, Xn*scale); x: data register or -1 */
static void mode(int an, int x, int sc, u32 d)
{
    s32 s = (s32)d; nex = 0;
    if (x < 0)
    {
        if (!s) { em = 0x10 | an; return; }
        if (s >= -32768L && s <= 32767L) { em = 0x28 | an; ex[nex++] = (u16)s; return; }
        em = 0x30 | an; ex[nex++] = 0x0170; ex[nex++] = (u16)(d >> 16); ex[nex++] = (u16)d; return;
    }
    em = 0x30 | an; x = x << 12 | 0x800 | sc << 9;
    if (s >= -128 && s <= 127) { ex[nex++] = (u16)(x | (s & 255)); return; }
    if (s >= -32768L && s <= 32767L) { ex[nex++] = (u16)(x | 0x120); ex[nex++] = (u16)s; return; }
    ex[nex++] = (u16)(x | 0x130); ex[nex++] = (u16)(d >> 16); ex[nex++] = (u16)d;
}
/* base b, index x (-1: none), scale, d, in segment s */
static void at(int s, int b, int x, int sc, u32 d)
{
    int bs = b == 4 || b == 5, xr = -1, any = 0; ek = E_MEM; echk = !bs;
    if (s != (bs ? 2 : 3))        /* another segment: its offset in d0, and routines look where it leads */
    {
        if (b >= 0) { int r = rg(b, 0, 2); movl(0, r); any = 1; }
        if (x >= 0) { int r = rg(x, 1, 2); if (sc) { movl(1, r); W(0xe181 | (sc & 7) << 9 | 8); r = 1; } if (any) W(0xd080 | r); else movl(0, r); any = 1; }
        if (!any) { W(0x203c); L(d); d = 0; }
        W(0x206e); W(C_B + 4 * s);
        if (d) { mode(0, 0, 0, d); } else { em = 0x30; ex[0] = 0x0800; nex = 1; }
        to_a0(); ek = E_CALL; echk = 1; return;
    }
    if (x >= 0) { xr = dreg[x]; if (xr < 0) xr = rg(x, 0, 2); }
    if (bs) { mode(b == 4 ? 4 : 5, xr, sc, d); if (xr == 0) to_a0(); return; }
    { int a = 2;
      if (b < 0) { mode(a, xr, sc, d); if (xr == 0) to_a0(); return; }
      if (xr < 0) { mode(a, dreg[b], 0, d); return; }
      if (!sc && xr) { W(0x41f0 | a); W(xr << 12 | 0x800); mode(0, dreg[b], 0, d); return; }
      W(0x41f0 | a); W(dreg[b] << 12 | 0x800); mode(0, xr, sc, d); to_a0(); }
}
/* what the modrm byte names */
static int gb, gx, gs; static u32 gd;
static void parse(void)
{
    const u8 *p = in->m; int b = *p++; emod = b >> 6; ereg = b >> 3 & 7; erm = b & 7; gb = erm; gx = -1; gs = 0; gd = 0;
    if (emod == 3) { eimm = p; return; }
    if (erm == 4) { int i = *p++; gb = i & 7; gx = i >> 3 & 7; gs = i >> 6; if (gx == 4) gx = -1; if (gb == 5 && !emod) { gb = -1; gd = imm32(p); p += 4; } }
    else if (erm == 5 && !emod) { gb = -1; gd = imm32(p); p += 4; }
    if (emod == 1) gd = (u32)(s32)(s8)*p++; else if (emod == 2) { gd = imm32(p); p += 4; }
    eimm = p;
}
static void ea(void)
{
    parse(); if (emod == 3) { ek = E_REG; return; }
    at(in->ovr < 9 ? in->ovr : gb == 4 || gb == 5 ? 2 : 3, gb, gx, gs, gd);
}
static void ld(int d, int z)
{
    if (ek == E_CALL) { JSR(z == 0 ? t3_rb : z == 1 ? t3_rw : t3_rl); if (d) W(mv[z] | d << 9); return; }
    src(mv[z] | d << 9); if (z == 1) W(0xe058 | d); else if (z == 2) BSW(d);
}
static void look(void)
{
    if (!echk || ek != E_MEM) return;
    to_a0(); W(0x2008); W(0xe688); W(0x2240); W(0xd3ee); W(C_XMAP); W(0x4a11); W(0x670c); JSR(t3_wchk); words();
}
static void st(int d, int z)                    /* d0 and d1 are lost */
{
    if (ek == E_CALL) { if (d != 1) W(mv[z] | 0x200 | d); JSR(z == 0 ? t3_wb : z == 1 ? t3_ww : t3_wl); words(); return; }
    if (echk) to_a0();
    if (z == 0) { dst(0x1000 | d); return; }
    if (d > 1) { W(mv[z] | d); d = 0; }
    if (z == 1) { W(0xe058 | d); dst(0x3000 | d); } else { BSW(d); dst(0x2000 | d); }
}
static void push(int d) { if (d > 1) { W(0x2000 | d); d = 0; } BSW(d); W(0x2900 | d); }
static u32 swapped(u32 v) { return v >> 24 | (v >> 8 & 0xff00) | (v << 8 & 0xff0000UL) | v << 24; }
static void pushi(u32 v) { W(0x293c); L(swapped(v)); }
static void pop(int d) { W(0x201c | d << 9); BSW(d); }

/* ---- the way out ---- */
static void charge(int t) { if (t > 0 && t <= 8) W(0x516e | (t & 7) << 9); else { W(0x046e); W(t); } W(C_CYC); }
static void leave(u32 to, int t)
{
    charge(t);
    if (opt_step || !opt_link) { W(0x203c); L(to); JMP(t3_disp); return; }
    if (to <= in->ip || (to ^ in->ip) & 0xfffff800UL) { W(0x6a00); patch[npatch] = ep; ppc[npatch++] = to; W(0); W(0x203c); L(to); JMP(t3_exit); }
    else { W(0x6000); patch[npatch] = ep; ppc[npatch++] = to; W(0); }
}
/* ---- instructions ---- */
static const u16 aop[8] = { 0xd000, 0x8000, 0xd100, 0x9100, 0xc000, 0x9000, 0xb100, 0xb000 };
static void get_x(void) { W(0x122e); W(C_FL + 1); W(0xe209); }
static void op_rr(int op, int d, int s, int z)
{
    z = sz[z];
    if (op == 2 || op == 3) { W(0xb000 | z); W(aop[op] | z | d << 9 | s); return; }
    if (op == 6) { W(0xb100 | z | s << 9 | d); return; }
    W(aop[op] | z | d << 9 | s);
}
static void imm(u32 v, int z) { if (z == 2) L(v); else W(z ? v & 0xffff : v & 255); }
static void op_ri(int op, int d, u32 v, int z)
{
    static const u16 io[8] = { 0x0600, 0x0000, 0, 0, 0x0200, 0x0400, 0x0a00, 0x0c00 }; s32 sv = z == 2 ? (s32)v : z ? (s32)(short)v : (s32)(s8)v;
    if ((op == 0 || op == 5) && sv > 0 && sv <= 8) { W((op ? 0x5100 : 0x5000) | sz[z] | (int)(sv & 7) << 9 | d); return; }
    if (op == 7 && !sv) { W(0x4a00 | sz[z] | d); return; }
    if (z == 2 && sv >= -128 && sv <= 127 && d != 0 && op != 6) { W(0x7000 | (sv & 255)); W(aop[op] | 0x80 | d << 9); return; }
    W(io[op] | sz[z] | d); imm(v, z);
}
static void seti(int d, u32 v, int z)           /* a number in d0 or d1 */
{
    s32 s = (s32)v; if (z == 2 && s >= -128 && s <= 127) W(0x7000 | d << 9 | (s & 255)); else { W((z == 2 ? 0x203c : z ? 0x303c : 0x103c) | d << 9); imm(v, z); }
}
/* d op= s, or v if s is -1; s is not d1 for ADC and SBB unless d is not */
static void do_alu(int op, int d, int s, u32 v, int z)
{
    if (op == 7 && la & (FP | FA))              /* a real subtraction on a copy */
    {
        if (s < 0) seti(0, v, z); else if (s) movl(0, s);
        W(0x2f00 | d); pa_op(d, 0); W(0x9000 | sz[z] | d << 9); SR_FL(); W(0x3d40 | d); W(C_RES); W(0x201f | d << 9); cvm = 0; return;
    }
    if (op == 2 || op == 3)
    {
        if (s < 0) { seti(0, v, z); s = 0; } else if (s == 1) { W(0x2001); s = 0; }
        pa_op(d, s); if (d == 1) { W(0x2f01); get_x(); W(0x221f); } else get_x();
        op_rr(op, d, s, z); finish(NZVC, 0); pa_res(d); return;
    }
    if (la & (FP | FA)) { if (s < 0) { W(0x3d40 | d); W(C_OP1); W(0x3d7c); W(v & 0xffff); W(C_OP2); } else pa_op(d, s); if (op == 1 || op == 4 || op == 6) { W(0x426e); W(C_OP1); W(0x426e); W(C_OP2); } }
    if (s < 0) op_ri(op, d, v, z); else op_rr(op, d, s, z);
    finish(NZVC, 0);
    if (op != 7 && la & (FP | FA)) { pa_res(d); if (op == 1 || op == 4 || op == 6) { W(0x3d40 | d); W(C_OP1); } }
}
/* back into a register that is not in a data register itself; the flags are kept first */
static void giveback(int i, int d, int z) { if (z ? dreg[i] >= 0 : i < 4) return; finish(cvm, 1); rs(i, d, z); cvm = 0; }
static void keepfl(void) { finish(cvm, 1); cvm = 0; }
#define Z ((in->op & 1) ? in->w16 ? 1 : 2 : 0)
#define ZW (in->w16 ? 1 : 2)
static u32 fimm(const u8 *p, int z) { return z == 2 ? imm32(p) : z ? (u32)imm16(p) : p[0]; }
static void group_alu(int o)
{
    int op = o >> 3 & 7, f = o & 7, z = Z, d, s, a, b;
    if (f >= 4) { do_alu(op, 2, -1, fimm(in->m, z), z); return; }
    ea();
    if (ek == E_REG)
    {
        a = f < 2 ? erm : ereg; b = f < 2 ? ereg : erm;
        if ((op == 6 || op == 5) && a == b && z == 2 && dreg[a] >= 0 && !(la & (FP | FA))) { W(0x7000 | dreg[a] << 9); finish(NZVC, 0); return; }
        s = rg(b, 0, z); d = rg(a, 1, z); do_alu(op, d, s, 0, z); if (op != 7) giveback(a, d, z); return;
    }
    if (f >= 2) { ld(0, z); d = rg(ereg, 1, z); do_alu(op, d, 0, 0, z); if (op != 7) giveback(ereg, d, z); return; }
    if (op == 7 && !(la & (FP | FA)) && z == 0 && ek == E_MEM) { s = rg(ereg, 0, 0); ld(1, 0); do_alu(7, 1, s, 0, 0); return; }
    ld(1, z); s = rg(ereg, 0, z); do_alu(op, 1, s, 0, z);
    if (op != 7) { keepfl(); st(1, z); look(); }
}
static void group_80(int o)
{
    int z = Z, op, d; u32 v; ea(); op = ereg; v = o == 0x83 ? (u32)(s32)(s8)eimm[0] : fimm(eimm, z);
    if (ek == E_REG)
    {
        if (z == 2 && erm == 4 && (op == 0 || op == 5) && !(la & ALL)) { if (op) v = (u32)0 - v; if ((s32)v >= -32768L && (s32)v <= 32767L) { W(0x49ec); W(v & 0xffff); } else { W(0xd9fc); L(v); } cvm = 0; return; }
        d = rg(erm, 1, z); do_alu(op, d, -1, v, z); if (op != 7) giveback(erm, d, z); return;
    }
    if (op == 7 && !(la & (FP | FA)) && z == 0 && ek == E_MEM) { if (v) { src(0x0c00 | 0); ep -= nex; W(v & 255); put(); } else src(0x4a00); finish(NZVC, 0); return; }
    ld(1, z); do_alu(op, 1, -1, v, z); if (op != 7) { keepfl(); st(1, z); look(); }
}
static void incdec(int d, int dec, int z)
{
    if (la & (FP | FA)) { W(0x3d40 | d); W(C_OP1); W(0x3d7c); W(1); W(C_OP2); }
    W((dec ? 0x5300 : 0x5200) | sz[z] | d); finish(NZVC & ~FC, 0); pa_res(d);
}
static void test(int d, int s, u32 v, int z)    /* d may be lost if it is d1 */
{
    if (s == d) W(0x4a00 | sz[z] | d); else { if (s < 0) seti(0, v, z); else if (s) movl(0, s); W(0xc000 | sz[z] | d); s = 0; }
    finish(NZVC, 0); if (la & (FP | FA)) { if (s == d) movl(0, d); W(0x3d40); W(C_RES); W(0x3d40); W(C_OP1); W(0x426e); W(C_OP2); cvm = 0; }
}
static void shift(int o)
{
    int z = Z, op = in->ext, n, d; u16 *b = 0; static const u16 t[8] = { 0xe118, 0xe018, 0xe110, 0xe010, 0xe108, 0xe008, 0xe108, 0xe000 };
    n = o < 0xd0 ? in->m[mlen(in->m)] & 31 : o < 0xd2 ? 1 : -1; if (n == 0) return;
    if ((op == 2 || op == 3) && n != 1) { one(); return; }
    if (la & FV && (op < 4 || (op == 5 && n == 1) || opt_exact) && !((op == 4 || op == 6) && n == 1)) { one(); return; }
    if (opt_exact && (n > (8 << z) || n < 0)) { one(); return; }
    ea(); if (ek == E_REG) d = rg(erm, 1, z); else { d = 1; ld(1, z); }
    if (n < 0) { W(0x701f); W(0xc003); b = ep; W(0x6700); }
    else if (op == 2 || op == 3) { if (d == 1) W(0x2f01); get_x(); if (d == 1) W(0x221f); }
    else if (n > 8) W(0x7000 | n);
    if ((op == 4 || op == 6) && n == 1) W(0xe300 | sz[z] | d);
    else if (n > 0 && n <= 8) W(t[op] | sz[z] | (n & 7) << 9 | d); else W(t[op] | 0x20 | sz[z] | d);
    if (op >= 4) { finish(NZVC, n < 0 || d == 1); if (la & (FP | FA)) { W(0x3d40 | d); W(C_RES); W(0x3d40 | d); W(C_OP1); W(0x426e); W(C_OP2); cvm = 0; } } else finish(FC, 1);
    if (ek == E_REG) { if (d == 1) { rs(erm, 1, z); cvm = 0; } } else { st(1, z); look(); cvm = 0; }
    if (b) { patch8(b); cvm = 0; }
}
static void mulfl(void) { if (la & (FC | FV)) { SR_FL(); JSR(t_mulf); } }        /* C and V, unless Z */
static void group_f6(int o)
{
    int z = Z, d, r = in->ext; u16 *b, *c, *e;
    if ((r > 5 && z != 2) || (opt_exact && r > 3)) { one(); return; }
    ea(); if (ek == E_REG) d = rg(erm, 1, z); else { d = 1; ld(1, z); }
    if (r < 2) { test(d, -1, fimm(eimm, z), z); return; }
    if (r < 4)
    {
        if (r == 3) { if (la & (FP | FA)) { W(0x426e); W(C_OP1); W(0x3d40 | d); W(C_OP2); } W(0x4400 | sz[z] | d); finish(NZVC, d == 1); pa_res(d); }
        else { W(0x4600 | sz[z] | d); cvm = 0; }
        if (ek == E_REG) { if (d == 1) { rs(erm, 1, z); cvm = 0; } } else { st(1, z); look(); cvm = 0; }
        return;
    }
    cvm = 0;
    if (z == 0)
    {
        if (d != 1) W(0x1200 | d);
        if (r == 4) { W(0x0241); W(255); W(0x7000); W(0x1002); W(0xc0c1); W(0x3400); if (la & (FC | FV)) { W(0x0240); W(0xff00); mulfl(); } }
        else { W(0x4881); W(0x3002); W(0x4880); W(0xc1c1); W(0x3400); if (la & (FC | FV)) { W(0x3200); W(0x4881); W(0xb041); mulfl(); } }
        return;
    }
    if (z == 1) { if (d != 1) W(0x3200 | d); W(0x3002); W(r == 4 ? 0xc0c1 : 0xc1c1); W(0x3400); W(0x3200); if (r == 5) W(0x48c1); W(0x2f00); if (la & (FC | FV)) { if (r == 4) { W(0x4840); W(0x4a40); } else W(0xb081); mulfl(); } W(0x381f); W(0x548f); return; }
    if (r < 6)
    {
        W(0x4c00 | d); W(0x2404 | (r == 5 ? 0x800 : 0));       /* mul.l d,d4:d2 */
        if (la & (FC | FV)) { if (r == 4) W(0x4a84); else { W(0x2002); W(0xd080); W(0x9180); W(0xb084); } mulfl(); }
        return;
    }
    W(0x4a80 | d); b = ep; W(0x6700);                         /* div.l d,d4:d2. A result that is too large leaves both alone */
    if (d != 1 && (d == 2 || d == 4)) { W(0x2200 | d); d = 1; }
    W(0x4c40 | d); W(0x2404 | (r == 7 ? 0x800 : 0)); c = ep; W(0x6900); e = ep; W(0x6000); patch8(b); patch8(c); one(); patch8(e); cvm = 0;
}
/* C of a shift, into the flags in memory */
static void mvfl(void) { if (la & FC) { W(0x54c2 | 1 << 8); W(0x4402); W(0x1d42); W(C_FL + 1); } }
static int jcc(int k) { static const u8 cc[8] = { 9, 5, 7, 3, 11, 0, 13, 15 }; return cc[k >> 1] ^ (k & 1); }
static void parity(void)                        /* Z is on if PF is off */
{
    W(0x302e); W(C_RES); W(0x3200); W(0xe809); W(0xb300); W(0x1200); W(0xe409); W(0xb300); W(0x1200); W(0xe209); W(0xb300); W(0x4600); W(0x0800); W(0);
}
static void branch(int o)
{
    int cv = cvm, k; u16 *b, *c;
    if (o < 0x80)
    {
        if ((o & 14) == 10) { parity(); k = o & 1 ? 7 : 6; cv = 0; }           /* JP: NE */
        else { if (in->use & ~cv) { FL_CCR(); cv = 15; } k = jcc(o & 15); }
        b = ep; W(0x6000 | (k ^ 1) << 8); leave(in->to, acc); patch8(b); cvm = cv; return;
    }
    if (o == 0xe3) { W(0x4a83); b = ep; W(0x6600); leave(in->to, acc); patch8(b); cvm = 0; return; }
    W(0x5383);
    if (o == 0xe2) { b = ep; W(0x6700); leave(in->to, acc); patch8(b); }
    else { b = ep; W(0x6700); FL_CCR(); c = ep; W(o == 0xe1 ? 0x6600 : 0x6700); leave(in->to, acc); patch8(b); patch8(c); }
    cvm = 0;
}
static void strings(int o)
{
    int z = Z, s = in->ovr < 9 ? in->ovr : 3, k = o & 0xfe, n = z == 2 ? 0x5880 : z ? 0x5480 : 0x5280;
    if (in->rep)
    {
        if (k == 0xa4) { if (s == 3) { W(0x41f2); W(0x6800); } else { W(0x206e); W(C_B + 4 * s); W(0xd1c6); } W(0x43f3); W(0x7800); JSR(t3_movs); } else { W(0x43f3); W(0x7800); JSR(t3_stos); }
        W(z); L(in->ip); words(); cvm = 0; return;
    }
    if (k != 0xaa) { at(s, 6, -1, 0, 0); if (k == 0xac) { ld(2, z); W(n | 6); cvm = 0; return; } ld(1, z); W(n | 6); }
    W(0x41f3); W(0x7800); em = 0x10; nex = 0; ek = E_CALL; echk = 1; W(n | 7); st(k == 0xa4 ? 1 : 2, z); cvm = 0;
}
static void lea(void)
{
    int d, x; parse(); d = dreg[ereg]; x = gx >= 0 ? dreg[gx] : -1; cvm = 0;
    if (emod == 3 || in->w16) { one(); return; }
    if (gx < 0 && gb < 0) { if (d >= 0) { W(0x203c | d << 9); L(gd); } else { W(0x203c); L(gd); rs(ereg, 0, 2); } return; }
    if (ereg == 4 && gb == 4 && gx < 0) { if ((s32)gd >= -32768L && (s32)gd <= 32767L) { W(0x49ec); W(gd & 0xffff); } else { W(0xd9fc); L(gd); } return; }
    if (gx < 0 && dreg[gb] >= 0)
    {
        int t = d >= 0 ? d : 0; movl(t, dreg[gb]); if (gd) { if ((s32)gd > 0 && gd <= 8) W(0x5080 | (gd & 7) << 9 | t); else if ((s32)gd < 0 && (s32)gd >= -8) W(0x5180 | ((u32)0 - gd & 7) << 9 | t); else { W(0x0680 | t); L(gd); } }
        if (d < 0) rs(ereg, 0, 2); return;
    }
    if (gx >= 0 && x < 0) x = rg(gx, 0, 2);
    if (gb == 4 || gb == 5) { mode(gb, x, gs, gd); src(0x41c0); if (d >= 0) { W(0x2008 | d << 9); W(0x90ae | d << 9); W(C_SSB); } else W(ereg == 4 ? 0x2848 : 0x2a48); return; }
    if (gb >= 0) { W(0x2040 | dreg[gb]); mode(0, x, gs, gd); src(0x41c0); }
    else { W(0x41f0); W(x << 12 | 0x800 | gs << 9 | 0x1b0); L(gd); }            /* no base */
    if (d >= 0) W(0x2008 | d << 9); else { W(0x2008); rs(ereg, 0, 2); }
}
static void compile_one(void)
{
    int o = in->op, d, s, z = Z, r = in->ext; u32 v;
    if (in->k & K_ONE) { one(); return; }
    if (o < 0x40 && (o & 7) < 6) { group_alu(o); return; }
    if (o >= 0x40 && o < 0x50) { z = ZW; d = rg(o & 7, 1, z); incdec(d, o & 8, z); giveback(o & 7, d, z); return; }
    if (o >= 0x50 && o < 0x58) { if (in->w16) { one(); return; } d = rg(o & 7, 0, 2); push(d); cvm = 0; return; }
    if (o >= 0x58 && o < 0x60) { if (in->w16) { one(); return; } d = dreg[o & 7]; if (d >= 0) pop(d); else { pop(0); rs(o & 7, 0, 2); } cvm = 0; return; }
    if (o >= 0x70 && o < 0x80) { branch(o); return; }
    if (o >= 0xb0 && o < 0xb8) { if (o < 0xb4) { W(0x103c | dreg[o & 3] << 9); W(in->m[0]); } else { W(0x103c); W(in->m[0]); rs(o & 7, 0, 0); } cvm = 0; return; }
    if (o >= 0xb8 && o < 0xc0)
    {
        z = ZW; v = fimm(in->m, z); d = dreg[o & 7]; cvm = 0; if (d >= 0) seti(d, v, z); else { seti(0, v, z); rs(o & 7, 0, z); } return;
    }
    if (o >= 0x91 && o < 0x98)
    {
        d = dreg[o & 7]; if (in->w16) { one(); return; } if (d >= 0) W(0xc540 | d); else { rg(o & 7, 1, 2); W(0x2002); W(0x2401); rs(o & 7, 0, 2); } cvm = 0; return;
    }
    if (o >= 0x190 && o < 0x1a0)                /* SETcc */
    {
        int k; if ((o & 14) == 10) { parity(); k = o & 1 ? 7 : 6; } else { if (in->use & ~cvm) FL_CCR(); k = jcc(o & 15); }
        W(0x50c0 | k << 8); W(0x4400); cvm = 0; parse(); if (emod == 3) { rs(erm, 0, 0); return; } W(0x3f00); ea(); W(0x301f); st(0, 0); look(); return;
    }
    if (o >= 0x1c8 && o < 0x1d0) { if (in->w16) { one(); return; } d = dreg[o & 7]; if (d >= 0) BSW(d); else { rg(o & 7, 0, 2); BSW(0); rs(o & 7, 0, 2); } cvm = 0; return; }
    switch (o)
    {
    case 0x06: case 0x0e: case 0x16: case 0x1e: one(); break;
    case 0x68: if (in->w16) { one(); break; } pushi(imm32(in->m)); cvm = 0; break; case 0x6a: if (in->w16) { one(); break; } pushi((u32)(s32)(s8)in->m[0]); cvm = 0; break;
    case 0x69: case 0x6b: case 0x1af:
        if (opt_exact || in->w16) { one(); break; }
        ea(); if (ek == E_REG) { d = rg(erm, 1, 2); movl(1, d); } else ld(1, 2);
        if (o == 0x1af) { s = rg(ereg, 0, 2); W(0x4c00 | s); } else W(0x4c3c); W(0x1800); if (o != 0x1af) L(o == 0x69 ? imm32(eimm) : (u32)(s32)(s8)eimm[0]);  /* muls.l ,d1 */
        if (la & (FC | FV)) { W(0x50c0 | 9 << 8); W(0x0200); W(3); W(0x1d40); W(C_FL + 1); }           /* V: C and V */
        rs(ereg, 1, 2); cvm = 0; break;
    case 0x80: case 0x81: case 0x82: case 0x83: group_80(o); break;
    case 0x84: case 0x85: ea(); if (ek == E_REG) d = rg(erm, 1, z); else { d = 1; ld(1, z); } s = rg(ereg, 0, z); if (ek == E_REG && erm == ereg) s = d; test(d, s, 0, z); break;
    case 0xa8: case 0xa9: test(2, -1, fimm(in->m, z), z); break;
    case 0x86: case 0x87:
        ea();
        if (ek == E_REG)
        {
            if (z == 2 && dreg[erm] >= 0 && dreg[ereg] >= 0) { if (erm != ereg) W(0xc140 | dreg[erm] << 9 | dreg[ereg]); cvm = 0; break; }
            d = rg(erm, 0, z); movl(0, d); s = rg(ereg, 1, z); movl(1, s); W(0x2f00); rs(erm, 1, z); W(0x201f); rs(ereg, 0, z);
        }
        else if (ek == E_CALL) { one(); break; }
        else { to_a0(); ld(1, z); W(0x2f01); d = rg(ereg, 1, z); st(d, z); W(0x221f); rs(ereg, 1, z); look(); }
        cvm = 0; break;
    case 0x88: case 0x89: ea(); if (ek == E_REG) { if (z == 2 && erm == 5 && ereg == 4) W(0x2a4c); else if (z == 2 && erm == 4 && ereg == 5) W(0x284d); else { s = rg(ereg, 0, z); if (z && dreg[erm] < 0 && s) { movl(0, s); s = 0; } rs(erm, s, z); } } else { st(rg(ereg, 1, z), z); look(); } cvm = 0; break;
    case 0x8a: case 0x8b: ea();
        if (ek == E_REG) { if (z == 2 && ereg == 5 && erm == 4) W(0x2a4c); else if (z == 2 && ereg == 4 && erm == 5) W(0x284d); else { s = rg(erm, 0, z); if (z && dreg[ereg] < 0 && s) { movl(0, s); s = 0; } rs(ereg, s, z); } }
        else { d = z ? dreg[ereg] : ereg < 4 ? dreg[ereg] : -1; if (d >= 0) ld(d, z); else { ld(0, z); rs(ereg, 0, z); } } cvm = 0; break;
    case 0x8c: one(); break; case 0x8d: lea(); break;
    case 0x8f: one(); break; case 0x90: case 0x9b: case 0xfc: break;
    case 0x98: W(in->w16 ? 0x4882 : 0x48c2); cvm = 0; break;
    case 0x99: if (in->w16) { one(); break; } W(0x2802); W(0xd884); W(0x9984); cvm = 0; break;         /* add.l d4,d4 subx.l d4,d4 */
    case 0xa0: case 0xa1: case 0xa2: case 0xa3: at(in->ovr < 9 ? in->ovr : 3, -1, -1, 0, imm32(in->m)); if (o < 0xa2) ld(2, z); else { st(2, z); look(); } cvm = 0; break;
    case 0xa4: case 0xa5: case 0xaa: case 0xab: case 0xac: case 0xad: strings(o); break;
    case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xd2: case 0xd3: shift(o); break;
    case 0xc2: case 0xc3: pop(0); if (o == 0xc2) { W(0xd9fc); L((u32)imm16(in->m)); } charge(acc); JMP(t3_disp); break;
    case 0xc6: case 0xc7: ea(); v = fimm(eimm, z); if (ek == E_REG) { seti(1, v, z); rs(erm, 1, z); }
        else if (ek == E_MEM) { if (echk) to_a0(); if (!v) { W(0x4200 | sz[z] | em); put(); } else { dst(z == 2 ? 0x203c : z ? 0x303c : 0x103c); ep -= nex; if (z == 2) L(swapped(v)); else W(z ? (v & 255) << 8 | (v >> 8 & 255) : v & 255); put(); } look(); }
        else { seti(1, v, z); st(1, z); } cvm = 0; break;
    case 0xc9: W(0x284d); pop(0); rs(5, 0, 2); cvm = 0; break;
    case 0xe0: case 0xe1: case 0xe2: case 0xe3: branch(o); break;
    case 0xe8: pushi(in->next); leave(in->to, acc); break; case 0xe9: case 0xeb: leave(in->to, acc); break;
    case 0xf5: W(0x0a2e); W(1); W(C_FL + 1); cvm = 0; break; case 0xf8: W(0x022e); W(14); W(C_FL + 1); cvm = 0; break; case 0xf9: W(0x002e); W(1); W(C_FL + 1); cvm = 0; break;
    case 0xf6: case 0xf7: group_f6(o); break;
    case 0xfe: case 0xff:
        ea();
        if (r < 2) { if (ek == E_REG) { d = rg(erm, 1, z); incdec(d, r, z); giveback(erm, d, z); } else { ld(1, z); incdec(1, r, z); if (cvm && la & 14) finish(NZVC & ~FC, 1); cvm = 0; st(1, z); look(); } break; }
        if (r == 6) { if (in->w16) { one(); break; } if (ek == E_REG) push(rg(erm, 0, 2)); else { ld(1, 2); push(1); } cvm = 0; break; }
        if (ek == E_REG) { d = rg(erm, 1, 2); movl(1, d); } else ld(1, 2);
        if (r == 2) pushi(in->next); charge(acc); W(0x2001); JMP(t3_disp); break;
    case 0x1a4: case 0x1ac:                     /* SHLD and SHRD by a number */
        { int n; ea(); n = eimm[0] & 31; if (!n) break; if (in->w16 || la & (FV | FP | FA)) { one(); break; }
          if (ek == E_REG) { d = rg(erm, 1, 2); movl(1, d); } else ld(1, 2); s = rg(ereg, 0, 2); movl(0, s); W(0x2f02); if (ek == E_CALL || em == 0x10) W(0x2f08);
          if (n > 8) W(0x7400 | n);
          if (o == 0x1a4) { W(n > 8 ? 0xe5a9 : 0xe189 | (n & 7) << 9); mvfl(); W(0x7400 | (32 - n)); W(0xe4a8); } else { W(n > 8 ? 0xe4a9 : 0xe089 | (n & 7) << 9); mvfl(); W(0x7400 | (32 - n)); W(0xe5a8); }
          W(0x8280); if (la & (FZ | FN)) { u16 *b, *c; W(0x022e); W(3); W(C_FL + 1); W(0x4a81); b = ep; W(0x6600); W(0x002e); W(4); W(C_FL + 1); patch8(b); W(0x4a81); c = ep; W(0x6a00); W(0x002e); W(8); W(C_FL + 1); patch8(c); }
          if (ek == E_CALL || em == 0x10) W(0x205f); W(0x241f); if (ek == E_REG) rs(erm, 1, 2); else { st(1, 2); look(); } cvm = 0; break; }
    case 0x1a5: case 0x1ad: one(); break;
    case 0x1b6: case 0x1b7: case 0x1be: case 0x1bf:
        z = o & 1; ea(); if (o < 0x1b8) W(0x7200);
        if (ek == E_REG) { d = rg(erm, 0, z); W((z ? 0x3200 : 0x1200) | d); } else if (ek == E_CALL) { ld(0, z); W((z ? 0x3200 : 0x1200) | 0); } else ld(1, z);
        if (o >= 0x1b8) W(z ? 0x48c1 : 0x49c1); rs(ereg, 1, ZW); cvm = 0; break;
    default: one();
    }
}
/* ---- a block ---- */
static BLOCK *compile(u32 ip)
{
    BLOCK *b, **h; u16 *e; u32 p, l; int i, live; long d;
    if (ep >= jit_end) jit3_flush();
    b = (BLOCK *)ep; e = ENTRY(b); l = cs3 + ip; b->ip = ip; b->lin = l; b->x = 0;
    if (l < LOW3 || l >= ramsize - 32 || HOT(l) >= 12)
    {
        ep = e; JSR(t3_slow); b->len = 0; hash_set(ip, e); if (l < LOW3 || l >= ramsize) { static BLOCK *none; b->next = none; none = b; } else { h = &heads[HEAD(l)]; b->next = *h; *h = b; } flush_cache(); return b;
    }
    for (ni = 0, p = ip; ni < MAXI; )
    {
        decode(p); ins[ni] = D; ni++; p = D.next;
        if (D.k & K_END || opt_step || p - ip > 220) break;
    }
    in = &ins[ni - 1]; live = in->k & K_ONE ? ALL : in->k & K_END ? in->op == 0xe8 || in->op == 0xe9 || in->op == 0xeb ? peek(in->to) : DEFLIVE : peek(p);
    for (i = ni - 1; i >= 0; i--)
    {
        if (ins[i].k & K_COND) live |= peek(ins[i].to);
        if (opt_exact) live = ALL;
        ins[i].live = (u8)live; live = (live & ~ins[i].def) | ins[i].use;
    }
    ep = e; npatch = 0; acc = 0; cvm = 0;
    for (cur = 0; cur < ni; cur++) { in = &ins[cur]; la = in->live; acc++; compile_one(); }
    in = &ins[ni - 1];
    if (!(in->k & K_END)) leave(p, acc); else if (in->k & K_ONE) { charge(acc); W(0x203c); L(in->next); JMP(t3_dispi); }
    while (ep < e + 3) W(0x4e71);
    b->len = (u16)(p - ip); hash_set(ip, e);
    for (i = 0; i < npatch; i++)
    {
        u16 *at = patch[i], *to = 0; u32 *q = HASH(ppc[i]); if (q[0] == ppc[i]) to = (u16 *)q[1];
        d = (u8 *)to - (u8 *)at; if (to && d >= -32768L && d < 32768L) { *at = (u16)d; continue; }
        *at = (u16)((u8 *)ep - (u8 *)at); if (to) { JMP(to); continue; }
        JSR(t3_link); L(ppc[i]); d = (u8 *)(ep + 1) - (u8 *)at; W(d);
    }
    h = &heads[HEAD(l)]; b->next = *h; *h = b;
    for (l >>= 3; l <= (b->lin + b->len - 1) >> 3; l++) codemap[l] = 1;
    jit3_blocks++; flush_cache(); return b;
}
u8 *jit3_lookup(u32 ip)
{
    BLOCK *b; u32 l = cs3 + ip;
    if (l >= LOW3 && l < ramsize) for (b = heads[HEAD(l)]; b; b = b->next) if (b->ip == ip) { hash_set(ip, ENTRY(b)); return (u8 *)ENTRY(b); }
    return (u8 *)ENTRY(compile(ip));
}
u8 *jit3_link(u16 *stub)
{
    u16 g = gen, *at = (u16 *)((u8 *)(stub + 3) - stub[2]); u8 *to = jit3_lookup(*(u32 *)stub); long d;
    if (g == gen) { d = to - (u8 *)at; if (d >= -32768L && d < 32768L) *at = (u16)d; else { stub[-3] = 0x4ef9; *(u8 **)(stub - 2) = to; } flush_cache(); }
    return to;
}
u8 *jit3_relink(u16 *entry)
{
    u16 g = gen; u8 *to = jit3_lookup(*(u32 *)(entry - 5));
    if (g == gen) { entry[-3] = 0x4ef9; *(u8 **)(entry - 2) = to; flush_cache(); }
    return to;
}
