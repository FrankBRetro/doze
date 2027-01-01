/* Doze: the other cores as processes of SpriNT: this program once more, started beside us with the address of what we share. It gives each
   processor of SpriNTtoMac to one that computes. They sleep on a pipe
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "pm.h"
#include "sys.h"
#include "cores.h"
#include <tos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

long gemdos_call(int number, const char *kinds, ...);           /* spasm's library */
static short ear[CORES];                        /* a handle for each one's pipe */
static long first;                              /* the process of the first core */
static long kids[CORES];
static u8 quiet_;
extern u8 *codemap;
#define Fselect(ms, r, w, x) gemdos_call(0x11d, "ulll", (int)(ms), (long)(r), (long)(w), (long)(x))
#define Pgetppid() gemdos_call(0x10c, "")

static int ears(void)
{
    char name[40];
    int i;
    for (i = 0; i < CORES; i++)
    {
        long h;
        sprintf(name, "U:\\PIPE\\DOZE%d.%03ld", i, first % 1000);
        h = Fopen(name, 2);
        if (h < 0)
        {
            h = Fcreate(name, 0x20);            /* until nobody has it open */
        }
        if (h < 0)
        {
            return 0;
        }
        ear[i] = (short)h;
    }
    return 1;
}
int core_alone(void)
{
    return core_me && Pgetppid() != first;
}
void core_wake(int n)
{
    if (cores->rest[n])
    {
        cores->rest[n] = 0;
        Fwrite(ear[n], 1L, "!");
    }
}
static int news(int n)
{
    return cores->poke[n] || cores->init[n] || cores->start[n] || cores->quit;
}
void core_sleep(int ms)
{
    long set = 1L << ear[core_me];
    int n = core_me, i;
    char b[16];
    for (i = 0; i < 300; i++)                   /* most answers come at once */
    {
        if (news(n))
        {
            return;
        }
    }
    cores->rest[n] = 1;
    core_fence();
    if (!news(n) && Fselect(ms, &set, 0L, 0L) > 0)
    {
        long k = Finstat(ear[n]);
        Fread(ear[n], k > 16 ? 16L : k, b);
    }
    cores->rest[n] = 0;
}
/* the first core makes the others. How many there are then */
int cores_open(int n, const char *program)
{
    static char tail[64];
    int i;
    if (n > CORES)
    {
        n = CORES;
    }
    if (n < 2 || cores)
    {
        return cores_n;
    }
    first = Pgetpid();
    cores = (SHARED *)Mxalloc((long)sizeof *cores, 0x23);       /* for everybody */
    if ((long)cores <= 0)
    {
        cores = 0;
        return 1;
    }
    memset(cores, 0, sizeof *cores);
    cores->ram = ram;
    cores->map = codemap;
    cores->ramsize = ramsize;
    cores->frame = vesa_frame;
    cores->state[0] = C_RUNS;
    if (!ears())
    {
        return 1;
    }
    for (i = 1; i < n; i++)
    {
        sprintf(tail + 1, "~%d %ld %ld", i, (long)cores, first);
        tail[0] = (char)strlen(tail + 1);
        kids[i] = Pexec(100, program, tail, 0);
        if (kids[i] <= 0)
        {
            break;
        }
    }
    cores_n = (u8)i;
    core_poke = &cores->poke[0];
    return i;
}
void cores_close(void)
{
    int i, k;
    if (!cores)
    {
        return;
    }
    cores->quit = 1;
    core_fence();
    for (i = 1; i < cores_n; i++)
    {
        core_wake(i);
    }
    for (i = 1; i < cores_n; i++)               /* they use our memory until they have gone */
    {
        for (k = 0; k < 200 && Pwaitpid((int)kids[i], 1, 0) == 0; k++)
        {
            Fselect(10, 0L, 0L, 0L);
        }
        if (k == 200)
        {
            Pkill((short)kids[i], 9);
        }
    }
    cores_n = 1;
    cores_on = 0;
    core_poke = &quiet_;
    for (i = 0; i < CORES; i++)
    {
        Fclose(ear[i]);
    }
    Mfree(cores);
    cores = 0;
}
/* this program, started by cores_open(). 0: it was not */
int core_child(int argc, char **argv)
{
    if (argc < 4 || argv[1][0] != '~')
    {
        return 0;
    }
    cores = (SHARED *)atol(argv[2]);
    first = atol(argv[3]);
    if (ears())
    {
        core_main(atoi(argv[1] + 1));
    }
    return 1;
}
