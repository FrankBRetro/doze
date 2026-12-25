/* Doze: runs the PC for a while: compiled code, interrupts, and what the interpreter did
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "jit.h"

/* another kind of screen: memory at A0000 is planes, or is not */
static void screen(void)
{
    ctx.vlo = vplanar ? ram + 0xa0000L : 0; ctx.vhi = vplanar ? ram + 0xb0000L : 0; jit_flush();
}
/* an instruction for the interpreter. 0: the block goes on; 1: it does not; 2: the PC waits */
int one_c(long next)
{
    u16 cs = sCS, df = cpu.fl & F_D; u8 was = vplanar;
    code_hit = 0; interp(); ctx.pend = (u16)pc_ready();
    if (was != vplanar) screen();
    if (halted || quit_pc) return 2;
    if (!code_hit && cpu.ip == (u16)next && sCS == cs && (cpu.fl & F_D) == df) return 0;
    code_hit = 0; return 1;
}
/* the same for all up to the next jump */
int slow_c(void)
{
    u16 cs = sCS, ip; u8 was = vplanar; int n = 0;
    do { ip = cpu.ip; interp(); n++; } while (!halted && !quit_pc && n < 32 && (u16)(cpu.ip - ip) - 1U < 14 && sCS == cs);
    ctx.cyc -= n; ctx.pend = (u16)pc_ready(); code_hit = 0; if (was != vplanar) screen();
    return halted || quit_pc;
}
void pc_run(int n)
{
    int k;
    if ((ctx.vlo != 0) != (vplanar != 0)) screen();
    ctx.cyc = (short)n;
    while (ctx.cyc >= 0 && !quit_pc)
    {
        if (cpu.fl & F_I && (k = pc_int()) >= 0) { int_to(k); halted = 0; }
        if (halted) return;
        ctx.pend = (u16)pc_ready(); run_cpu();
    }
}
