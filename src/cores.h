/* Doze: more than one processor
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#ifndef CORES_H
#define CORES_H
#define CORES 4                 /* the most */
/* What the cores share. Each is a process of its own, with its own registers, and all have the PC's memory. A byte here is written by many,
   but never changed with what was in it, so nobody needs a lock */
typedef struct
{
    volatile u8 irr[CORES][256];                /* interrupts that wait, by number */
    volatile u8 poke[CORES];                    /* there is something new in irr */
    volatile u8 state[CORES];                   /* C_... */
    volatile u8 init[CORES];                    /* INIT: stop, and wait for a start */
    volatile u8 start[CORES], page[CORES];      /* a start, and where */
    volatile u8 rest[CORES];                    /* it sleeps: core_wake() */
    volatile u8 quit;
    volatile u32 ran[CORES];                    /* instructions */
    u8 *ram, *map;
    u32 ramsize, frame;
    long user[8];                               /* for the program around it */
} SHARED;
enum { C_NONE, C_WAITS, C_RUNS };
extern SHARED *cores;
extern u8 core_me, cores_n;                     /* which one this is; how many there are */
extern u8 cores_on;                             /* others have been started: LOCK is serious */
extern volatile u8 *core_poke;
/* the local interrupt controller, at FEE00000 */
#define APIC 0xfee00000UL
#define IN_APIC(p) (((p) & 0xfffff000UL) == APIC && cores_n > 1)
u32 apic_rd(u32 a);
void apic_wr(u32 a, u32 v);
int apic_int(void);                             /* the number of an interrupt that is taken now, or -1 */
void cores_tables(void);                        /* for the BIOS: where a system finds out how many there are */
void cores_stop(void);                          /* the PC starts again: all but the first one wait */
int cores_busy(void);                           /* does another one work? */
void core_main(int me);                         /* what another one does, until the end */
int cores_open(int n, const char *program); void cores_close(void); int core_child(int argc, char **argv);        /* corehost.c, for SpriNT */
/* from the program around it */
void core_sleep(int ms);                        /* until core_wake, or so long */
void core_wake(int n);
int core_alone(void);                           /* the first one has gone */
/* cores386.s, or the host's compiler */
void core_fence(void);
int core_cas(u8 *at, u32 was, u32 v, int z);    /* was and v: as they are in memory */
#endif
