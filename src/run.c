/* Doze: runs the PC for a while: compiled code, interrupts, and what the interpreter did
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "jit.h"
#include "pm.h"
#include "sys.h"

/* another kind of screen: memory at A0000 is planes, or is not */
static void screen(void)
{
    ctx.vlo = vplanar ? ram + 0xa0000L : 0; ctx.vhi = vplanar ? ram + 0xb0000L : 0; jit_flush();
}
/* an instruction for the interpreter. 0: the block goes on; 1: it does not; 2: the PC waits */
int one_c(long next)
{
    u16 cs = sCS, df = cpu.fl & F_D; u8 was = vplanar;
    code_hit = 0; interp(); ctx.pend = (u16)pc_ready(); if (pm) return 2;
    if (was != vplanar) screen();
    if (halted || quit_pc) return 2;
    if (!code_hit && cpu.ip == (u16)next && sCS == cs && (cpu.fl & F_D) == df) return 0;
    code_hit = 0; return 1;
}
/* the same for all up to the next jump */
int slow_c(void)
{
    u16 cs = sCS, ip; u8 was = vplanar; int n = 0;
    do { ip = cpu.ip; interp(); n++; } while (!halted && !quit_pc && !pm && n < 32 && (u16)(cpu.ip - ip) - 1U < 14 && sCS == cs);
    ctx.cyc -= n; ctx.pend = (u16)pc_ready(); code_hit = 0; if (was != vplanar) screen();
    return halted || quit_pc || pm;
}
/* ---- protected mode ---- */
u8 can386;                      /* there are buffers for jit3.c, and use386 may be set */
/* all buffers of the PC but the one for real mode's code. ext: bytes above the first megabyte for the 386, or 0. 0: there is not enough memory */
int pc_memory(void *(*want)(long n), long ext)
{
    u8 *p; ext &= ~0xffffL; if (!cpu020) ext = 0;
    if (!ext) vesa_frame = 0;
    ramsize = RAMSIZE + ext + vesa_frame; mapsize = ramsize >> 3;
    p = want(ramsize + 4096 + 32);     /* a page more: see fpu() in sys386.c */ if (!p) return 0;
    ram = (u8 *)(((long)p + 31) & ~31L); vplane = want(262144L); p = want(mapsize + 580); jit_tabs = want(65536L); if (!vplane || !p || !jit_tabs) return 0;
    codemap = (u8 *)(((long)p + 3) & ~3L);
    if (ext)
    {
        jit3_size = 1000000L; jit3_buf = want(jit3_size); tab3 = want(131072L); heads3 = want(((ext + vesa_frame) >> 8) * 4 + 64);
        if (!jit3_buf || !tab3 || !heads3) return 0;
        jit3_init(); can386 = 1;
    }
    use386 = can386; return 1;
}
/* may this be compiled? Code for 32 bits, above the first megabyte */
static int good(void) { return can386 && c3.big && c3.sbig && !(c3.fl & F_D) && c3.b[1] + c3.ip >= LOW3 && c3.b[1] + c3.ip < ramsize - 32; }
/* as one_c, for protected mode */
int one3_c(long next)
{
    code_hit = 0; step386(); ctx.pend = (u16)pc_ready();
    if (!pm || halted || quit_pc || !good() || c3.b[1] != cs3) return 2;
    if (c3.ip == (u32)next && !code_hit) return 0;
    code_hit = 0; return 1;
}
static void run386(void)
{
    int n = 0; u8 was = vplanar;
    if (good() && !slow3)
    {
        if (cs3 != c3.b[1]) { cs3 = c3.b[1]; jit3_flush(); }
        run_cpu3(); if (was != vplanar) screen(); return;
    }
    slow3 = 0;
    do { u32 ip = c3.ip; step386(); n++; if (good() && c3.ip - ip > 15) break; } while (pm && !halted && !quit_pc && n < 64);
    ctx.cyc -= n; if (was != vplanar) screen();
}
void pc_run(int n)
{
    int k;
    if ((ctx.vlo != 0) != (vplanar != 0)) screen();
    ctx.cyc = (short)n;
    while (ctx.cyc >= 0 && !quit_pc)
    {
        if (sys_again) { pc_reset(); if (pm) return; }
        if (full386)
        {
            int was = ctx.cyc; u8 v = vplanar;
            if (pm) { ctx.cyc = (short)(sys_run(was + 1) - 1); if (v != vplanar) screen(); }
            else { if (cpu.fl & F_I && (k = pc_int()) >= 0) { int_to(k); halted = 0; } if (!halted) { ctx.pend = (u16)pc_ready(); run_cpu(); } }
            hw_ran(was - ctx.cyc); if (halted && !hw_ready()) return;
            continue;
        }
        if ((pm ? (int)c3.fl : cpu.fl) & F_I && (k = pc_int()) >= 0) { if (!dpmi_irq(k)) int_to(k); halted = 0; }
        if (halted) return;
        ctx.pend = (u16)pc_ready(); if (pm) run386(); else run_cpu();
    }
}
