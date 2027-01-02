/* Doze: the processor with 64 bits. sys386.c includes this, where the computer that Doze runs on can count with 64 bits itself.
   Long mode: pages in 4 levels, interrupts through gates of 16 bytes, SYSCALL, SSE2. Code with 32 and 16 bits runs beside it ("compatibility
   mode"): that is still the business of sys386.c, which has only the paging and the interrupts from here.
   Nothing may have changed when an instruction fails: so memory is read and written before the registers.
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE */

/* ---- memory ---- */
static u32 pin_rd(u32 p, int z)                  /* what is not plain memory */
{
    if (IN_APIC(p))
    {
        return apic_rd(p);
    }
    if (p >= 0xfe000000UL && chip_is(p))
    {
        return chip_rd(p, z);
    }
    return z == 2 ? rl(p) : (u32)(z ? rw_(p) : rb_(p));
}
static void pin_wr(u32 p, u32 v, int z)
{
    if (p >= 0xc0000UL && p < 0x100000UL)
    {
        return;
    }
    if (IN_APIC(p))
    {
        apic_wr(p, v);
    }
    else if (p >= 0xfe000000UL && chip_is(p))
    {
        chip_wr(p, v, z);
    }
    else if (z == 2)
    {
        wl(p, v);
    }
    else if (z)
    {
        ww_(p, (int)(v & 0xffff));
    }
    else
    {
        wb_(p, (int)(v & 255));
    }
}
static u32 where(u64 a, int wr)                 /* whatever pages there are: SSE is for code with 32 bits, too */
{
    return PAE ? walk4(a, US, wr, 0) : phys((u32)a, US, wr);
}
typedef struct { u64 tag; u8 *h; } TQ;
#define NTQ 1024
static TQ tr[NTQ], tw[NTQ];                     /* pages of plain memory: where they are here */
#define TAG(a) (((a) & ~0xfffULL) | 1 | (cpl == 3) << 1)
static u8 *page_of(u64 a, int wr)               /* the host's address, or NULL */
{
    TQ *t = &(wr ? tw : tr)[a >> 12 & (NTQ - 1)];
    u32 p;
    if (t->tag == TAG(a))
    {
        return t->h + (a & 0xfff);
    }
    p = where(a, wr) & 0xfffff000UL;
    if (p >= ramsize - 4096 || (p >= 0xa0000UL && p < 0x100000UL))
    {
        return NULL;
    }
    t->h = ram + p;
    t->tag = TAG(a);
    return t->h + (a & 0xfff);
}
static u64 rdq(u64 a, int z)
{
    int i, n = 1 << z;
    u8 *h;
    u64 v = 0;
    if ((a & 0xfff) + (u32)n > 0x1000)
    {
        for (i = 0; i < n; i++)
        {
            v |= rdq(a + (u64)i, 0) << (8 * i);
        }
        return v;
    }
    h = page_of(a, 0);
    if (h)
    {
        memcpy(&v, h, (size_t)n);
        SEEN();
        return v;
    }
    {
        u32 p = where(a, 0);
        return z == 3 ? pin_rd(p, 2) | (u64)pin_rd(p + 4, 2) << 32 : pin_rd(p, z);
    }
}
static void wrq(u64 a, u64 v, int z)
{
    int i, n = 1 << z;
    u8 *h;
    if ((a & 0xfff) + (u32)n > 0x1000)
    {
        page_of(a + (u64)n - 1, 1);             /* both pages, before the first byte */
        page_of(a, 1);
        for (i = 0; i < n; i++)
        {
            wrq(a + (u64)i, v >> (8 * i), 0);
        }
        return;
    }
    h = page_of(a, 1);
    if (h)
    {
        ORDER();
        switch (z)
        {
        case 0:
            *h = (u8)v;
            return;
        case 1:
            memcpy(h, &v, 2);
            return;
        case 2:
            memcpy(h, &v, 4);
            return;
        }
        memcpy(h, &v, 8);
        return;
    }
    {
        u32 p = where(a, 1);
        if (z == 3)
        {
            pin_wr(p, (u32)v, 2);
            pin_wr(p + 4, (u32)(v >> 32), 2);
            return;
        }
        pin_wr(p, (u32)v, z);
    }
}
typedef union { u64 q[2]; u32 l[4]; u16 w[8]; u8 b[16]; double d[2]; float f[4]; } XMM;
static XMM xmm[16];
static u32 mxcsr = 0x1f80;

/* ---- the instruction's bytes ---- */
static const u8 *pc, *pc0, *pce;                /* where we read, where it began, where there are no more */
static u64 ctag;
static u8 *chost, tail[32];
static void no_more(void)                       /* the rest is in a page that is not there, or there are more than 15 */
{
    if (pce - pc0 >= 15)
    {
        gp(0);
    }
    walk4((rip | 0xfff) + 1, US, 0, 1);
    gp(0);
}
static void code(void)
{
    u32 off = (u32)rip & 0xfff, n, p, i;
    if (ctag != TAG(rip))
    {
        p = walk4(rip, US, 0, 1) & 0xfffff000UL;
        chost = p < ramsize - 4096 && !(vplanar && (p & 0xffff0000UL) == 0xa0000UL) ? ram + p : NULL;
        ctag = TAG(rip);
    }
    if (!chost)
    {
        gp(0);
    }
    if (off <= 0xff1)
    {
        pc = pc0 = chost + off;
        pce = pc + 15;
        return;
    }
    n = 0x1000 - off;
    memcpy(tail, chost + off, n);
    quiet = 1;
    p = walk4((rip | 0xfff) + 1, US, 0, 1);
    quiet = 0;
    if (p != 0xffffffffUL && p < ramsize - 4096)
    {
        for (i = n; i < 15; i++)
        {
            tail[i] = ram[(p & 0xfffff000UL) + i - n];
        }
        n = 15;
    }
    pc = pc0 = tail;
    pce = tail + n;
}
static inline u32 g8(void)
{
    if (pc >= pce)
    {
        no_more();
    }
    return *pc++;
}
static inline u32 g16(void)
{
    u16 v;
    if (pc + 2 > pce)
    {
        no_more();
    }
    memcpy(&v, pc, 2);
    pc += 2;
    return v;
}
static inline u32 g32(void)
{
    u32 v;
    if (pc + 4 > pce)
    {
        no_more();
    }
    memcpy(&v, pc, 4);
    pc += 4;
    return v;
}
#define NEXT() (rip + (u64)(pc - pc0))

/* ---- operands: z is 0 for a byte to 3 for 8 of them ---- */
static int rexw, rexr, rexx, rexb, rexed, a32;
static u64 ea, ea0;                             /* the address, and without its segment: for LEA */
static const u64 mq[4] = { 0xff, 0xffff, 0xffffffffULL, ~0ULL };
static inline u64 gr(int i, int z)
{
    return z == 3 ? q[i] : z ? q[i] & mq[z] : !rexed && i >= 4 && i < 8 ? q[i - 4] >> 8 & 255 : q[i] & 255;
}
static inline void sr(int i, u64 v, int z)
{
    switch (z)
    {
    case 3:
        q[i] = v;
        return;
    case 2:
        q[i] = (u32)v;
        return;
    case 1:
        q[i] = (q[i] & ~0xffffULL) | (v & 0xffff);
        return;
    }
    if (!rexed && i >= 4 && i < 8)
    {
        q[i - 4] = (q[i - 4] & ~0xff00ULL) | (v & 255) << 8;
    }
    else
    {
        q[i] = (q[i] & ~0xffULL) | (v & 255);
    }
}
static void mrm(int imm)                        /* imm: how many bytes of a number follow */
{
    int b = (int)g8();
    u64 o;
    m_mod = b >> 6;
    m_reg = (b >> 3 & 7) | rexr;
    m_rm = b & 7;
    if (m_mod == 3)
    {
        m_rm |= rexb;
        return;
    }
    if (m_rm == 4)
    {
        int i = (int)g8(), x = (i >> 3 & 7) | rexx, y = i & 7;
        o = y == 5 && !m_mod ? (u64)(s64)(s32)g32() : q[y | rexb];
        if (x != 4)
        {
            o += q[x] << (i >> 6);
        }
    }
    else if (m_rm == 5 && !m_mod)
    {
        o = (u64)(s64)(s32)g32();
        o += NEXT() + (u64)imm;
    }
    else
    {
        o = q[m_rm | rexb];
    }
    if (m_mod == 1)
    {
        o += (u64)(s64)(s8)g8();
    }
    else if (m_mod == 2)
    {
        o += (u64)(s64)(s32)g32();
    }
    ea0 = ea = a32 ? (u32)o : o;
    if (ovr >= 4)
    {
        ea += ovr == 4 ? fsq : gsq;
    }
}
static u64 lkq;
static inline u64 ge64(int z)
{
    if (m_mod == 3)
    {
        return gr(m_rm, z);
    }
    return lkq = rdq(ea, z);
}
static void swap(u64 a, u64 was, u64 v, int z)  /* LOCK: if it is as it was. Else the instruction is done again */
{
    u8 *h = (a & 0xfff) + (1U << z) > 0x1000 || a & ((1U << z) - 1) ? NULL : page_of(a, 1);
    int ok;
    if (!h)
    {
        wrq(a, v, z);
        return;
    }
    if (z == 3)
    {
        ok = __atomic_compare_exchange_n((u64 *)(void *)h, &was, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    }
    else
    {
        ok = core_cas(h, (u32)was, (u32)v, z);
    }
    if (!ok)
    {
        xn = -1;
        BACK();
    }
}
static inline void pe64(u64 v, int z)
{
    if (m_mod == 3)
    {
        sr(m_rm, v, z);
    }
    else if (lk)
    {
        swap(ea, lkq, v, z);
    }
    else
    {
        wrq(ea, v, z);
    }
}
static inline u64 imm64(int z)                  /* continued with its sign */
{
    return z > 1 ? (u64)(s64)(s32)g32() : z ? (u64)(s64)(short)g16() : (u64)(s64)(s8)g8();
}
#define IMM(z) ((z) > 1 ? 4 : (z) ? 2 : 1)

/* ---- arithmetic ---- */
static inline u32 szp64(u64 r, int z)
{
    u32 f = __builtin_parity((unsigned)(r & 255)) ? 0 : P;
    if (!(r & mq[z]))
    {
        f |= Z;
    }
    if (r >> ((8 << z) - 1) & 1)
    {
        f |= S;
    }
    return f;
}
static u64 alu64(int op, u64 a, u64 b, int z)
{
    int top = (8 << z) - 1;
    u64 r, c;
    u32 f;
    switch (op)
    {
    case 0:
    case 2:
        r = a + b + (op == 2 ? c3.fl & 1 : 0);
        c = (a & b) | ((a | b) & ~r);
        f = (u32)(c >> top & 1) | (((a ^ r) & (b ^ r)) >> top & 1 ? O : 0) | (u32)((a ^ b ^ r) & A);
        break;
    case 3:
    case 5:
    case 7:
        r = a - b - (op == 3 ? c3.fl & 1 : 0);
        c = (~a & b) | ((~a | b) & r);
        f = (u32)(c >> top & 1) | (((a ^ b) & (a ^ r)) >> top & 1 ? O : 0) | (u32)((a ^ b ^ r) & A);
        break;
    default:
        r = op == 1 ? a | b : op == 4 ? a & b : a ^ b;
        f = 0;
        break;
    }
    c3.fl = (c3.fl & ~(u32)(C | P | A | Z | S | O)) | f | szp64(r, z);
    return r & mq[z];
}
static u64 inc64(u64 a, int down, int z)        /* the carry stays */
{
    u32 c = c3.fl & C;
    a = alu64(down ? 5 : 0, a, 1, z);
    c3.fl = (c3.fl & ~(u32)C) | c;
    return a;
}
static u64 shift64(int op, u64 v, int n, int z)
{
    u32 c = c3.fl & C, o;
    u64 r = v;
    if (z < 3)
    {
        return shift386(op, (u32)v, n & 31, z);
    }
    n &= 63;
    if (!n)
    {
        return v;
    }
    switch (op)
    {
    case 0:
        r = v << n | v >> (64 - n);
        c = r & 1;
        o = (u32)(r >> 63) ^ c;
        break;
    case 1:
        r = v >> n | v << (64 - n);
        c = r >> 63;
        o = (u32)(r >> 63 ^ r >> 62) & 1;
        break;
    case 2:
        while (n--)
        {
            u64 t = r >> 63;
            r = r << 1 | c;
            c = (u32)t;
        }
        o = (u32)(r >> 63) ^ c;
        break;
    case 3:
        while (n--)
        {
            u64 t = r & 1;
            r = r >> 1 | (u64)c << 63;
            c = (u32)t;
        }
        o = (u32)(r >> 63 ^ r >> 62) & 1;
        break;
    case 5:
        c = v >> (n - 1) & 1;
        r = v >> n;
        o = (u32)(v >> 63);
        break;
    case 7:
        c = (u32)((s64)v >> (n - 1) & 1);
        r = (u64)((s64)v >> n);
        o = 0;
        break;
    default:
        c = v >> (64 - n) & 1;
        r = v << n;
        o = (u32)(r >> 63) ^ c;
        break;
    }
    c3.fl = (c3.fl & ~(u32)(C | O)) | c | (o ? O : 0);
    if (op > 3)
    {
        c3.fl = (c3.fl & ~(u32)(S | Z | P | A)) | szp64(r, 3);
    }
    return r;
}
static u64 shd64(int right, u64 v, u64 w, int n, int z)
{
    u64 r;
    u32 c;
    if (z < 3)
    {
        return shd386(right, (u32)v, (u32)w, n & 31, z);
    }
    n &= 63;
    if (!n)
    {
        return v;
    }
    r = right ? v >> n | w << (64 - n) : v << n | w >> (64 - n);
    c = right ? v >> (n - 1) & 1 : v >> (64 - n) & 1;
    c3.fl = (c3.fl & ~(u32)(C | O | S | Z | P | A)) | c | ((v ^ r) >> 63 ? O : 0) | szp64(r, 3);
    return r;
}
static void group3(int z)                       /* TEST NOT NEG MUL IMUL DIV IDIV */
{
    u64 v;
    int k = pc < pce ? *pc >> 3 & 7 : 2;
    mrm(k < 2 ? IMM(z) : 0);
    if (m_mod != 3 && k > 3)
    {
        lk = 0;
    }
    v = ge64(z);
    switch (k)
    {
    case 0:
    case 1:
        alu64(4, v, imm64(z), z);
        return;
    case 2:
        pe64(~v, z);
        return;
    case 3:
        pe64(alu64(5, 0, v, z), z);
        return;
    case 4:
        if (z == 3)
        {
            unsigned __int128 r = (unsigned __int128)q[0] * v;
            q[0] = (u64)r;
            q[2] = (u64)(r >> 64);
            fl(C | O, q[2] ? C | O : 0);
        }
        else
        {
            u64 r = gr(0, z) * v;
            if (z)
            {
                sr(0, r, z);
                sr(2, r >> (8 << z), z);
            }
            else
            {
                sr(0, r, 1);
            }
            fl(C | O, r >> (8 << z) ? C | O : 0);
        }
        return;
    case 5:
        if (z == 3)
        {
            __int128 r = (__int128)(s64)q[0] * (s64)v;
            q[0] = (u64)r;
            q[2] = (u64)(r >> 64);
            fl(C | O, r != (s64)r ? C | O : 0);
        }
        else
        {
            int s = 64 - (8 << z);
            s64 r = ((s64)(q[0] << s) >> s) * ((s64)(v << s) >> s);
            if (z)
            {
                sr(0, (u64)r, z);
                sr(2, (u64)r >> (8 << z), z);
            }
            else
            {
                sr(0, (u64)r, 1);
            }
            fl(C | O, r != (s64)((u64)r << s) >> s ? C | O : 0);
        }
        return;
    case 6:
        if (!v)
        {
            exc(0, 0);
        }
        if (z == 3)
        {
            unsigned __int128 n = (unsigned __int128)q[2] << 64 | q[0];
            if (q[2] >= v)
            {
                exc(0, 0);
            }
            q[0] = (u64)(n / v);
            q[2] = (u64)(n % v);
        }
        else
        {
            u64 n = z ? gr(2, z) << (8 << z) | gr(0, z) : gr(0, 1), r = n % v;
            n /= v;
            if (n > mq[z])
            {
                exc(0, 0);
            }
            if (z)
            {
                sr(0, n, z);
                sr(2, r, z);
            }
            else
            {
                sr(0, n | r << 8, 1);
            }
        }
        return;
    }
    if (!v)
    {
        exc(0, 0);
    }
    if (z == 3)
    {
        __int128 n = (__int128)((unsigned __int128)q[2] << 64 | q[0]), r;
        if (n == (__int128)((unsigned __int128)1 << 127) && (s64)v == -1)
        {
            exc(0, 0);
        }
        r = n % (s64)v;
        n /= (s64)v;
        if (n != (s64)n)
        {
            exc(0, 0);
        }
        q[0] = (u64)n;
        q[2] = (u64)r;
    }
    else
    {
        int s = 64 - (8 << z);
        s64 d = (s64)(v << s) >> s, n = z == 2 ? (s64)(q[2] << 32 | (u32)q[0]) : z ? (s64)(s32)((u32)q[2] << 16 | (u16)q[0]) : (s64)(short)q[0], r;
        if (d == -1 && n == (s64)(1ULL << 63))
        {
            exc(0, 0);
        }
        r = n % d;
        n /= d;
        if (n != (s64)((u64)n << s) >> s)
        {
            exc(0, 0);
        }
        if (z)
        {
            sr(0, (u64)n, z);
            sr(2, (u64)r, z);
        }
        else
        {
            sr(0, ((u64)n & 255) | ((u64)r & 255) << 8, 1);
        }
    }
}

/* ---- between 64 bits and the others ---- */
static void to_low(void)
{
    int i;
    for (i = 0; i < 8; i++)
    {
        c3.r[i] = (u32)q[i];
    }
    c3.ip = (u32)rip;
    l64 = 0;
}
static void to_high(void)
{
    int i;
    for (i = 0; i < 8; i++)
    {
        q[i] = c3.r[i];
    }
    rip = c3.ip;
    l64 = 1;
}
static void flat(int s, int sel, int acc, int big)      /* what SYSCALL and SYSRET put into CS and SS */
{
    c3.s[s] = (u16)sel;
    c3.b[s] = 0;
    sg[s].lim = 0xffffffffUL;
    sg[s].acc = (u8)acc;
    sg[s].g = 0xc0;
    if (s == 1)
    {
        c3.big = (u16)big;
    }
    else
    {
        c3.sbig = 1;
    }
}
static void push64(u64 v)
{
    wrq(q[4] - 8, v, 3);
    q[4] -= 8;
}

/* ---- interrupts ---- */
static void intr64(int n, int soft, int haserr, u32 e)
{
    DESC d;
    u32 at = idtb + (u32)n * 16, g0, g1, g2, x = ext, fl0 = c3.fl;
    int sel, t, pl, ist, was = cpl, i;
    u64 off, sp, old = l64 ? q[4] : c3.r[4], from = l64 ? rip : c3.ip, f[6];
    if ((u32)n * 16 + 15 > idtl)
    {
        gp((u32)n * 8 + 2 + x);
    }
    g0 = srd(at, 2);
    g1 = srd(at + 4, 2);
    g2 = srd(at + 8, 2);
    t = (int)(g1 >> 8 & 31);
    if (t != 14 && t != 15)
    {
        gp((u32)n * 8 + 2 + x);
    }
    if (soft && (int)(g1 >> 13 & 3) < cpl)
    {
        gp((u32)n * 8 + 2);
    }
    if (!(g1 & 0x8000))
    {
        exc(11, (u32)n * 8 + 2 + x);
    }
    sel = (int)(g0 >> 16);
    off = (g0 & 0xffff) | (g1 & 0xffff0000UL) | (u64)g2 << 32;
    ist = (int)(g1 & 7);
    if (!SEL(sel))
    {
        gp(x);
    }
    if (!fetch(sel, &d) || (D_ACC(d) & 0x18) != 0x18 || D_DPL(d) > cpl || !(d.hi & 0x200000UL))
    {
        gp(SEL(sel) + x);
    }
    if (!(d.hi & 0x8000))
    {
        exc(11, SEL(sel) + x);
    }
    pl = D_ACC(d) & 4 ? cpl : D_DPL(d);
    if (ist || pl < cpl)
    {
        u32 a = trb + (ist ? 0x1c + 8 * (u32)ist : 4 + 8 * (u32)pl);
        sp = srd(a, 2) | (u64)srd(a + 4, 2) << 32;
    }
    else
    {
        sp = old;
    }
    sp &= ~15ULL;
    i = 0;
    f[i++] = c3.s[2];
    f[i++] = old;
    f[i++] = fl0;
    f[i++] = c3.s[1];
    f[i++] = from;
    if (haserr)
    {
        f[i++] = e;
    }
    cpl = (u8)pl;
    for (t = 0; t < i; t++)                     /* (an exception in here finds the old ring again: deliver) */
    {
        frame_cpl = (u8)was;
        in_frame = 1;
        sp -= 8;
        wrq(sp, f[t], 3);
    }
    in_frame = 0;
    if (!l64)
    {
        to_high();
    }
    if (pl < was)
    {
        nullseg(2, pl);
    }
    q[4] = sp;
    rip = off;
    if (!(g1 & 0x100))
    {
        c3.fl &= ~(u32)FI;
    }
    c3.fl &= ~(FT | FNT | FRF | FVM);
    put(1, (sel & 0xfffc) | pl, &d);
}
static void iret64(int z)
{
    DESC d, s;
    u64 sp = q[4], nip, nfl, nsp;
    int cs, ss, pl, n = 1 << z, l, a, was = cpl;
    nip = rdq(sp, z);
    cs = (int)(rdq(sp + (u64)n, z) & 0xffff);
    nfl = rdq(sp + 2 * (u64)n, z);
    nsp = rdq(sp + 3 * (u64)n, z);
    ss = (int)(rdq(sp + 4 * (u64)n, z) & 0xffff);
    if (c3.fl & FNT || !SEL(cs))
    {
        gp(0);
    }
    pl = cs & 3;
    if (!fetch(cs, &d) || (D_ACC(d) & 0x18) != 0x18 || pl < cpl || (D_ACC(d) & 4 ? D_DPL(d) > pl : D_DPL(d) != pl))
    {
        gp(SEL(cs));
    }
    if (!(d.hi & 0x8000))
    {
        exc(11, SEL(cs));
    }
    l = (int)(d.hi >> 21 & 1);
    if (!SEL(ss))
    {
        if (!l || pl == 3)
        {
            gp(0);
        }
    }
    else
    {
        if (!fetch(ss, &s) || (ss & 3) != pl || D_DPL(s) != pl || (D_ACC(s) & 0x1a) != 0x12)
        {
            gp(SEL(ss));
        }
        if (!(s.hi & 0x8000))
        {
            exc(12, SEL(ss));
        }
    }
    if (!l && (u32)nip > d_lim(&d))
    {
        gp(0);
    }
    setfl((u32)nfl, z > 1);
    a = pl > was;
    cpl = (u8)pl;
    if (SEL(ss))
    {
        put(2, ss, &s);
    }
    else
    {
        nullseg(2, ss);
    }
    put(1, cs, &d);
    q[4] = l ? nsp : (u32)nsp;
    rip = l ? nip : (u32)nip;
    if (a)
    {
        strip();
    }
}
/* far calls, jumps and returns: to another segment of the same ring, or back to an outer one */
static void far64(int sel, u64 ip, int call, int z)
{
    DESC d;
    u64 back = rip;
    int a;
    if (!SEL(sel))
    {
        gp(0);
    }
    if (!fetch(sel, &d))
    {
        gp(SEL(sel));
    }
    a = D_ACC(d);
    if ((a & 0x18) != 0x18 || (a & 4 ? D_DPL(d) > cpl : (sel & 3) > cpl || D_DPL(d) != cpl))
    {
        gp(SEL(sel));
    }
    if (!(a & 0x80))
    {
        exc(11, SEL(sel));
    }
    if (call)
    {
        u64 n = 1ULL << z;
        wrq(q[4] - 2 * n, back, z);
        wrq(q[4] - n, c3.s[1], z);
        q[4] -= 2 * n;
    }
    put(1, (sel & 0xfffc) | cpl, &d);
    rip = ip;
}
static void retf64(int z, u32 k)
{
    DESC d, s;
    u64 sp = q[4], n = 1ULL << z, nip = rdq(sp, z), nsp;
    int cs = (int)(rdq(sp + n, z) & 0xffff), pl = cs & 3, ss = 0, was = cpl, l;
    if (!SEL(cs))
    {
        gp(0);
    }
    if (!fetch(cs, &d) || (D_ACC(d) & 0x18) != 0x18 || pl < cpl || (D_ACC(d) & 4 ? D_DPL(d) > pl : D_DPL(d) != pl))
    {
        gp(SEL(cs));
    }
    l = (int)(d.hi >> 21 & 1);
    if (pl == cpl)
    {
        q[4] = sp + 2 * n + k;
        put(1, cs, &d);
        rip = nip;
        return;
    }
    nsp = rdq(sp + 2 * n + k, z);
    ss = (int)(rdq(sp + 3 * n + k, z) & 0xffff);
    if (SEL(ss) ? !fetch(ss, &s) || (ss & 3) != pl || D_DPL(s) != pl || (D_ACC(s) & 0x1a) != 0x12 : !l || pl == 3)
    {
        gp(SEL(ss));
    }
    cpl = (u8)pl;
    if (SEL(ss))
    {
        put(2, ss, &s);
    }
    else
    {
        nullseg(2, ss);
    }
    put(1, cs, &d);
    q[4] = nsp + k;
    rip = nip;
    if (pl > was)
    {
        strip();
    }
}

/* ---- what a system asks for and sets ---- */
static u64 tsc(void)
{
    static u64 t;
    static u32 last;
    static int k;
    u32 n = hw_now();
    t += (u32)(n - last);
    last = n;
    return t * 1000 + (u64)(++k & 511);
}
static void cpuid(void)
{
    u32 n = l64 ? (u32)q[0] : EAX, r[4] = { 0, 0, 0, 0 };
    static const char brand[49] = "Doze: a PC processor with 64 bits, in software  ";
    switch (n)
    {
    case 0:
        r[0] = 1;
        memcpy(&r[1], "Doze", 4);
        memcpy(&r[3], "Doze", 4);
        memcpy(&r[2], "Doze", 4);
        break;
    case 1:
        r[0] = 0x600;
        r[1] = (u32)core_me << 24 | (u32)cores_n << 16 | 8 << 8;
        r[3] = 1 | 1 << 4 | 1 << 5 | 1 << 6 | 1 << 8 | (cores_n > 1) << 9 | 1 << 13 | 1 << 15 | 1 << 16 | 1 << 19 | 1 << 24 | 1 << 25 | 1 << 26 | (cores_n > 1) << 28;
        break;
    case 0x80000000UL:
        r[0] = 0x80000008UL;
        break;
    case 0x80000001UL:
        r[2] = 1;
        r[3] = 1 << 11 | 1 << 20 | 1 << 26 | 1 << 29;
        break;
    case 0x80000002UL:
    case 0x80000003UL:
    case 0x80000004UL:
        memcpy(r, brand + 16 * (n - 0x80000002UL), 16);
        break;
    case 0x80000008UL:
        r[0] = 32 | 48 << 8;
        break;
    }
    if (l64)
    {
        q[0] = r[0];
        q[3] = r[1];
        q[1] = r[2];
        q[2] = r[3];
    }
    else
    {
        EAX = r[0];
        EBX = r[1];
        ECX = r[2];
        EDX = r[3];
    }
}
static void msr(u32 n, u64 *v, int wr)
{
    u64 *p = NULL, t;
    static u64 misc;
    switch (n)
    {
    case 0x10:
        t = tsc();
        p = &t;
        break;
    case 0x1b:
        t = APIC | 0x800 | (core_me ? 0 : 0x100);
        p = &t;
        break;
    case 0x277:
        p = &pat;
        break;
    case 0x1a0:
        p = &misc;
        break;
    case 0xc0000080UL:
        if (wr)
        {
            if (*v & ~0xd01ULL || (PG && ((*v ^ efer) & 0x100)))
            {
                gp(0);
            }
            efer = (*v & 0x901) | (efer & 0x400);
            tlb_flush();
            return;
        }
        p = &efer;
        break;
    case 0xc0000081UL:
        p = &star;
        break;
    case 0xc0000082UL:
        p = &lstar;
        break;
    case 0xc0000083UL:
        p = &misc;
        break;
    case 0xc0000084UL:
        p = &sfmask;
        break;
    case 0xc0000100UL:
        p = &fsq;
        break;
    case 0xc0000101UL:
        p = &gsq;
        break;
    case 0xc0000102UL:
        p = &kgsq;
        break;
    default:
        gp(0);
    }
    if (!wr)
    {
        *v = *p;
        return;
    }
    *p = *v;
    if (n == 0xc0000100UL || n == 0xc0000101UL)
    {
        c3.b[n - 0xc0000100UL + 4] = (u32)*v;
    }
}
static void set_cr0(u32 v)
{
    if (v >> 31 && !(v & 1))
    {
        gp(0);
    }
    if (v >> 31 && !PG && efer & 0x100)         /* long mode begins, or the order was wrong */
    {
        if (!(cr4 & 32))
        {
            gp(0);
        }
        lma = 1;
        efer |= 0x400;
    }
    else if (!(v >> 31) && lma)
    {
        if (l64)
        {
            gp(0);
        }
        lma = 0;
        efer &= ~0x400ULL;
    }
    cr0 = (v & 0xe005002fUL) | 16;
    tlb_flush();
    if (!PE)
    {
        cpl = 0;
    }
}
static void set_cr4(u64 v)
{
    if (v & ~0x7f7ULL || (lma && !(v & 32)))
    {
        gp(0);
    }
    cr4 = (u32)v;
    tlb_flush();
}
/* 0F ... that a 486 has not, for code with 32 bits. 0: not one of these */
static int rep386;                              /* F2 or F3 before it */
static int sse32(int o, int rep);
static int newer(int o, int z)
{
    u64 v;
    if (sse32(o, rep386))
    {
        return 1;
    }
    switch (o)
    {
    case 0xa2:
        cpuid();
        return 1;
    case 0x31:
        v = tsc();
        EAX = (u32)v;
        EDX = (u32)(v >> 32);
        return 1;
    case 0x30:
        ring0();
        v = (u64)EDX << 32 | EAX;
        msr(ECX, &v, 1);
        return 1;
    case 0x32:
        ring0();
        msr(ECX, &v, 0);
        EAX = (u32)v;
        EDX = (u32)(v >> 32);
        return 1;
    case 0x1f:
        modrm();
        return 1;
    case 0x0b:
        ud();
        return 1;
    case 0xc7:
        modrm();
        if (m_reg != 1 || m_mod == 3)
        {
            return 0;
        }
        {
            u32 lo = rs(m_seg, m_off, 2), hi = rs(m_seg, m_off + 4, 2), at = ck(m_seg, m_off, 8, 1);
            u64 was = (u64)hi << 32 | lo, now = (u64)ECX << 32 | EBX;
            if (lo != EAX || hi != EDX)
            {
                lwr(at, lo, 2, US);
                EAX = lo;
                EDX = hi;
                c3.fl &= ~(u32)Z;
                return 1;
            }
            {
                u32 p = phys(at, US, 1);
                if (p < ramsize - 8 && !(p & 7))
                {
                    if (!__atomic_compare_exchange_n((u64 *)(void *)(ram + p), &was, now, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
                    {
                        xn = -1;
                        BACK();
                    }
                }
                else
                {
                    lwr(at, EBX, 2, US);
                    lwr(at + 4, ECX, 2, US);
                }
            }
            c3.fl |= Z;
        }
        return 1;
    }
    if (o >= 0x40 && o < 0x50)
    {
        u32 w;
        modrm();
        w = ge(z);
        if (cond386(o & 15))
        {
            setr(m_reg, w, z);
        }
        return 1;
    }
    return 0;
}

/* ---- strings ---- */
static void str64(int o, int rep, int z)
{
    u64 d = c3.fl & FD ? (u64)0 - (1ULL << z) : 1ULL << z, v, m = a32 ? 0xffffffffULL : ~0ULL, s = ovr == 4 ? fsq : ovr == 5 ? gsq : 0;
    int n = 0, k = o & 0xfe;
    u64 was = rip;
#define SI (s + (q[6] & m))
#define DI (q[7] & m)
#define STEP(r) (q[r] = a32 ? (u32)(q[r] + d) : q[r] + d)
    while (!rep || q[1] & m)
    {
        if (rep && !(c3.fl & FD) && (k == 0xa4 || k == 0xaa) && (q[1] & m) >= 4)        /* to the end of a page at once */
        {
            u64 a = SI, b = DI, c = 0x1000 - (b & 0xfff), i;
            u8 *to, *from = NULL;
            if (k == 0xa4 && 0x1000 - (a & 0xfff) < c)
            {
                c = 0x1000 - (a & 0xfff);
            }
            c >>= z;
            c = (q[1] & m) < c ? q[1] & m : c;
            if (c >= 4 && (k == 0xaa || b <= a || b >= a + (c << z)))
            {
                from = k == 0xa4 ? page_of(a, 0) : NULL;
                to = page_of(b, 1);
                if (to && (from || k == 0xaa))
                {
                    ORDER();
                    if (from)
                    {
                        memmove(to, from, c << z);
                        q[6] = a32 ? (u32)(q[6] + (c << z)) : q[6] + (c << z);
                    }
                    else if (!z || !q[0])
                    {
                        memset(to, (int)(q[0] & 255), c << z);
                    }
                    else
                    {
                        for (i = 0; i < c; i++)
                        {
                            memcpy(to + (i << z), &q[0], 1U << z);
                        }
                    }
                    q[7] = a32 ? (u32)(q[7] + (c << z)) : q[7] + (c << z);
                    q[1] = a32 ? (u32)(q[1] - c) : q[1] - c;
                    if (++n >= 4 && q[1] & m)
                    {
                        rip = sv_rip;           /* an interrupt may come in between */
                        return;
                    }
                    continue;
                }
            }
        }
        switch (k)
        {
        case 0xa4:
            wrq(DI, rdq(SI, z), z);
            STEP(6);
            STEP(7);
            break;
        case 0xa6:
            v = rdq(SI, z);
            alu64(7, v, rdq(DI, z), z);
            STEP(6);
            STEP(7);
            break;
        case 0xaa:
            wrq(DI, q[0], z);
            STEP(7);
            break;
        case 0xac:
            sr(0, rdq(SI, z), z);
            STEP(6);
            break;
        case 0xae:
            v = rdq(DI, z);
            alu64(7, gr(0, z), v, z);
            STEP(7);
            break;
        case 0x6c:
            iock((int)(q[2] & 0xffff), 1 << z);
            page_of(DI, 1);
            wrq(DI, sys_in((int)(q[2] & 0xffff), z), z);
            STEP(7);
            break;
        case 0x6e:
            iock((int)(q[2] & 0xffff), 1 << z);
            sys_out((int)(q[2] & 0xffff), (u32)rdq(SI, z), z);
            STEP(6);
            break;
        }
        if (!rep)
        {
            return;
        }
        q[1] = a32 ? (u32)(q[1] - 1) : q[1] - 1;
        sv.fl = c3.fl;
        if ((k == 0xa6 || k == 0xae) && !(c3.fl & Z) == (rep == 0xf3))
        {
            break;
        }
        if (++n >= 64 && q[1] & m)
        {
            rip = sv_rip;
            return;
        }
    }
    rip = was;
}

/* ---- the 387: fpu.c wants its operand in the PC's memory, and there is a page behind it ---- */
static int fpu64(int o)
{
    static const u8 len[8][8] = { { 4, 4, 4, 4, 4, 4, 4, 4 }, { 4, 0, 4, 4, 28, 2, 28, 2 }, { 4, 4, 4, 4, 4, 4, 4, 4 }, { 4, 4, 4, 4, 0, 10, 0, 10 }, { 8, 8, 8, 8, 8, 8, 8, 8 }, { 8, 8, 8, 8, 108, 0, 108, 2 }, { 2, 2, 2, 2, 2, 2, 2, 2 }, { 2, 2, 2, 2, 10, 8, 10, 8 } };
    static const u8 wrs[8] = { 0, 0xcc, 0, 0x8e, 0, 0xce, 0, 0xce };
    u32 n, i, buf = ramsize;
    int w, r, ok;
    if (cr0 & 12)
    {
        exc(7, 0);
    }
    mrm(0);
    r = m_reg & 7;
    fpu16 = 0;
    if (m_mod == 3)
    {
        return fpu_op(o, 3 << 6 | r << 3 | (m_rm & 7), 0);
    }
    n = len[o & 7][r];
    if (!n)
    {
        return 0;
    }
    w = wrs[o & 7] >> r & 1;
    if (w)
    {
        page_of(ea, 1);
        page_of(ea + n - 1, 1);
    }
    for (i = 0; i < n; i++)
    {
        ram[buf + i] = (u8)(w ? 0 : rdq(ea + i, 0));
    }
    ramsize += 4096;
    ok = fpu_op(o, m_mod << 6 | r << 3 | (m_rm & 7), buf);
    ramsize -= 4096;
    if (ok && w)
    {
        for (i = 0; i < n; i++)
        {
            wrq(ea + i, ram[buf + i], 0);
        }
    }
    return ok;
}
static void wrx(u64 a, u64 v, int z);
static void fxsave(int restore)
{
    u8 b[512], *s = ram + ramsize;
    int i, top;
    u32 buf = ramsize;
    memset(b, 0, sizeof b);
    if (!restore)
    {
        page_of(ea, 1);
        page_of(ea + 511, 1);
        ramsize += 4096;
        fpu_op(0xdd, 0x30, buf);                /* FNSAVE, which empties it: it gets all back */
        fpu_op(0xdd, 0x20, buf);
        ramsize -= 4096;
        memcpy(b, s, 2);
        memcpy(b + 2, s + 4, 2);
        for (i = 0; i < 8; i++)
        {
            if (((s[8] | s[9] << 8) >> (2 * i) & 3) != 3)
            {
                b[4] |= (u8)(1 << i);
            }
            memcpy(b + 32 + 16 * i, s + 28 + 10 * i, 10);
        }
        memcpy(b + 24, &mxcsr, 4);
        b[28] = b[29] = 0xff;
        for (i = 0; i < 16; i++)
        {
            memcpy(b + 160 + 16 * i, &xmm[i], 16);
        }
        for (i = 0; i < (l64 ? 512 : 288); i += 8)
        {
            u64 v;
            memcpy(&v, b + i, 8);
            wrx(ea + (u64)i, v, 3);
        }
        return;
    }
    for (i = 0; i < 512; i += 8)
    {
        u64 v = rdq(ea + (u64)i, 3);
        memcpy(b + i, &v, 8);
    }
    memset(s, 0, 108);
    memcpy(s, b, 2);
    memcpy(s + 4, b + 2, 2);
    for (top = 0, i = 0; i < 8; i++)
    {
        if (!(b[4] >> i & 1))
        {
            top |= 3 << (2 * i);
        }
        memcpy(s + 28 + 10 * i, b + 32 + 16 * i, 10);
    }
    s[8] = (u8)top;
    s[9] = (u8)(top >> 8);
    ramsize += 4096;
    fpu_op(0xdd, 0x20, buf);
    ramsize -= 4096;
    memcpy(&mxcsr, b + 24, 4);
    for (i = 0; i < (l64 ? 16 : 8); i++)
    {
        memcpy(&xmm[i], b + 160 + 16 * i, 16);
    }
}

/* ---- SSE2: what compilers use for fractions, and some for pictures ---- */
static double dnan(double a, double b, double r)        /* which of two NaNs it is: another processor may choose differently */
{
    u64 v;
    double x = a != a ? a : b != b ? b : 0;
    if (r == r)
    {
        return r;
    }
    if (a != a || b != b)
    {
        memcpy(&v, &x, 8);
        v |= 1ULL << 51;
    }
    else
    {
        v = 0xfff8000000000000ULL;
    }
    memcpy(&r, &v, 8);
    return r;
}
static float fnan_(float a, float b, float r)
{
    u32 v;
    float x = a != a ? a : b != b ? b : 0;
    if (r == r)
    {
        return r;
    }
    if (a != a || b != b)
    {
        memcpy(&v, &x, 4);
        v |= 1UL << 22;
    }
    else
    {
        v = 0xffc00000UL;
    }
    memcpy(&r, &v, 4);
    return r;
}
static double dop(int o, double a, double b)
{
    switch (o)
    {
    case 0x51:
        return dnan(b, b, __builtin_sqrt(b));
    case 0x58:
        return dnan(a, b, a + b);
    case 0x59:
        return dnan(a, b, a * b);
    case 0x5c:
        return dnan(a, b, a - b);
    case 0x5e:
        return dnan(a, b, a / b);
    case 0x5d:
        return a < b ? a : b;
    }
    return a > b ? a : b;
}
static float fop(int o, float a, float b)
{
    switch (o)
    {
    case 0x51:
        return fnan_(b, b, __builtin_sqrtf(b));
    case 0x58:
        return fnan_(a, b, a + b);
    case 0x59:
        return fnan_(a, b, a * b);
    case 0x5c:
        return fnan_(a, b, a - b);
    case 0x5e:
        return fnan_(a, b, a / b);
    case 0x5d:
        return a < b ? a : b;
    }
    return a > b ? a : b;
}
/* The operands of SSE are the same with 64 and with 32 bits, only the way to them is another one */
static void xrm(int imm)
{
    if (l64)
    {
        mrm(imm);
        return;
    }
    modrm();
    if (m_mod != 3)
    {
        ea = ck(m_seg, m_off, 1, 0);
    }
}
static int imm8(void)
{
    return (int)(l64 ? g8() : f8());
}
static u64 xge(void)                            /* a general register, or memory */
{
    return l64 ? ge64(rexw ? 3 : 2) : m_mod == 3 ? c3.r[m_rm] : rdq(ea, 2);
}
static void xsr(u64 v)
{
    if (l64)
    {
        q[m_reg] = v;
    }
    else
    {
        c3.r[m_reg] = (u32)v;
    }
}
static void wrx(u64 a, u64 v, int z)
{
    if (l64)
    {
        wrq(a, v, z);
        return;
    }
    if (z == 3)
    {
        page_of(a + 7, 1);
        lwr((u32)a, (u32)v, 2, US);
        lwr((u32)a + 4, (u32)(v >> 32), 2, US);
        return;
    }
    lwr((u32)a, (u32)v, z, US);
}
static int compared(int how, double a, double b)
{
    int u = a != a || b != b, r = how & 3 ? (how & 3) == 1 ? a < b : (how & 3) == 2 ? a <= b : u : a == b;
    return how & 4 ? !r : r;
}
static int anywhere;                            /* MOVUPS, MOVDQU: the only ones whose address 16 need not divide */
static XMM xm(void)                             /* 16 bytes, from a register or memory */
{
    XMM v;
    if (m_mod == 3)
    {
        return xmm[m_rm];
    }
    if (ea & 15 && !anywhere)
    {
        gp(0);
    }
    v.q[0] = rdq(ea, 3);
    v.q[1] = rdq(ea + 8, 3);
    return v;
}
static u64 xlow(int z)
{
    return m_mod == 3 ? xmm[m_rm].q[0] & mq[z] : rdq(ea, z);
}
static void xput(XMM v)
{
    if (m_mod == 3)
    {
        xmm[m_rm] = v;
        return;
    }
    page_of(ea + 15, 1);
    wrx(ea, v.q[0], 3);
    wrx(ea + 8, v.q[1], 3);
}
static u8 sat8(u16 w)
{
    return (short)w < 0 ? 0 : w > 255 ? 255 : (u8)w;
}
static int sse64(int o, int rep)                /* 0: not one of these. The prefix says what of: none, 66, F3, F2 */
{
    int pre = rep ? rep : (l64 ? os == 1 : os != c3.big) ? 0x66 : 0, i, z;
    XMM a, b;
    double d;
    float f;
    u64 v;
    anywhere = (o == 0x10 && !rep) || (o == 0x6f && rep == 0xf3) || (o == 0x5a && !pre);          /* (and CVTPS2PD takes only 8 bytes) */
    if (o == 0xc3 || o == 0xe7 || o == 0x2b)
    {
        xrm(0);
        if (m_mod == 3)
        {
            return 0;
        }
        if (o == 0xc3)
        {
            wrx(ea, (l64 ? gr(m_reg, rexw ? 3 : 2) : c3.r[m_reg]), rexw ? 3 : 2);
            return 1;
        }
        xput(xmm[m_reg]);
        return 1;
    }
    switch (o)
    {
    case 0x10:
    case 0x11:
        xrm(0);
        if (!rep)
        {
            if (o == 0x10)
            {
                a = xm();
                xmm[m_reg] = a;
            }
            else
            {
                xput(xmm[m_reg]);
            }
            return 1;
        }
        z = rep == 0xf2 ? 3 : 2;
        if (o == 0x11 && m_mod != 3)
        {
            wrx(ea, xmm[m_reg].q[0], z);
            return 1;
        }
        {
            XMM *to = &xmm[o == 0x10 ? m_reg : m_rm];
            v = o == 0x10 ? xlow(z) : xmm[m_reg].q[0];
            if (m_mod != 3)
            {
                to->q[0] = v;
                to->q[1] = 0;
            }
            else if (z == 3)
            {
                to->q[0] = v;
            }
            else
            {
                to->l[0] = (u32)v;
            }
        }
        return 1;
    case 0x12:
    case 0x13:
    case 0x16:
    case 0x17:
        xrm(0);
        if (rep)
        {
            return 0;
        }
        if (o & 1)
        {
            wrx(ea, xmm[m_reg].q[o == 0x17], 3);
        }
        else if (m_mod == 3)
        {
            xmm[m_reg].q[o == 0x16] = xmm[m_rm].q[o == 0x12];
        }
        else
        {
            xmm[m_reg].q[o == 0x16] = rdq(ea, 3);
        }
        return 1;
    case 0x14:
    case 0x15:
        xrm(0);
        a = xmm[m_reg];
        b = xm();
        if (pre == 0x66)
        {
            a.q[0] = a.q[o & 1];
            a.q[1] = b.q[o & 1];
        }
        else
        {
            XMM c = a;
            i = o & 1 ? 2 : 0;
            a.l[0] = c.l[i];
            a.l[1] = b.l[i];
            a.l[2] = c.l[i + 1];
            a.l[3] = b.l[i + 1];
        }
        xmm[m_reg] = a;
        return 1;
    case 0x28:
    case 0x29:
    case 0x6f:
    case 0x7f:
        if ((o == 0x6f || o == 0x7f) && !pre)
        {
            return 0;                           /* MMX */
        }
        xrm(0);
        if (m_mod != 3 && ea & 15 && rep != 0xf3)
        {
            gp(0);
        }
        if (o == 0x28 || o == 0x6f)
        {
            a = xm();
            xmm[m_reg] = a;
        }
        else
        {
            xput(xmm[m_reg]);
        }
        return 1;
    case 0x2a:
        if (!rep)
        {
            return 0;
        }
        xrm(0);
        v = xge();
        if (rep == 0xf2)
        {
            xmm[m_reg].d[0] = rexw ? (double)(s64)v : (double)(s32)v;
        }
        else
        {
            xmm[m_reg].f[0] = rexw ? (float)(s64)v : (float)(s32)v;
        }
        return 1;
    case 0x2c:
    case 0x2d:
        if (!rep)
        {
            return 0;
        }
        xrm(0);
        v = xlow(rep == 0xf2 ? 3 : 2);
        memcpy(&d, &v, 8);
        memcpy(&f, &v, 4);
        if (rep == 0xf3)
        {
            d = f;
        }
        if (o == 0x2d)
        {
            d = __builtin_rint(d);
        }
        if (rexw)
        {
            xsr(d >= -9223372036854775808.0 && d < 9223372036854775808.0 ? (u64)(s64)d : 1ULL << 63);
        }
        else
        {
            xsr(d > -2147483649.0 && d < 2147483648.0 ? (u32)(s32)d : 0x80000000UL);
        }
        return 1;
    case 0x2e:
    case 0x2f:
        xrm(0);
        {
            double x, y;
            if (pre == 0x66)
            {
                v = xlow(3);
                memcpy(&y, &v, 8);
                x = xmm[m_reg].d[0];
            }
            else
            {
                v = xlow(2);
                memcpy(&f, &v, 4);
                y = f;
                x = xmm[m_reg].f[0];
            }
            fl(C | P | A | Z | S | O, x != x || y != y ? C | P | Z : x < y ? C : x == y ? Z : 0);
        }
        return 1;
    case 0x5a:
        xrm(0);
        if (rep == 0xf2)
        {
            v = xlow(3);
            memcpy(&d, &v, 8);
            f = (float)d;
            if (d != d)
            {
                u32 w = (u32)(v >> 32 & 0x80000000UL) | 0x7fc00000UL | (u32)(v >> 29 & 0x3fffff);
                memcpy(&f, &w, 4);
            }
            xmm[m_reg].f[0] = f;
        }
        else if (rep == 0xf3)
        {
            u32 w = (u32)xlow(2);
            memcpy(&f, &w, 4);
            v = (u64)(w & 0x80000000UL) << 32 | 0x7ff8000000000000ULL | (u64)(w & 0x3fffff) << 29;
            d = f;
            if (f != f)
            {
                memcpy(&d, &v, 8);
            }
            xmm[m_reg].d[0] = d;
        }
        else
        {
            b = xm();
            a = b;
            if (pre)
            {
                a.f[0] = (float)b.d[0];
                a.f[1] = (float)b.d[1];
                a.q[1] = 0;
            }
            else
            {
                a.d[0] = b.f[0];
                a.d[1] = b.f[1];
            }
            xmm[m_reg] = a;
        }
        return 1;
    case 0x51:
    case 0x58:
    case 0x59:
    case 0x5c:
    case 0x5d:
    case 0x5e:
    case 0x5f:
        xrm(0);
        if (rep == 0xf2)
        {
            v = xlow(3);
            memcpy(&d, &v, 8);
            xmm[m_reg].d[0] = dop(o, xmm[m_reg].d[0], d);
            return 1;
        }
        if (rep == 0xf3)
        {
            v = xlow(2);
            memcpy(&f, &v, 4);
            xmm[m_reg].f[0] = fop(o, xmm[m_reg].f[0], f);
            return 1;
        }
        b = xm();
        for (i = 0; i < (pre ? 2 : 4); i++)
        {
            if (pre)
            {
                xmm[m_reg].d[i] = dop(o, xmm[m_reg].d[i], b.d[i]);
            }
            else
            {
                xmm[m_reg].f[i] = fop(o, xmm[m_reg].f[i], b.f[i]);
            }
        }
        return 1;
    case 0x50:
        xrm(0);
        if (rep || m_mod != 3)
        {
            return 0;
        }
        for (v = 0, i = 0; i < (pre ? 2 : 4); i++)
        {
            v |= (pre ? xmm[m_rm].q[i] >> 63 : (u64)(xmm[m_rm].l[i] >> 31)) << i;
        }
        xsr(v);
        return 1;
    case 0x5b:
    case 0xe6:
        if (rep == 0xf2 || (o == 0xe6 && !pre))
        {
            return 0;
        }
        xrm(0);
        if (o == 0xe6)
        {
            if (rep != 0xf3)                    /* CVTTPD2DQ */
            {
                b = xm();
                a.q[1] = 0;
                for (i = 0; i < 2; i++)
                {
                    a.l[i] = b.d[i] > -2147483649.0 && b.d[i] < 2147483648.0 ? (u32)(s32)b.d[i] : 0x80000000UL;
                }
                xmm[m_reg] = a;
                return 1;
            }
            v = xlow(3);
            xmm[m_reg].d[0] = (s32)(u32)v;
            xmm[m_reg].d[1] = (s32)(u32)(v >> 32);
            return 1;
        }
        b = xm();
        for (i = 0; i < 4; i++)
        {
            if (!pre)
            {
                xmm[m_reg].f[i] = (float)(s32)b.l[i];
                continue;
            }
            d = pre == 0x66 ? __builtin_rint(b.f[i]) : b.f[i];
            xmm[m_reg].l[i] = d >= -2147483648.0 && d < 2147483648.0 ? (u32)(s32)d : 0x80000000UL;
        }
        return 1;
    case 0xc2:
        xrm(1);
        if (rep)
        {
            b.q[0] = xlow(rep == 0xf2 ? 3 : 2);
        }
        else
        {
            b = xm();
        }
        z = imm8() & 7;
        for (i = 0; i < (rep ? 1 : pre ? 2 : 4); i++)
        {
            if (pre == 0x66 || pre == 0xf2)
            {
                xmm[m_reg].q[i] = compared(z, xmm[m_reg].d[i], b.d[i]) ? ~0ULL : 0;
            }
            else
            {
                xmm[m_reg].l[i] = compared(z, xmm[m_reg].f[i], b.f[i]) ? 0xffffffffUL : 0;
            }
        }
        return 1;
    case 0xc6:
        xrm(1);
        b = xm();
        z = imm8();
        a = xmm[m_reg];
        if (pre == 0x66)
        {
            xmm[m_reg].q[0] = a.q[z & 1];
            xmm[m_reg].q[1] = b.q[z >> 1 & 1];
        }
        else
        {
            for (i = 0; i < 4; i++)
            {
                xmm[m_reg].l[i] = (i < 2 ? a : b).l[z >> (2 * i) & 3];
            }
        }
        return 1;
    case 0xc4:
    case 0xc5:
        if (pre != 0x66)
        {
            return 0;
        }
        xrm(1);
        if (o == 0xc5)
        {
            if (m_mod != 3)
            {
                return 0;
            }
            xsr(xmm[m_rm].w[imm8() & 7]);
            return 1;
        }
        v = m_mod != 3 ? rdq(ea, 1) : l64 ? q[m_rm] : c3.r[m_rm];
        xmm[m_reg].w[imm8() & 7] = (u16)v;
        return 1;
    case 0xd1:
    case 0xd2:
    case 0xd3:
    case 0xe1:
    case 0xe2:
    case 0xf1:
    case 0xf2:
    case 0xf3:                                  /* shifted by what a register says */
        if (pre != 0x66)
        {
            return 0;
        }
        xrm(0);
        b = xm();
        a = xmm[m_reg];
        z = b.q[0] > 64 ? 64 : (int)b.q[0];
        for (i = 0; i < 8 >> ((o & 3) - 1); i++)
        {
            switch (o)
            {
            case 0xd1:
                a.w[i] = (u16)(z > 15 ? 0 : a.w[i] >> z);
                break;
            case 0xd2:
                a.l[i] = z > 31 ? 0 : a.l[i] >> z;
                break;
            case 0xd3:
                a.q[i] = z > 63 ? 0 : a.q[i] >> z;
                break;
            case 0xe1:
                a.w[i] = (u16)((short)a.w[i] >> (z > 15 ? 15 : z));
                break;
            case 0xe2:
                a.l[i] = (u32)((s32)a.l[i] >> (z > 31 ? 31 : z));
                break;
            case 0xf1:
                a.w[i] = (u16)(z > 15 ? 0 : a.w[i] << z);
                break;
            case 0xf2:
                a.l[i] = z > 31 ? 0 : a.l[i] << z;
                break;
            case 0xf3:
                a.q[i] = z > 63 ? 0 : a.q[i] << z;
                break;
            }
        }
        xmm[m_reg] = a;
        return 1;
    case 0x6e:
        if (pre != 0x66)
        {
            return 0;
        }
        xrm(0);
        v = xge();
        xmm[m_reg].q[0] = v;
        xmm[m_reg].q[1] = 0;
        return 1;
    case 0x7e:
        xrm(0);
        if (pre == 0xf3)
        {
            v = xlow(3);
            xmm[m_reg].q[0] = v;
            xmm[m_reg].q[1] = 0;
            return 1;
        }
        if (pre != 0x66)
        {
            return 0;
        }
        v = xmm[m_reg].q[0];
        if (l64)
        {
            lk = 0;
            pe64(v, rexw ? 3 : 2);
        }
        else if (m_mod == 3)
        {
            c3.r[m_rm] = (u32)v;
        }
        else
        {
            wrx(ea, (u32)v, 2);
        }
        return 1;
    case 0xd6:
        xrm(0);
        if (m_mod == 3)
        {
            xmm[m_rm].q[0] = xmm[m_reg].q[0];
            xmm[m_rm].q[1] = 0;
        }
        else
        {
            wrx(ea, xmm[m_reg].q[0], 3);
        }
        return 1;
    case 0x70:
        if (!pre)
        {
            return 0;
        }
        xrm(1);
        b = xm();
        a = b;
        z = imm8();
        for (i = 0; i < 4; i++)
        {
            if (pre == 0x66)
            {
                a.l[i] = b.l[z >> (2 * i) & 3];
            }
            else
            {
                a.w[i + (pre == 0xf3 ? 4 : 0)] = b.w[(z >> (2 * i) & 3) + (pre == 0xf3 ? 4 : 0)];
            }
        }
        xmm[m_reg] = a;
        return 1;
    case 0x71:
    case 0x72:
    case 0x73:
        xrm(1);
        z = imm8();
        if (m_mod != 3 || pre != 0x66)
        {
            return 0;
        }
        a = xmm[m_rm];
        if (o == 0x73 && (m_reg & 3) == 3)      /* whole bytes */
        {
            b.q[0] = b.q[1] = 0;
            for (i = 0; i < 16; i++)
            {
                if (m_reg & 4 ? i >= z : i + z < 16)
                {
                    b.b[i] = a.b[m_reg & 4 ? i - z : i + z];
                }
            }
            xmm[m_rm] = b;
            return 1;
        }
        for (i = 0; i < (o == 0x71 ? 8 : o == 0x72 ? 4 : 2); i++)
        {
            if (o == 0x71)
            {
                a.w[i] = (u16)((m_reg & 7) == 2 ? z > 15 ? 0 : a.w[i] >> z : (m_reg & 7) == 4 ? (short)a.w[i] >> (z > 15 ? 15 : z) : z > 15 ? 0 : a.w[i] << z);
            }
            else if (o == 0x72)
            {
                a.l[i] = (m_reg & 7) == 2 ? z > 31 ? 0 : a.l[i] >> z : (m_reg & 7) == 4 ? (u32)((s32)a.l[i] >> (z > 31 ? 31 : z)) : z > 31 ? 0 : a.l[i] << z;
            }
            else
            {
                a.q[i] = z > 63 ? 0 : (m_reg & 7) == 2 ? a.q[i] >> z : a.q[i] << z;
            }
        }
        xmm[m_rm] = a;
        return 1;
    }
    if (o >= 0x54 && o <= 0x57 && !rep)
    {
        o = o == 0x54 ? 0xdb : o == 0x55 ? 0xdf : o == 0x56 ? 0xeb : 0xef;
    }
    else if (pre != 0x66)
    {
        return 0;
    }
    if (!strchr("\xea\xee\xe9\xed\xf4\xf6\x60\x61\x62\x63\x64\x65\x66\x67\x68\x69\x6a\x6b\x6c\x6d\x74\x75\x76\xd4\xd5\xdb\xdf\xe4\xe5\xeb\xef\xf8\xf9\xfa\xfb\xfc\xfd\xfe\xf5\xe0\xe3\xd7\xdc\xd8\xde\xda", o))
    {
        return 0;
    }
    xrm(0);
    b = xm();
    if (o == 0xd7)
    {
        for (v = 0, i = 0; i < 16; i++)
        {
            v |= (u64)(b.b[i] >> 7) << i;
        }
        xsr(v);
        return 1;
    }
    a = xmm[m_reg];
    {
        XMM c = a;
        switch (o)
        {
        case 0xdb:
            a.q[0] &= b.q[0];
            a.q[1] &= b.q[1];
            break;
        case 0xdf:
            a.q[0] = ~a.q[0] & b.q[0];
            a.q[1] = ~a.q[1] & b.q[1];
            break;
        case 0xeb:
            a.q[0] |= b.q[0];
            a.q[1] |= b.q[1];
            break;
        case 0xef:
            a.q[0] ^= b.q[0];
            a.q[1] ^= b.q[1];
            break;
        case 0xd4:
        case 0xfb:
            a.q[0] += o == 0xd4 ? b.q[0] : (u64)0 - b.q[0];
            a.q[1] += o == 0xd4 ? b.q[1] : (u64)0 - b.q[1];
            break;
        case 0x6c:
        case 0x6d:
            a.q[0] = c.q[o & 1];
            a.q[1] = b.q[o & 1];
            break;
        case 0xf4:
            a.q[0] = (u64)c.l[0] * b.l[0];
            a.q[1] = (u64)c.l[2] * b.l[2];
            break;
        case 0xf6:
            a.q[0] = a.q[1] = 0;
            for (i = 0; i < 16; i++)
            {
                a.q[i >> 3] += (u64)(c.b[i] > b.b[i] ? c.b[i] - b.b[i] : b.b[i] - c.b[i]);
            }
            break;
        case 0xf5:
            for (i = 0; i < 4; i++)
            {
                a.l[i] = (u32)((s32)(short)c.w[2 * i] * (short)b.w[2 * i]) + (u32)((s32)(short)c.w[2 * i + 1] * (short)b.w[2 * i + 1]);
            }
            break;
        default:
            for (i = 0; i < 16; i++)            /* by bytes */
            {
                int e = (o == 0x60 ? 0 : 8) + i / 2;
                switch (o)
                {
                case 0x60:
                case 0x68:
                    a.b[i] = i & 1 ? b.b[e] : c.b[e];
                    break;
                case 0x67:
                    a.b[i] = sat8(i < 8 ? c.w[i] : b.w[i - 8]);
                    break;
                case 0x63:
                    e = (short)(i < 8 ? c.w[i] : b.w[i - 8]);
                    a.b[i] = (u8)(e < -128 ? -128 : e > 127 ? 127 : e);
                    break;
                case 0x64:
                    a.b[i] = (s8)c.b[i] > (s8)b.b[i] ? 255 : 0;
                    break;
                case 0x74:
                    a.b[i] = c.b[i] == b.b[i] ? 255 : 0;
                    break;
                case 0xfc:
                    a.b[i] = (u8)(c.b[i] + b.b[i]);
                    break;
                case 0xf8:
                    a.b[i] = (u8)(c.b[i] - b.b[i]);
                    break;
                case 0xdc:
                    e = c.b[i] + b.b[i];
                    a.b[i] = (u8)(e > 255 ? 255 : e);
                    break;
                case 0xd8:
                    e = c.b[i] - b.b[i];
                    a.b[i] = (u8)(e < 0 ? 0 : e);
                    break;
                case 0xde:
                    a.b[i] = c.b[i] > b.b[i] ? c.b[i] : b.b[i];
                    break;
                case 0xda:
                    a.b[i] = c.b[i] < b.b[i] ? c.b[i] : b.b[i];
                    break;
                case 0xe0:
                    a.b[i] = (u8)((c.b[i] + b.b[i] + 1) >> 1);
                    break;
                }
            }
            for (i = 0; i < 8; i++)
            {
                int e = (o == 0x61 ? 0 : 4) + i / 2;
                switch (o)
                {
                case 0x61:
                case 0x69:
                    a.w[i] = i & 1 ? b.w[e] : c.w[e];
                    break;
                case 0x6b:
                    e = (s32)(i < 4 ? c.l[i] : b.l[i - 4]);
                    a.w[i] = (u16)(e < -32768 ? -32768 : e > 32767 ? 32767 : e);
                    break;
                case 0x65:
                    a.w[i] = (short)c.w[i] > (short)b.w[i] ? 0xffff : 0;
                    break;
                case 0x75:
                    a.w[i] = c.w[i] == b.w[i] ? 0xffff : 0;
                    break;
                case 0xfd:
                    a.w[i] = (u16)(c.w[i] + b.w[i]);
                    break;
                case 0xe9:
                case 0xed:
                    e = o == 0xed ? (short)c.w[i] + (short)b.w[i] : (short)c.w[i] - (short)b.w[i];
                    a.w[i] = (u16)(e < -32768 ? -32768 : e > 32767 ? 32767 : e);
                    break;
                case 0xea:
                    a.w[i] = (short)c.w[i] < (short)b.w[i] ? c.w[i] : b.w[i];
                    break;
                case 0xee:
                    a.w[i] = (short)c.w[i] > (short)b.w[i] ? c.w[i] : b.w[i];
                    break;
                case 0xf9:
                    a.w[i] = (u16)(c.w[i] - b.w[i]);
                    break;
                case 0xd5:
                    a.w[i] = (u16)((u32)c.w[i] * b.w[i]);
                    break;
                case 0xe4:
                    a.w[i] = (u16)((u32)c.w[i] * b.w[i] >> 16);
                    break;
                case 0xe5:
                    a.w[i] = (u16)((u32)((s32)(short)c.w[i] * (short)b.w[i]) >> 16);
                    break;
                case 0xe3:
                    a.w[i] = (u16)(((u32)c.w[i] + b.w[i] + 1) >> 1);
                    break;
                }
            }
            for (i = 0; i < 4; i++)
            {
                int e = (o == 0x62 ? 0 : 2) + i / 2;
                switch (o)
                {
                case 0x62:
                case 0x6a:
                    a.l[i] = i & 1 ? b.l[e] : c.l[e];
                    break;
                case 0x66:
                    a.l[i] = (s32)c.l[i] > (s32)b.l[i] ? 0xffffffffUL : 0;
                    break;
                case 0x76:
                    a.l[i] = c.l[i] == b.l[i] ? 0xffffffffUL : 0;
                    break;
                case 0xfe:
                    a.l[i] = c.l[i] + b.l[i];
                    break;
                case 0xfa:
                    a.l[i] = c.l[i] - b.l[i];
                    break;
                }
            }
            break;
        }
    }
    xmm[m_reg] = a;
    return 1;
}

/* ---- 0F ... ---- */
/* SSE for code with 32 bits. 0: not one of these */
static int sse32(int o, int rep)
{
    if (o == 0xae)
    {
        int b = (int)f8();
        if (b >= 0xe8)
        {
            core_fence();
            return 1;
        }
        c3.ip--;
        xrm(0);
        if (m_mod == 3 || m_reg > 3)
        {
            return m_reg == 7;
        }
        if (m_reg > 1 && !(cr4 & 0x200))
        {
            return 0;
        }
        if (m_reg == 2)
        {
            mxcsr = (u32)rdq(ea, 2);
        }
        else if (m_reg == 3)
        {
            wrx(ea, mxcsr, 2);
        }
        else
        {
            if (ea & 15)
            {
                gp(0);
            }
            if (cr0 & 12)
            {
                exc(7, 0);
            }
            fxsave(m_reg);
        }
        return 1;
    }
    if (!((o >= 0x10 && o < 0x18) || (o >= 0x28 && o < 0x30) || (o >= 0x50 && o < 0x80) || (o >= 0xc2 && o < 0xc7) || o >= 0xd0) || !(cr4 & 0x200) || cr0 & 4)
    {
        return 0;
    }
    if (cr0 & 8)
    {
        exc(7, 0);
    }
    rexw = rexr = rexx = rexb = rexed = 0;
    return sse64(o, rep);
}
static void two64(int rep, int z)
{
    int o = (int)g8(), n, r;
    u64 v, t, a;
    DESC d;
    if (o >= 0x80 && o < 0x90)
    {
        v = (u64)(s64)(s32)g32();
        rip = NEXT();
        if (cond386(o & 15))
        {
            rip += v;
        }
        return;
    }
    if (o >= 0x40 && o < 0x50)
    {
        mrm(0);
        v = ge64(z);
        sr(m_reg, cond386(o & 15) ? v : gr(m_reg, z), z);
        goto done;
    }
    if (o >= 0x90 && o < 0xa0)
    {
        mrm(0);
        lk = 0;
        pe64((u64)cond386(o & 15), 0);
        goto done;
    }
    if (o >= 0xc8 && o < 0xd0)
    {
        n = (o & 7) | rexb;
        q[n] = z == 3 ? __builtin_bswap64(q[n]) : __builtin_bswap32((u32)q[n]);
        goto done;
    }
    if (o >= 0x18 && o < 0x20)                  /* hints */
    {
        mrm(0);
        goto done;
    }
    if (!(cr4 & 0x200) || cr0 & 4)              /* no SSE: the system has not switched it on */
    {
        if (o && strchr("\x10\x11\x28\x29\x2a\x2c\x2d\x2e\x2f\x51\x54\x57\x58\x59\x5a\x5c\x5d\x5e\x5f\x6e\x6f\x7e\x7f\xd6\xef", o))
        {
            ud();
        }
    }
    else
    {
        if (cr0 & 8)
        {
            if (o && strchr("\x10\x11\x28\x29\x2a\x2c\x2d\x2e\x2f\x51\x54\x57\x58\x59\x5a\x5c\x5d\x5e\x5f\x6e\x6f\x7e\x7f\xd6\xef", o))
            {
                exc(7, 0);
            }
        }
        if ((o >= 0x10 && o < 0x18) || (o >= 0x28 && o < 0x30) || (o >= 0x50 && o < 0x80) || (o >= 0xc2 && o < 0xc7) || o >= 0xd0)
        {
            if (sse64(o, rep))
            {
                goto done;
            }
            ud();
        }
    }
    switch (o)
    {
    case 0x05:                                  /* SYSCALL */
        if (!(efer & 1))
        {
            ud();
        }
        rip = NEXT();
        q[1] = rip;
        q[11] = c3.fl & ~FRF;
        rip = lstar;
        c3.fl = (c3.fl & ~(u32)sfmask & ~FRF) | 2;
        cpl = 0;
        flat(1, (int)(star >> 32 & 0xfffc), 0x9b, 0);
        flat(2, (int)(star >> 32 & 0xfffc) + 8, 0x93, 1);
        cs64 = 1;
        return;
    case 0x07:                                  /* SYSRET */
        if (!(efer & 1))
        {
            ud();
        }
        ring0();
        c3.fl = ((u32)q[11] & 0x3c7fd7UL) | 2;
        cpl = 3;
        flat(1, (int)((star >> 48) + (rexw ? 16 : 0)) | 3, 0xfb, !rexw);
        flat(2, (int)((star >> 48) + 8) | 3, 0xf3, 1);
        rip = rexw ? q[1] : (u32)q[1];
        cs64 = (u8)(rexw != 0);
        return;
    case 0xa2:
        cpuid();
        goto done;
    case 0x31:
        v = tsc();
        q[0] = (u32)v;
        q[2] = v >> 32;
        goto done;
    case 0x30:
        ring0();
        v = q[2] << 32 | (u32)q[0];
        msr((u32)q[1], &v, 1);
        goto done;
    case 0x32:
        ring0();
        msr((u32)q[1], &v, 0);
        q[0] = (u32)v;
        q[2] = v >> 32;
        goto done;
    case 0x0b:
        ud();
        return;
    case 0x0d:
        mrm(0);
        goto done;
    case 0x06:
        ring0();
        cr0 &= ~8UL;
        goto done;
    case 0x08:
    case 0x09:
        ring0();
        goto done;
    case 0x00:
        mrm(0);
        switch (m_reg & 7)
        {
        case 0:
        case 1:
            lk = 0;
            pe64(m_reg & 7 ? trs : ldts, m_mod == 3 ? z : 1);
            goto done;
        case 2:
            ring0();
            ldt_load((int)ge64(1), 13);
            goto done;
        case 3:
            ring0();
            n = (int)ge64(1);
            if (!SEL(n))
            {
                gp(0);
            }
            if (n & 4 || !fetch(n, &d) || (D_ACC(d) & 31) != 9)
            {
                gp(SEL(n));
            }
            if (!(d.hi & 0x8000))
            {
                exc(11, SEL(n));
            }
            swr(d.at + 5, (d.hi >> 8 & 255) | 2, 0);
            trs = (u16)n;
            trb = D_BASE(d);
            trl = d_lim(&d);
            trt = 11;
            goto done;
        case 4:
        case 5:
            n = (int)ge64(1);
            if (!vsel(n, &d))
            {
                zf(0);
                goto done;
            }
            r = D_ACC(d);
            zf(r & 16 && ((m_reg & 7) == 4 ? (r & 10) != 8 : (r & 10) == 2));
            goto done;
        }
        break;
    case 0x01:
        if (pc < pce && *pc == 0xf8)            /* SWAPGS */
        {
            pc++;
            ring0();
            v = gsq;
            gsq = kgsq;
            kgsq = v;
            goto done;
        }
        mrm(0);
        switch (m_reg & 7)
        {
        case 0:
        case 1:
            if (m_mod == 3)
            {
                break;
            }
            wrq(ea, m_reg & 1 ? idtl : gdtl, 1);
            wrq(ea + 2, m_reg & 1 ? idtb : gdtb, 3);
            goto done;
        case 2:
        case 3:
            if (m_mod == 3)
            {
                break;
            }
            ring0();
            t = rdq(ea, 1);
            v = rdq(ea + 2, 3);
            if (m_reg & 1)
            {
                idtl = (u16)t;
                idtb = (u32)v;
            }
            else
            {
                gdtl = (u16)t;
                gdtb = (u32)v;
            }
            goto done;
        case 4:
            lk = 0;
            pe64(cr0, m_mod == 3 ? z : 1);
            goto done;
        case 6:
            ring0();
            v = ge64(1);
            cr0 = (cr0 & ~14UL) | ((u32)v & 14) | 1;
            goto done;
        case 7:
            if (m_mod == 3)
            {
                break;
            }
            ring0();
            tlb_flush();
            goto done;
        }
        break;
    case 0x20:
        mrm(0);
        ring0();
        switch (m_reg)
        {
        case 0:
            v = cr0;
            break;
        case 2:
            v = cr2q;
            break;
        case 3:
            v = cr3;
            break;
        case 4:
            v = cr4;
            break;
        case 8:
            v = IN_APIC(APIC) ? apic_rd(APIC + 0x80) >> 4 : 0;
            break;
        default:
            ud();
            v = 0;
        }
        q[m_rm] = v;
        goto done;
    case 0x22:
        mrm(0);
        ring0();
        v = q[m_rm];
        switch (m_reg)
        {
        case 0:
            set_cr0((u32)v);
            goto done;
        case 2:
            cr2q = v;
            cr2 = (u32)v;
            goto done;
        case 3:
            cr3 = (u32)v;
            tlb_flush();
            goto done;
        case 4:
            set_cr4(v);
            goto done;
        case 8:
            if (IN_APIC(APIC))
            {
                apic_wr(APIC + 0x80, (u32)(v & 15) << 4);
            }
            goto done;
        }
        break;
    case 0x21:
        mrm(0);
        ring0();
        q[m_rm] = dr[m_reg & 7];
        goto done;
    case 0x23:
        mrm(0);
        ring0();
        dr[m_reg & 7] = (u32)q[m_rm];
        goto done;
    case 0xa0:
    case 0xa8:
        push64(c3.s[o == 0xa0 ? 4 : 5]);
        goto done;
    case 0xa1:
    case 0xa9:
        v = rdq(q[4], 3);
        load(o == 0xa1 ? 4 : 5, (int)(v & 0xffff));
        q[4] += 8;
        goto base;
    case 0xa4:
    case 0xac:
        mrm(1);
        v = ge64(z);
        n = (int)g8();
        lk = 0;
        pe64(shd64(o == 0xac, v, gr(m_reg, z), n, z), z);
        goto done;
    case 0xa5:
    case 0xad:
        mrm(0);
        v = ge64(z);
        lk = 0;
        pe64(shd64(o == 0xad, v, gr(m_reg, z), (int)(q[1] & 63), z), z);
        goto done;
    case 0xa3:
    case 0xab:
    case 0xb3:
    case 0xbb:
    case 0xba:
        mrm(o == 0xba);
        if (o == 0xba)
        {
            if ((m_reg & 7) < 4)
            {
                break;
            }
            t = g8();
            r = m_reg & 3;
        }
        else
        {
            r = o >> 3 & 3;
            t = gr(m_reg, z);
            if (m_mod != 3)
            {
                s64 k = z == 3 ? (s64)t : z == 2 ? (s64)(s32)t : (s64)(short)t;
                ea += (u64)((k >> (z + 3)) * (1 << z));
            }
        }
        v = ge64(z);
        t &= (8U << z) - 1;
        if (r)
        {
            a = 1ULL << t;
            pe64(r == 1 ? v | a : r == 2 ? v & ~a : v ^ a, z);
        }
        fl(C, (u32)(v >> t & 1));
        goto done;
    case 0xae:
        if (pc < pce && *pc >= 0xe8)            /* fences */
        {
            pc++;
            core_fence();
            goto done;
        }
        mrm(0);
        if (m_mod == 3 || (m_reg & 7) > 3)
        {
            if ((m_reg & 7) == 7)
            {
                goto done;                      /* CLFLUSH */
            }
            break;
        }
        switch (m_reg & 7)
        {
        case 0:
        case 1:
            if (ea & 15)
            {
                gp(0);
            }
            if (cr0 & 12)
            {
                exc(7, 0);
            }
            fxsave(m_reg & 1);
            break;
        case 2:
            mxcsr = (u32)rdq(ea, 2);
            break;
        case 3:
            wrq(ea, mxcsr, 2);
            break;
        }
        goto done;
    case 0xaf:
        mrm(0);
        v = ge64(z);
        t = gr(m_reg, z);
        if (z == 3)
        {
            __int128 w = (__int128)(s64)v * (s64)t;
            q[m_reg] = (u64)w;
            fl(C | O, w != (s64)w ? C | O : 0);
        }
        else
        {
            n = 64 - (8 << z);
            a = (u64)(((s64)(v << n) >> n) * ((s64)(t << n) >> n));
            sr(m_reg, a, z);
            fl(C | O, (s64)a != (s64)(a << n) >> n ? C | O : 0);
        }
        goto done;
    case 0xb0:
    case 0xb1:
        mrm(0);
        z = o == 0xb0 ? 0 : z;
        v = ge64(z);
        alu64(7, gr(0, z), v, z);
        if (c3.fl & Z)
        {
            pe64(gr(m_reg, z), z);
        }
        else
        {
            if (m_mod != 3)
            {
                page_of(ea, 1);
            }
            sr(0, v, z);
        }
        goto done;
    case 0xb2:
    case 0xb4:
    case 0xb5:
        mrm(0);
        if (m_mod == 3)
        {
            break;
        }
        v = rdq(ea, z);
        load(o & 7, (int)(rdq(ea + (1U << z), 1)));
        sr(m_reg, v, z);
        goto base;
    case 0xb6:
    case 0xb7:
        mrm(0);
        sr(m_reg, ge64(o & 1), z);
        goto done;
    case 0xbe:
        mrm(0);
        sr(m_reg, (u64)(s64)(s8)ge64(0), z);
        goto done;
    case 0xbf:
        mrm(0);
        sr(m_reg, (u64)(s64)(short)ge64(1), z);
        goto done;
    case 0xbc:
    case 0xbd:
        mrm(0);
        v = ge64(z);
        zf(!v);
        if (v)
        {
            sr(m_reg, (u64)(o == 0xbc ? __builtin_ctzll(v) : 63 - __builtin_clzll(v)), z);
        }
        goto done;
    case 0xc0:
    case 0xc1:
        mrm(0);
        z = o == 0xc0 ? 0 : z;
        v = ge64(z);
        t = gr(m_reg, z);
        a = alu64(0, v, t, z);
        if (m_mod == 3)
        {
            sr(m_reg, v, z);
            sr(m_rm, a, z);
        }
        else
        {
            pe64(a, z);
            sr(m_reg, v, z);
        }
        goto done;
    case 0xc7:
        mrm(0);
        if ((m_reg & 7) != 1 || m_mod == 3)
        {
            break;
        }
        if (rexw)                               /* CMPXCHG16B */
        {
            unsigned __int128 was, now = (unsigned __int128)q[1] << 64 | q[3];
            u8 *h;
            if (ea & 15)
            {
                gp(0);
            }
            v = rdq(ea, 3);
            t = rdq(ea + 8, 3);
            h = page_of(ea, 1);
            if (v != q[0] || t != q[2])
            {
                q[0] = v;
                q[2] = t;
                zf(0);
                goto done;
            }
            was = (unsigned __int128)t << 64 | v;
            if (!h)
            {
                gp(0);
            }
            (void)was;
            memcpy(h, &now, 16);                /* (it is not promised, and nobody uses it here) */
            zf(1);
            goto done;
        }
        v = rdq(ea, 3);
        page_of(ea, 1);
        if (v != (q[2] << 32 | (u32)q[0]))
        {
            q[0] = (u32)v;
            q[2] = v >> 32;
            zf(0);
            goto done;
        }
        swap(ea, v, q[1] << 32 | (u32)q[3], 3);
        zf(1);
        goto done;
    }
    ud();
base:                                           /* FS or GS may have a new beginning */
    fsq = (o == 0xa1 || o == 0xb4) ? c3.b[4] : fsq;
    gsq = (o == 0xa9 || o == 0xb5) ? c3.b[5] : gsq;
done:
    rip = NEXT();
}

/* ---- one instruction ---- */
static void step64(void)
{
    int o, rep = 0, w, z, n, lock = 0;
    u64 v, t;
    code();
    ovr = -1;
    lk = 0;
    os = 2;
    a32 = rexw = rexr = rexx = rexb = rexed = 0;
    for (;;)
    {
        o = (int)g8();
        if (o >= 0x40 && o < 0x50)              /* REX, right before the code */
        {
            rexed = 1;
            rexw = o & 8;
            rexr = (o & 4) << 1;
            rexx = (o & 2) << 2;
            rexb = (o & 1) << 3;
            o = (int)g8();
            break;
        }
        switch (o)
        {
        case 0x26:
        case 0x2e:
        case 0x36:
        case 0x3e:
            continue;
        case 0x64:
            ovr = 4;
            continue;
        case 0x65:
            ovr = 5;
            continue;
        case 0x66:
            os = 1;
            continue;
        case 0x67:
            a32 = 1;
            continue;
        case 0xf2:
        case 0xf3:
            rep = o;
            continue;
        case 0xf0:
            lock = 1;
            continue;
        }
        break;
    }
    lk = (u8)(lock && cores_on);
    w = o & 1;
    z = rexw ? 3 : os;
    n = (o & 7) | rexb;
    if (o == 0x0f)
    {
        two64(rep, z);
        return;
    }
    if (o < 0x40 && (o & 7) < 6)
    {
        int op = o >> 3 & 7;
        z = w ? z : 0;
        switch (o & 7)
        {
        case 0:
        case 1:
            mrm(0);
            v = ge64(z);
            v = alu64(op, v, gr(m_reg, z), z);
            if (op != 7)
            {
                pe64(v, z);
            }
            break;
        case 2:
        case 3:
            mrm(0);
            v = ge64(z);
            v = alu64(op, gr(m_reg, z), v, z);
            if (op != 7)
            {
                sr(m_reg, v, z);
            }
            break;
        default:
            v = imm64(z);
            v = alu64(op, gr(0, z), v, z);
            if (op != 7)
            {
                sr(0, v, z);
            }
            break;
        }
        rip = NEXT();
        return;
    }
    switch (o)
    {
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
        if (os == 1)
        {
            wrq(q[4] - 2, q[n], 1);
            q[4] -= 2;
        }
        else
        {
            push64(q[n]);
        }
        break;
    case 0x58: case 0x59: case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x5e: case 0x5f:
        z = os == 1 ? 1 : 3;
        v = rdq(q[4], z);
        q[4] += 1U << z;
        sr(n, v, z);
        break;
    case 0x63:
        mrm(0);
        v = ge64(2);
        sr(m_reg, rexw ? (u64)(s64)(s32)v : v, z);
        break;
    case 0x68:
        v = os == 1 ? g16() : (u64)(s64)(s32)g32();
        goto pushed;
    case 0x6a:
        v = (u64)(s64)(s8)g8();
pushed:
        if (os == 1)
        {
            wrq(q[4] - 2, v, 1);
            q[4] -= 2;
        }
        else
        {
            push64(v);
        }
        break;
    case 0x69:
    case 0x6b:
        mrm(o == 0x6b ? 1 : IMM(z));
        v = ge64(z);
        t = o == 0x6b ? (u64)(s64)(s8)g8() : imm64(z);
        if (z == 3)
        {
            __int128 r = (__int128)(s64)v * (s64)t;
            q[m_reg] = (u64)r;
            fl(C | O, r != (s64)r ? C | O : 0);
        }
        else
        {
            s64 r;
            n = 64 - (8 << z);
            r = ((s64)(v << n) >> n) * ((s64)(t << n) >> n);
            sr(m_reg, (u64)r, z);
            fl(C | O, r != (s64)((u64)r << n) >> n ? C | O : 0);
        }
        break;
    case 0x6c: case 0x6d: case 0x6e: case 0x6f:
        rip = NEXT();
        str64(o, rep, w ? z == 3 ? 2 : z : 0);
        return;
    case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf:
        rip = NEXT();
        str64(o, rep, w ? z : 0);
        return;
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7a: case 0x7b: case 0x7c: case 0x7d: case 0x7e: case 0x7f:
        v = (u64)(s64)(s8)g8();
        rip = NEXT();
        if (cond386(o & 15))
        {
            rip += v;
        }
        return;
    case 0x80:
    case 0x81:
    case 0x83:
        z = w ? z : 0;
        mrm(o == 0x81 ? IMM(z) : 1);
        v = ge64(z);
        t = o == 0x81 ? imm64(z) : (u64)(s64)(s8)g8();
        v = alu64(m_reg & 7, v, t, z);
        if ((m_reg & 7) != 7)
        {
            pe64(v, z);
        }
        break;
    case 0x84:
    case 0x85:
        z = w ? z : 0;
        mrm(0);
        alu64(4, ge64(z), gr(m_reg, z), z);
        break;
    case 0x86:
    case 0x87:
        z = w ? z : 0;
        mrm(0);
        lk = cores_on;
        v = ge64(z);
        t = gr(m_reg, z);
        if (m_mod == 3)
        {
            sr(m_rm, t, z);
            sr(m_reg, v, z);
        }
        else
        {
            pe64(t, z);
            sr(m_reg, v, z);
        }
        break;
    case 0x88:
    case 0x89:
        z = w ? z : 0;
        mrm(0);
        if (m_mod == 3)
        {
            sr(m_rm, gr(m_reg, z), z);
        }
        else
        {
            wrq(ea, gr(m_reg, z), z);
        }
        break;
    case 0x8a:
    case 0x8b:
        z = w ? z : 0;
        mrm(0);
        sr(m_reg, ge64(z), z);
        break;
    case 0x8c:
        mrm(0);
        n = m_reg & 7;
        if (n > 5)
        {
            ud();
        }
        lk = 0;
        pe64(c3.s[n], m_mod == 3 ? z : 1);
        break;
    case 0x8e:
        mrm(0);
        n = m_reg & 7;
        if (n > 5 || n == 1)
        {
            ud();
        }
        t = ge64(1);
        if (n == 2 && !SEL(t) && cpl != 3)
        {
            nullseg(2, (int)t);
        }
        else
        {
            load(n, (int)t);
        }
        if (n == 4)
        {
            fsq = c3.b[4];
        }
        else if (n == 5)
        {
            gsq = c3.b[5];
        }
        hold = (u8)(n == 2);
        break;
    case 0x8d:
        mrm(0);
        if (m_mod == 3)
        {
            ud();
        }
        sr(m_reg, ea0, z);
        break;
    case 0x8f:
        z = os == 1 ? 1 : 3;
        v = rdq(q[4], z);
        q[4] += 1U << z;                        /* (an address with RSP counts from here) */
        mrm(0);
        t = q[4];
        q[4] = sv_rsp;
        if (m_mod == 3)
        {
            q[4] = t;
            sr(m_rm, v, z);
        }
        else
        {
            wrq(ea, v, z);
            q[4] = t;
        }
        break;
    case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
        if (!n)
        {
            break;
        }
        v = gr(0, z);
        rexed = 1;
        sr(0, gr(n, z), z);
        sr(n, v, z);
        break;
    case 0x98:
        if (z == 3)
        {
            q[0] = (u64)(s64)(s32)q[0];
        }
        else if (z == 2)
        {
            q[0] = (u32)(s32)(short)q[0];
        }
        else
        {
            sr(0, (u64)(s64)(s8)q[0], 1);
        }
        break;
    case 0x99:
        sr(2, gr(0, z) >> ((8 << z) - 1) & 1 ? ~0ULL : 0, z);
        break;
    case 0x9b:
        if ((cr0 & 10) == 10)
        {
            exc(7, 0);
        }
        break;
    case 0x9c:
        push64((c3.fl & 0x247fd5UL) | 2);
        break;
    case 0x9d:
        v = rdq(q[4], 3);
        q[4] += 8;
        setfl((u32)v, 1);
        break;
    case 0x9e:
        fl(0xd5, (u32)(q[0] >> 8));
        break;
    case 0x9f:
        q[0] = (q[0] & ~0xff00ULL) | ((c3.fl & 0xd5) | 2) << 8;
        break;
    case 0xa0: case 0xa1: case 0xa2: case 0xa3:
        v = g32();
        if (!a32)
        {
            v |= (u64)g32() << 32;
        }
        v += ovr == 4 ? fsq : ovr == 5 ? gsq : 0;
        z = w ? z : 0;
        if (o < 0xa2)
        {
            sr(0, rdq(v, z), z);
        }
        else
        {
            wrq(v, q[0], z);
        }
        break;
    case 0xa8:
    case 0xa9:
        z = w ? z : 0;
        v = imm64(z);
        alu64(4, gr(0, z), v, z);
        break;
    case 0xb0: case 0xb1: case 0xb2: case 0xb3: case 0xb4: case 0xb5: case 0xb6: case 0xb7:
        sr(n, g8(), 0);
        break;
    case 0xb8: case 0xb9: case 0xba: case 0xbb: case 0xbc: case 0xbd: case 0xbe: case 0xbf:
        if (z == 3)
        {
            v = g32();
            v |= (u64)g32() << 32;
            q[n] = v;
        }
        else
        {
            sr(n, z == 1 ? g16() : g32(), z);
        }
        break;
    case 0xc0:
    case 0xc1:
        z = w ? z : 0;
        mrm(1);
        v = ge64(z);
        v = shift64(m_reg & 7, v, (int)g8(), z);
        lk = 0;
        pe64(v, z);
        break;
    case 0xd0:
    case 0xd1:
    case 0xd2:
    case 0xd3:
        z = w ? z : 0;
        mrm(0);
        v = ge64(z);
        v = shift64(m_reg & 7, v, o < 0xd2 ? 1 : (int)(q[1] & 255), z);
        lk = 0;
        pe64(v, z);
        break;
    case 0xc2:
    case 0xc3:
        t = o == 0xc2 ? g16() : 0;
        rip = rdq(q[4], 3);
        q[4] += 8 + t;
        return;
    case 0xc6:
    case 0xc7:
        z = w ? z : 0;
        mrm(IMM(z));
        if (m_reg & 7)
        {
            ud();
        }
        v = imm64(z);
        lk = 0;
        pe64(v, z);
        break;
    case 0xc8:
        t = g16();
        if (g8() & 31)
        {
            ud();                               /* (nested procedures: nobody makes them any more) */
        }
        push64(q[5]);
        q[5] = q[4];
        q[4] -= t;
        break;
    case 0xc9:
        v = rdq(q[5], 3);
        q[4] = q[5] + 8;
        q[5] = v;
        break;
    case 0xca:
    case 0xcb:
        retf64(z, o == 0xca ? g16() : 0);
        return;
    case 0xcc:
        rip = NEXT();
        intr64(3, 1, 0, 0);
        return;
    case 0xcd:
        n = (int)g8();
        rip = NEXT();
#ifdef INT_HOOK
        if (int_hook(n))
        {
            return;
        }
#endif
        intr64(n, 1, 0, 0);
        return;
    case 0xcf:
        iret64(z);
        return;
    case 0xd7:
        t = q[3] + (q[0] & 255);
        t = (a32 ? (u32)t : t) + (ovr == 4 ? fsq : ovr == 5 ? gsq : 0);
        q[0] = (q[0] & ~255ULL) | rdq(t, 0);
        break;
    case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf:
        if (!fpu64(o))
        {
            ud();
        }
        break;
    case 0xe0: case 0xe1: case 0xe2: case 0xe3:
        v = (u64)(s64)(s8)g8();
        rip = NEXT();
        if (o != 0xe3)
        {
            q[1] = a32 ? (u32)(q[1] - 1) : q[1] - 1;
        }
        t = a32 ? (u32)q[1] : q[1];
        if (o == 0xe3 ? !t : t && (o == 0xe2 || !(c3.fl & Z) == (o == 0xe0)))
        {
            rip += v;
        }
        return;
    case 0xe4: case 0xe5: case 0xec: case 0xed:
        z = w ? z == 3 ? 2 : z : 0;
        n = o < 0xe8 ? (int)g8() : (int)(q[2] & 0xffff);
        v = in(n, z);
        rexed = 1;
        sr(0, v, z);
        break;
    case 0xe6: case 0xe7: case 0xee: case 0xef:
        z = w ? z == 3 ? 2 : z : 0;
        n = o < 0xe8 ? (int)g8() : (int)(q[2] & 0xffff);
        out(n, (u32)(q[0] & mq[z]), z);
        break;
    case 0xe8:
        v = (u64)(s64)(s32)g32();
        t = NEXT();
        push64(t);
        rip = t + v;
        return;
    case 0xe9:
        v = (u64)(s64)(s32)g32();
        rip = NEXT() + v;
        return;
    case 0xeb:
        v = (u64)(s64)(s8)g8();
        rip = NEXT() + v;
        return;
    case 0xf4:
        ring0();
        halted = 1;
        break;
    case 0xf5:
        c3.fl ^= C;
        break;
    case 0xf8:
        fl(C, 0);
        break;
    case 0xf9:
        fl(C, 1);
        break;
    case 0xfa:
        if (cpl > IOPL)
        {
            gp(0);
        }
        c3.fl &= ~(u32)FI;
        break;
    case 0xfb:
        if (cpl > IOPL)
        {
            gp(0);
        }
        hold = (u8)!(c3.fl & FI);
        c3.fl |= FI;
        break;
    case 0xfc:
        c3.fl &= ~(u32)FD;
        break;
    case 0xfd:
        c3.fl |= FD;
        break;
    case 0xf6:
    case 0xf7:
        group3(w ? z : 0);
        break;
    case 0xfe:
        mrm(0);
        if ((m_reg & 7) > 1)
        {
            ud();
        }
        pe64(inc64(ge64(0), m_reg & 7, 0), 0);
        break;
    case 0xff:
        mrm(0);
        switch (m_reg & 7)
        {
        case 0:
        case 1:
            pe64(inc64(ge64(z), m_reg & 1, z), z);
            break;
        case 2:
            v = ge64(3);
            push64(NEXT());
            rip = v;
            return;
        case 4:
            rip = ge64(3);
            return;
        case 6:
            v = ge64(os == 1 ? 1 : 3);
            if (os == 1)
            {
                wrq(q[4] - 2, v, 1);
                q[4] -= 2;
            }
            else
            {
                push64(v);
            }
            break;
        case 3:
        case 5:
            if (m_mod == 3)
            {
                ud();
            }
            v = rdq(ea, z);
            n = (int)rdq(ea + (1U << z), 1);
            rip = NEXT();
            far64(n, v, (m_reg & 7) == 3, z);
            return;
        default:
            ud();
        }
        break;
    default:
        ud();
    }
    rip = NEXT();
}
