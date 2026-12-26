/* Doze without a screen, for the tests: TESTER.TOS image slices [flags]   flags: 3 a 386, s one instruction a block, e exact flags, u blocks are not joined, 2 for a 68020, w with 3: the whole 386
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later */
#include "../src/doze.h"
#include "../src/jit.h"
#include "../src/pm.h"
#include "../src/sys.h"
#include <tos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fh; static u32 secs; u8 *jit_tabs; extern u16 cpu_type;
u32 dsk_size(int d) { return d == 0x80 ? secs : 0; }
int dsk_io(int d, int w, u32 l, int n, u8 *p) { long z = (long)n * 512; Fseek((long)l * 512, fh, 0); return (w ? Fwrite(fh, z, p) : Fread(fh, z, p)) != z; }
void clock_now(int *t) { t[0] = 2026; t[1] = 12; t[2] = 25; t[3] = 20; t[4] = 15; t[5] = 30; }
short t_ev[160]; long t_nev;   /* from the host: 1 key, 2 key with its character, 3 mouse */
void pc_type(int scan, int ascii);
void t_begin(void) { }
void t_slice(void) { }          /* the host looks in here, and gives input */
static void *get(long n) { return Malloc(n); }
int main(int argc, char **argv)
{
    long i, n = argc > 2 ? atol(argv[2]) : 100; const char *f = argc > 3 ? argv[3] : "";
    fh = (int)Fopen(argv[1], 2); if (fh < 0) { puts("no disk"); return 1; } secs = Fseek(0, fh, 2) / 512;
    opt_step = strchr(f, 's') != 0; opt_exact = opt_step || strchr(f, 'e'); opt_link = strchr(f, 'u') == 0; if (strchr(f, '2') || strchr(f, '3')) { cpu020 = 1; cpu_type = 20; op_movesr = 0x42c0; }
    if (!pc_memory(get, strchr(f, '3') ? 16L << 20 : 0) || !(jit_buf = Malloc(jit_size = 600000L))) { puts("memory"); return 1; }
    full386 = strchr(f, 'w') != 0; pc_init(); jit_init(); pc_boot(); t_begin();
    for (i = 0; i < n; i++) { pc_run(20000); pc_tick(); if (full386) hw_time(65536UL); t_slice();
        { short *e = t_ev; while (t_nev) { if (e[0] == 1) pc_key(e[1]); else if (e[0] == 2) pc_type(e[1], e[2]); else pc_mouse(e[1], e[2], e[3]); e += 4; t_nev--; } } }
    printf("%ld blocks, %ld flushes, %ld thrown away\n", jit_blocks, jit_flushes, jit_kills); if (use386) printf("32 bits: %ld blocks, %ld flushes, %ld thrown away\n", jit3_blocks, jit3_flushes, jit3_kills); return 0;
}
