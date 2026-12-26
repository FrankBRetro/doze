/* Runs test386.asm (https://github.com/barotto/test386.asm), which takes the place of the BIOS, on src/sys386.c.
   post386 test386.bin [trace from step]     Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later */
#include "../src/doze.h"
#include "../src/pm.h"
#include "../src/sys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
u8 *ram, *codemap, vplanar, halted, quit_pc; CPU cpu; static int post = -1, out_;
int vga_rd(u32 a) { return 0; } void vga_wr(u32 a, int v) { } void code_write(u32 a) { } void ram_changed(u32 a, u32 n) { }
int rdw(u32 a) { return ram[a] | ram[a + 1] << 8; } void pc_trap(int n) { } u8 hw_poke; int pc_int(void) { return -1; } void pc_boot(void) { printf("three faults: the PC starts again\n"); quit_pc = 1; }
int pc_in(int p) { return 0; } void pc_out(int p, int v) { }
int dpmi_seg(int s, u32 *b, u16 *g) { return 0; } u32 dpmi_limit(int s) { return 0; } int dpmi_rights(int s) { return 0; } void dpmi_int(int n) { } void dpmi_fault(int n, u32 e) { } void dpmi_trap(int n) { }
u32 sys_in(int p, int z) { return 0; }
void sys_out(int p, u32 v, int z) { if (p == 0x190) { post = v & 255; fprintf(stderr, "%02x ", post); } else if (p == 0xe9) putchar(v & 255); }
int main(int argc, char **argv)
{
    long n = 0, from = argc > 2 ? atol(argv[2]) : -1; FILE *f = fopen(argv[1], "rb");
    ramsize = 0x400000; ram = calloc(1, ramsize + 65536); codemap = calloc(1, ramsize / 8 + 9000); fread(ram + 0xf0000, 1, 65536, f);
    full386 = 1; cpu486 = 0; sys_reset(); cpu.s[1] = 0xf000; cpu.ip = 0xfff0; cpu.fl = 2; sys_enter(); pm = 1;
    while (!halted && !quit_pc && n < 400000000L) { if (from >= 0 && n >= from) { u8 *p = ram + (c3.b[1] + c3.ip) % ramsize; fprintf(stderr, "%ld %04x:%08x %02x %02x %02x %02x %02x eax %08x ebx %08x ecx %08x edx %08x esp %x:%08x fl %x\n", n, c3.s[1], c3.ip, p[0], p[1], p[2], p[3], p[4], c3.r[0], c3.r[3], c3.r[1], c3.r[2], c3.s[2], c3.r[4], c3.fl); } sys_run(1); n++; if (!pm) { sys_enter(); } }
    fprintf(stderr, "\n%ld instructions, code %02x at %04x:%08x (linear %x)\n", n, post, c3.s[1], c3.ip, c3.b[1] + c3.ip); return post != 0xff;
}
