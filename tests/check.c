/* DOZETEST: tests the processor it runs on. Starts FreeDOS and OpenGEM without a screen, always in the same way, then,
   if there is a 68020 or better and memory, the 386 with FVIEW, which opens a JPEG, and compares checksums of the PC's memory and planes with those of DOZETEST.REF. For emulators, above all for those with a JIT.
   DOZETEST make: writes the reference, to DOZETEST.LOG
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "../src/doze.h"
#include "../src/jit.h"
#include "../src/pm.h"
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
/* the disk stays as it is: what is written goes into memory */
#define MOST 3000
static u16 *where; static u8 *over; static int nover;
u32 dsk_size(int d) { return d == 0x80 ? secs : 0; }
int dsk_io(int d, int w, u32 l, int n, u8 *p)
{
    int i, k; long z = (long)n * 512;
    if (!w) { Fseek((long)l * 512, fh, 0); if (Fread(fh, z, p) != z) return 1; }
    for (i = 0; i < n; i++, p += 512)
    {
        k = where[l + i]; if (w && !k) { if (nover >= MOST) return 1; k = where[l + i] = (u16)++nover; }
        if (k) { if (w) memcpy(over + (long)(k - 1) * 512, p, 512); else memcpy(p, over + (long)(k - 1) * 512, 512); }
    }
    return 0;
}
void clock_now(int *t) { t[0] = 2026; t[1] = 12; t[2] = 25; t[3] = 20; t[4] = 15; t[5] = 30; }
/* what the user does: at which step, and 1 a key with its character, 2 the mouse, 3 a key down, 4 up. First OpenGEM, then FVIEW, with 32 bits, and a JPEG */
static const short acts[][4] = { {230,1,0x22,'g'}, {231,1,0x12,'e'}, {232,1,0x32,'m'}, {233,1,0x1c,13}, {960,2,-290,-230}, {1000,2,60,0}, {1040,2,0,70}, {1060,2,150,100}, {0} };
static const short acts3[][4] = { {230,1,0x21,'f'}, {231,1,0x2f,'v'}, {232,1,0x1c,13}, {1240,3,0x1d,0}, {1243,3,0x18,0}, {1246,4,0x18,0}, {1249,4,0x1d,0},
    {1650,1,0x1f,'s'}, {1652,1,0x32,'m'}, {1654,1,0x17,'i'}, {1656,1,0x26,'l'}, {1658,1,0x12,'e'}, {1660,1,0x34,'.'}, {1662,1,0x24,'j'}, {1664,1,0x19,'p'}, {1666,1,0x22,'g'}, {1668,1,0x1c,13}, {0} };
static void *get(long n) { return Malloc(n); }
static void through(const char *name, long n, const short *a)
{
    long i, t, t0, all = 0; static char b[120]; int ok = 1;
    memset(ram, 0, ramsize); memset(vplane, 0, 262144L); memset(where, 0, (long)secs * 2); nover = 0;
    sprintf(b, "%s on a 680%02d: %ld steps of 20000 instructions\r\n", name, cpu_type, n); say(b);
    pc_init(); jit_init(); if (can386) jit3_init(); pc_boot(); t0 = Supexec(clock200);
    for (i = 1; i <= n && ok; i++)
    {
        pc_run(20000); pc_tick(); all += 20000;
        while (a[0] == i) { if (a[1] == 1) { pc_type(a[2], a[3]); pc_key(a[2] | 128); } else if (a[1] == 2) pc_mouse(a[2], a[3], 0); else pc_key(a[2] | (a[1] == 4 ? 128 : 0)); a += 4; }
        if (i % 50 == 0)
        {
            crc = 0; add(ram, 0x100000L); if (use386) { add(ram + 0x110000L, ramsize - 0x110000L); add(c3.r, 32L); } add(cpu.r, 32L); if (vplanar) add(vplane, 262144L);
            t = Supexec(clock200) - t0; ok = compare(name, i); if (t < 1) t = 1;
            if (!making && ok) { long m = all / 5 / t; sprintf(b, "  %4ld ok, %ld.%02ld MIPS\r\n", i, m / 1000, m % 1000 / 10); say(b); }
        }
    }
}
int main(int argc, char **argv)
{
    long most;
    start("DOZETEST.REF", "DOZETEST.LOG", argc, argv);
    if (cpu_type) op_movesr = 0x42c0; cpu020 = cpu_type >= 20; most = Mxalloc(-1L, 3); if (most < 0) most = (long)Malloc(-1L);
    fh = (int)Fopen("C.IMG", 0); if (fh < 0) { say("C.IMG is not here.\r\n"); return finish(); } secs = (u32)Fseek(0, fh, 2) / 512;
    where = Malloc((long)secs * 2); over = Malloc(MOST * 512L);
    if (!where || !over || !pc_memory(get, cpu020 && most > 16000000L ? 8L << 20 : 0) || !(jit_buf = Malloc(jit_size = 600000L))) { say("There is not enough memory.\r\n"); return finish(); }
    use386 = 0; through("doze", 1100, acts[0]);
    if (can386) { use386 = 1; through("doze386", 3600, acts3[0]); }
    return finish();
}
