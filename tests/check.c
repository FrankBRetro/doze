/* DOZETEST: tests the processor it runs on. Starts FreeDOS and OpenGEM without a screen, always in the same way, and compares
   checksums of the PC's memory and planes with those of DOZETEST.REF. For emulators, above all for those with a JIT.
   DOZETEST make: writes the reference, to DOZETEST.LOG
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "../src/doze.h"
#include "../src/jit.h"
#include <tos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern u16 cpu_type;
static u32 crc; static int lognr = -1, making, wrong, right; static char refs[12000];
static void add(const void *p, long bytes)              /* a checksum: each long, turned by 5 bits each time */
{
    const u32 *l = p; u32 c = crc;
    for (bytes >>= 2; bytes > 0; bytes--) c = (c << 5 | c >> 27) ^ *l++;
    crc = c;
}
static void say(const char *s) { Cconws(s); if (lognr >= 0) Fwrite(lognr, (long)strlen(s), s); }
static long clock200(void) { return *(volatile long *)0x4baL; }
static long cookie(void)
{
    long *p = *(long **)0x5a0L;
    if (p) for (; p[0]; p += 2) if (p[0] == 0x5f435055L) cpu_type = (u16)p[1];
    return 0;
}
/* compares with the line "cpu name step sum" of the reference. 0: it is wrong */
static int compare(const char *name, long step)
{
    static char key[60], b[80]; char *p; u32 v;
    sprintf(key, "%d %s %ld ", cpu_type >= 20 ? 30 : 0, name, step);
    if (making) { sprintf(b, "%s%08lx\r\n", key, crc); say(b); return 1; }
    p = strstr(refs, key); if (!p) return 1;
    v = strtoul(p + strlen(key), 0, 16); if (v == crc) { right++; return 1; }
    sprintf(b, "  WRONG at step %ld: %08lx, not %08lx\r\n", step, crc, v); say(b); wrong++; return 0;
}
static void start(const char *ref, const char *log, int argc, char **argv)
{
    int h; long n; making = argc > 1 && !strcmp(argv[1], "make");
    Supexec(cookie); lognr = (int)Fcreate(log, 0);
    h = (int)Fopen(ref, 0); if (h >= 0) { n = Fread(h, 11999L, refs); Fclose(h); refs[n > 0 ? n : 0] = 0; }
    else if (!making) say("There is no file with the right results.\r\n");
}
static int finish(void)
{
    static char b[100]; sprintf(b, "\r\n%d checks right, %d wrong.%s\r\n", right, wrong, wrong ? " Something is wrong with the processor, or with my program." : ""); say(b);
    if (lognr >= 0) Fclose(lognr);
    if (!making) { say("Press a key."); Crawcin(); }
    return wrong != 0;
}

static int fh; static u32 secs; u8 *jit_tabs;
u32 dsk_size(int d) { return d == 0x80 ? secs : 0; }
int dsk_io(int d, int w, u32 l, int n, u8 *p)
{
    long z = (long)n * 512; if (w) return 1;            /* the disk stays as it is */
    Fseek((long)l * 512, fh, 0); return Fread(fh, z, p) != z;
}
void clock_now(int *t) { t[0] = 2026; t[1] = 12; t[2] = 25; t[3] = 20; t[4] = 15; t[5] = 30; }
/* what the user does: at which step, and 1 a key, 2 the mouse */
static const short acts[][5] = { {230,1,0x22,'g'}, {231,1,0x12,'e'}, {232,1,0x32,'m'}, {233,1,0x1c,13}, {960,2,-290,-230}, {1000,2,60,0}, {1040,2,0,70}, {1060,2,150,100}, {0} };
int main(int argc, char **argv)
{
    long i, n = 1100, t, t0, all = 0; const short *a = acts[0]; static char b[120]; int ok = 1;
    start("DOZETEST.REF", "DOZETEST.LOG", argc, argv);
    if (cpu_type) op_movesr = 0x42c0; cpu020 = cpu_type >= 20;
    fh = (int)Fopen("C.IMG", 0); if (fh < 0) { say("C.IMG is not here.\r\n"); return finish(); } secs = (u32)Fseek(0, fh, 2) / 512;
    ram = Malloc(RAMSIZE + 32); vplane = Malloc(262144L); codemap = Malloc(139264L); jit_tabs = Malloc(65536L); jit_size = 600000L; jit_buf = Malloc(jit_size);
    if (!ram || !vplane || !codemap || !jit_tabs || !jit_buf) { say("There is not enough memory.\r\n"); return finish(); }
    ram = (u8 *)(((long)ram + 31) & ~31L); memset(ram, 0, RAMSIZE); memset(vplane, 0, 262144L);
    sprintf(b, "Doze on a 680%02d: 1100 steps of 20000 instructions\r\n", cpu_type); say(b);
    pc_init(); jit_init(); pc_boot(); t0 = Supexec(clock200);
    for (i = 1; i <= n && ok; i++)
    {
        pc_run(20000); pc_tick(); all += 20000;
        while (a[0] == i) { if (a[1] == 1) { pc_type(a[2], a[3]); pc_key(a[2] | 128); } else pc_mouse(a[2], a[3], 0); a += 5; }
        if (i % 50 == 0)
        {
            crc = 0; add(ram, 0x100000L); add(cpu.r, 32L); if (vplanar) add(vplane, 262144L);
            t = Supexec(clock200) - t0; ok = compare("doze", i); if (t < 1) t = 1;
            if (!making && ok) { long m = all / 5 / t; sprintf(b, "  %4ld ok, %ld.%02ld MIPS\r\n", i, m / 1000, m % 1000 / 10); say(b); }
        }
    }
    return finish();
}
