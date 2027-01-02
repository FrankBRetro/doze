/* Runs programs with 64 bits for SpriNTtoDOS on Doze's processor, without a PC around it: for tests of the processor.
   It is built together with spasm's tests/x64run.c, which loads them and does what they want from GEMDOS: see tests/user64.sh.
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
static int int_hook(int n);
#define INT_HOOK
#include "../src/sys386.c"
long x64_trap(int n, unsigned sp);
static int int_hook(int n)
{
    if (n < 0x81 || n > 0x8e)
    {
        return 0;
    }
    q[0] = (u32)x64_trap(n, (u32)q[4]);
    return 1;
}
/* the PC that is not there */
u8 *ram, *codemap, irqs, halted, quit_pc, vplanar, hw_poke, fpu16_;
static volatile u8 poke;
volatile u8 *core_poke = &poke;
u8 core_me, cores_n = 1, cores_on;
SHARED *cores;
CPU cpu;
int vga_rd(u32 a) { (void)a; return 0; }
void vga_wr(u32 a, int v) { (void)a; (void)v; }
void code_write(u32 a) { (void)a; }
void pc_boot(void) { fprintf(stderr, "three faults\n"); exit(97); }
void pc_trap(int n) { (void)n; }
int pc_int(void) { return -1; }
int chip_is(u32 a) { (void)a; return 0; }
u32 chip_rd(u32 a, int z) { (void)a; (void)z; return 0; }
void chip_wr(u32 a, u32 v, int z) { (void)a; (void)v; (void)z; }
u32 apic_rd(u32 a) { (void)a; return 0; }
void apic_wr(u32 a, u32 v) { (void)a; (void)v; }
u32 hw_now(void) { static u32 n; return n += 10; }
u32 sys_in(int port, int z) { (void)port; (void)z; return 0; }
void sys_out(int port, u32 v, int z) { (void)port; (void)v; (void)z; }
void core_fence(void) { __sync_synchronize(); }
int core_cas(u8 *at, u32 was, u32 v, int z)
{
    return z == 2 ? __sync_bool_compare_and_swap((u32 *)(void *)at, was, v) : z ? __sync_bool_compare_and_swap((u16 *)(void *)at, (u16)was, (u16)v) : __sync_bool_compare_and_swap(at, (u8)was, (u8)v);
}
void ram_changed(u32 a, u32 n) { (void)a; (void)n; }

int dpmi_seg(int sel, u32 *b, u16 *g) { (void)sel; (void)b; (void)g; return 0; }
void dpmi_fault(int n, u32 e) { (void)n; (void)e; }
void dpmi_trap(int n) { (void)n; }
void dpmi_int(int n) { (void)n; }
u32 dpmi_limit(int s) { (void)s; return 0; }
int dpmi_rights(int s) { (void)s; return 0; }
int rdw(u32 a) { (void)a; return 0; }
int pc_in(int p) { (void)p; return 0; }
void pc_out(int p, int v) { (void)p; (void)v; }

int engine(u32 text, u32 sp)
{
    /* the PC's memory is where the program's is here, so that GEMDOS finds everything; the tables are in a place of their own */
    u32 pt = 0x0e000000UL, i, j;
    u64 *t = mmap((void *)(size_t)pt, 0x100000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    ramsize = 0x80000000UL;
    if ((void *)t == MAP_FAILED || mmap((void *)(size_t)ramsize, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED)
    {
        return 99;
    }
    ram = NULL;
    t[0] = (pt + 0x1000) | 7;
    for (i = 0; i < 4; i++)
    {
        t[512 + i] = (pt + 0x2000 + i * 0x1000) | 7;
        for (j = 0; j < 512; j++)
        {
            t[1024 + i * 512 + j] = ((u64)i << 30 | (u64)j << 21) | 0x87;
        }
    }
    sys_reset();
    cpu64 = 1;
    fpu_reset();
    cr4 = 0x620;
    cr3 = pt;
    efer = 0x501;
    cr0 = 0x80000011UL;
    lma = l64 = cs64 = 1;
    cpl = 3;
    c3.fl = 0x202;
    c3.s[1] = 0x33;
    c3.s[2] = 0x2b;
    pm = 1;
    rip = text;
    q[4] = sp;
    tlb_flush();
    for (;;)
    {
        sys_run(1000000);
        for (i = 0; i < 32; i++)
        {
            if (sys_faults[i])
            {
                fprintf(stderr, "exception %d\n", (int)i);
                return 98;
            }
        }
    }
}
