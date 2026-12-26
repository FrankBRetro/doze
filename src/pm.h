/* Doze: the 386: its registers, the interpreter for it, and the DPMI host
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#ifndef PM_H
#define PM_H
#ifdef HOST
typedef signed int s32;
#else
typedef signed long s32;
#endif
/* Compiled code for 32 bits knows the places in this: m386.s */
typedef struct
{
    u32 r[8];                   /* 0: EAX ECX EDX EBX ESP EBP ESI EDI */
    u32 ip, fl;                 /* 32 */
    u32 b[6];                   /* 40: where ES CS SS DS FS GS begin */
    u16 s[6];                   /* 64: what is in them */
    u16 big, sbig;              /* 76: CS has code for 32 bits; SS uses ESP */
} C386;
extern C386 c3;
extern u8 pm;                   /* protected mode: c3 is the processor, not cpu */
extern u8 use386;               /* there is a 386, with DPMI */
extern u16 hi16[8];             /* real mode: the upper halves of the registers */
extern u32 ramsize;             /* all of the PC's memory, in bytes */

void step386(void);             /* one instruction, from c3 */
void real386(void);             /* the same for one in real mode, from cpu */
void int386(int n);             /* INT n in protected mode, at c3.ip */
void push3(u32 v, int big); u32 pop3(int big);
u32 rl(u32 a); int rw_(u32 a); int rb_(u32 a);
void wl(u32 a, u32 v); void ww_(u32 a, int v); void wb_(u32 a, int v);
int seg386(int s, int sel);     /* puts a selector into a segment register. 0: it is none */
void fault386(int n, u32 err);  /* an exception, at c3.ip */

extern u8 can386;               /* run.c: there is memory for it */
int pc_memory(void *(*want)(long n), long ext);

/* ---- fpu.c ---- */
void fpu_reset(void);
int fpu_op(int op, int modrm, u32 a);  /* D8-DF; a: the address, if there is one. 0: no such instruction */

/* ---- dpmi.c ---- */
int dpmi_seg(int sel, u32 *base, u16 *big);     /* 0: no such selector */
u32 dpmi_limit(int sel); int dpmi_rights(int sel);
int dpmi_2f(void);              /* INT 2F in real mode: 1: it was for us */
void dpmi_int(int n);           /* INT n in protected mode */
void dpmi_fault(int n, u32 err);
void dpmi_trap(int n);          /* 0F FF 40-4F, in both modes */
int dpmi_irq(int n);            /* an interrupt from outside. 1: a program in protected mode has it */
void dpmi_reset(void);
#endif
