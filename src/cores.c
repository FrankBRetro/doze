/* Doze: more than one processor: the local interrupt controllers, by which they call each other, and the tables that tell a system of them.
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE

   A core is the engine of sys386.c in a process of its own. Only the first one has the chips, the BIOS and the compiled code of real mode.
   The others start with INIT and a start-up interrupt, as on every PC, in real mode. */
#include "doze.h"
#include "pm.h"
#include "sys.h"
#include "cores.h"
#include <string.h>

SHARED *cores;
u8 core_me, cores_n = 1, cores_on;
static u8 nothing;
volatile u8 *core_poke = &nothing;
extern u8 *codemap;

/* ---- the local interrupt controller ---- */
static u8 isr[256], tpr;
static u32 svr = 0xff, icr_hi, icr_lo, lvt[8];
static int top(const volatile u8 *t)            /* the highest number, or -1 */
{
    int i;
    for (i = 255; i >= 0; i--)
    {
        if (t[i])
        {
            return i;
        }
    }
    return -1;
}
static void apic_reset(void)
{
    memset(isr, 0, sizeof isr);
    tpr = 0;
    svr = 0xff;
    icr_hi = icr_lo = 0;
}
int apic_int(void)
{
    int n, busy;
    if (!*core_poke)
    {
        return -1;
    }
    *core_poke = 0;
    core_fence();
    n = top(cores->irr[core_me]);
    if (n < 0)
    {
        return -1;
    }
    busy = top(isr);
    if (n >> 4 <= tpr >> 4 || (busy >= 0 && n >> 4 <= busy >> 4))
    {
        return -1;                              /* not yet: the end of the other one, or another priority, looks again */
    }
    cores->irr[core_me][n] = 0;
    isr[n] = 1;
    *core_poke = 1;                             /* there may be more */
    core_fence();
    return n;
}
static void arrive(int n, int state)            /* a PC waits some milliseconds after these, but by its own clock, and we have another one */
{
    int k;
    for (k = 0; k < 20000 && (cores->start[n] || cores->init[n] || cores->state[n] != state); k++)
    {
        core_wake(n);
        core_sleep(1);
    }
}
static void send_to(int n, u32 v)
{
    switch (v >> 8 & 7)
    {
    case 0: case 1:
        cores->irr[n][v & 255] = 1;
        core_fence();
        cores->poke[n] = 1;
        break;
    case 5:
        if (v & 0x4000 && n)                    /* not the end of the signal, which old ones want to see */
        {
            cores->start[n] = 0;
            core_fence();
            cores->init[n] = 1;
            core_fence();
            arrive(n, C_WAITS);
        }
        break;
    case 6:
        if (n && !cores->start[n] && cores->state[n] == C_WAITS)
        {
            cores_on = 1;
            cores->page[n] = (u8)v;
            core_fence();
            cores->start[n] = 1;
            core_fence();
            arrive(n, C_RUNS);
        }
        break;
    }
    core_fence();
    if (n != core_me)
    {
        core_wake(n);
    }
}
static void send(u32 v)
{
    int n, how = (int)(v >> 18 & 3), to = (int)(icr_hi >> 24);
    for (n = 0; n < cores_n; n++)
    {
        if (how == 1 ? n == core_me : how == 2 ? 1 : how == 3 ? n != core_me : v & 0x800 ? to >> n & 1 : to == n || to == 255)
        {
            send_to(n, v);
        }
    }
}
static u32 bits(const volatile u8 *t, int n)
{
    u32 v = 0;
    int i;
    for (i = 0; i < 32; i++)
    {
        v |= (u32)(t[n + i] != 0) << i;
    }
    return v;
}
u32 apic_rd(u32 a)
{
    a &= 0xff0;
    if (a >= 0x100 && a < 0x180)
    {
        return bits(isr, (int)(a - 0x100) * 2);
    }
    if (a >= 0x200 && a < 0x280)
    {
        return bits(cores->irr[core_me], (int)(a - 0x200) * 2);
    }
    switch (a)
    {
    case 0x20: return (u32)core_me << 24;
    case 0x30: return 0x40011;
    case 0x80: case 0xa0: return tpr;
    case 0xd0: return 1UL << (24 + core_me);
    case 0xe0: return 0xffffffffUL;
    case 0xf0: return svr;
    case 0x300: return icr_lo & ~0x1000UL;
    case 0x310: return icr_hi;
    }
    return a >= 0x320 && a < 0x380 ? lvt[(a - 0x320) >> 4] : 0;
}
void apic_wr(u32 a, u32 v)
{
    int i;
    a &= 0xff0;
    switch (a)
    {
    case 0x80:
        tpr = (u8)v;
        *core_poke = 1;
        return;
    case 0xb0:
        i = top(isr);
        if (i >= 0)
        {
            isr[i] = 0;
        }
        *core_poke = 1;
        return;
    case 0xf0:
        svr = v;
        return;
    case 0x300:
        icr_lo = v;
        send(v);
        return;
    case 0x310:
        icr_hi = v;
        return;
    }
    if (a >= 0x320 && a < 0x380)
    {
        lvt[(a - 0x320) >> 4] = v;
    }
}

/* ---- for the BIOS: Intel's table of processors, and ACPI's ---- */
#define MP_AT 0xf5000UL
#define ACPI_AT 0xf5400UL
static u8 *at;
static void b(u32 v, int n)
{
    while (n--)
    {
        *at++ = (u8)v;
        v >>= 8;
    }
}
static void words(const char *s, int n)
{
    while (n--)
    {
        *at++ = (u8)(*s ? *s++ : ' ');
    }
}
static void sum(u8 *from, int n, int where)     /* all bytes together make 0 */
{
    int i;
    u8 v = 0;
    for (i = 0; i < n; i++)
    {
        v += from[i];
    }
    from[where] = (u8)-v;
}
static void head(const char *name, int len, int rev)            /* of ACPI's tables */
{
    words(name, 4);
    b((u32)len, 4);
    b((u32)rev, 2);
    words("DOZE", 6);
    words("DOZE", 8);
    b(1, 4);
    words("DOZE", 4);
    b(1, 4);
}
void cores_tables(void)
{
    int i, n = 44 + 20 * cores_n + 8;
    u8 *p = ram + MP_AT;
    if (cores_n < 2)
    {
        return;
    }
    at = p;
    words("_MP_", 4);
    b(MP_AT + 16, 4);
    b(1, 1);
    b(4, 1);
    b(0, 6);
    sum(p, 16, 10);
    p += 16;
    words("PCMP", 4);
    b((u32)n, 2);
    b(4, 2);
    words("DOZE", 8);
    words("PC", 12);
    b(0, 6);
    b((u32)cores_n + 1, 2);
    b(APIC, 4);
    b(0, 4);
    for (i = 0; i < cores_n; i++)
    {
        b(0, 1);
        b((u32)i, 1);
        b(0x11, 1);
        b(i ? 1 : 3, 1);
        b(0x480, 4);
        b(1, 4);
        b(0, 8);
    }
    b(1, 2);                                    /* the bus: number 0 */
    words("ISA", 6);
    sum(p, n, 7);
    p = ram + ACPI_AT;
    at = p;
    words("RSD PTR ", 8);
    b(0, 1);
    words("DOZE", 6);
    b(0, 1);
    b(ACPI_AT + 32, 4);
    sum(p, 20, 8);
    at = p += 32;
    head("RSDT", 40, 1);
    b(ACPI_AT + 96, 4);
    sum(p, 40, 9);
    at = p += 64;
    n = 44 + 8 * cores_n;
    head("APIC", n, 1);
    b(APIC, 4);
    b(1, 4);                                    /* there are the old controllers, too */
    for (i = 0; i < cores_n; i++)
    {
        b(0, 1);
        b(8, 1);
        b((u32)i, 1);
        b((u32)i, 1);
        b(1, 4);
    }
    sum(p, n, 9);
}

/* ---- the others ---- */
void cores_stop(void)
{
    int i, k;
    if (core_me || cores_n < 2 || !cores)
    {
        return;
    }
    for (i = 1; i < cores_n; i++)
    {
        cores->start[i] = 0;
        core_fence();
        cores->init[i] = 1;
        core_fence();
        core_wake(i);
    }
    for (k = 0; k < 400; k++)
    {
        for (i = 1; i < cores_n && cores->state[i] != C_RUNS; i++)
        {
        }
        if (i == cores_n)
        {
            break;
        }
        core_sleep(5);
    }
    memset((void *)cores->irr[0], 0, 256);
    apic_reset();
    cores_on = 0;
}
int cores_busy(void)
{
    int i;
    for (i = 1; i < cores_n; i++)
    {
        if (cores->state[i] == C_RUNS && !cores->rest[i])
        {
            return 1;
        }
    }
    return 0;
}
void core_main(int me)
{
    int i, n, look = 0;
    core_me = (u8)me;
    core_poke = &cores->poke[me];
    ram = cores->ram;
    codemap = cores->map;
    ramsize = cores->ramsize;
    vesa_frame = cores->frame;
    full386 = use386 = cores_on = 1;
    hw_poke = 0;
    while (!cores->quit)
    {
        cores->state[me] = C_WAITS;
        cores->init[me] = 0;
        core_fence();
        while (!cores->start[me] && !cores->quit)
        {
            cores->init[me] = 0;                /* it has stopped already */
            core_sleep(200);
            if (core_alone())
            {
                return;
            }
        }
        if (cores->quit)
        {
            break;
        }
        cores->state[me] = C_RUNS;
        memset((void *)cores->irr[me], 0, 256);
        cores->poke[me] = cores->init[me] = 0;
        core_fence();
        cores->start[me] = 0;
        apic_reset();
        for (i = 0; i < 8; i++)
        {
            cpu.r[i] = 0;
        }
        for (i = 0; i < 4; i++)
        {
            cpu.s[i] = 0;
        }
        cpu.s[1] = (u16)(cores->page[me] << 8);
        cpu.ip = 0;
        cpu.fl = 2;
        fs16 = gs16 = 0;
        halted = 0;
        fpu_reset();
        sys_reset();
        sys_enter();
        while (!cores->init[me] && !cores->quit)
        {
            n = 4000 - sys_run(4000);
            cores->ran[me] += (u32)n;
            if (halted && !*core_poke)
            {
                core_sleep(200);
                look = 400;
            }
            if (++look > 400)                   /* not often: it is a call of the system */
            {
                look = 0;
                if (core_alone())
                {
                    return;
                }
            }
        }
    }
    cores->state[me] = C_NONE;
}
