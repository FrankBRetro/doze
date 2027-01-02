/* Doze: the whole 386 and its PC, for an operating system
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#ifndef SYS_H
#define SYS_H
extern u8 cpu486, hw_poke;
#ifdef HOST
extern u8 cpu64;                                 /* a processor with 64 bits: long64.h */
#endif
extern u8 full386;              /* the whole 386, instead of the one with the DPMI host */
extern u8 sys_again;            /* 1: the BIOS has started the PC again; 2: a chip wants it */
extern long sys_faults[32];     /* how often there was each exception */
void sys_reset(void); void sys_enter(void);
void sys_real(void);            /* an instruction of real mode that needs it: from cpu, and back unless there is protected mode now */
int sys_run(int n);             /* up to n instructions, while pm is set. What is left of n */
u8 *sys_bios(u32 lin);          /* memory for the BIOS: through the pages, if a program in virtual 8086 mode has called it */
u32 sys_in(int port, int z); void sys_out(int port, u32 v, int z);      /* z: 0 a byte, 1 a word, 2 a long */

/* ---- hw386.c ---- */
extern u8 port61, a20, hw_ascii;        /* hw_ascii: the character that came with the last scan code, or 0 */
void hw_reset(void); int hw_shutdown(void);
void hw_time(u32 units);        /* so much time has gone by, in units of 1193182 Hz */
u32 hw_now(void);
void hw_ran(int n);             /* so many instructions */
int hw_int(void); int hw_ready(void); void hw_raise(int line);
/* sound.c: the Sound Blaster, and the DMA controllers */
int dma_in(int port); int dma_out(int port, int v); int snd_in(int port); int snd_out(int port, int v); void snd_reset(void);
void snd_time(void); u32 snd_now(void); void snd_irq(int line); extern u32 snd_clock; extern void (*snd_put)(const short *frames, int n, long rate);
int hw_in(int port); int hw_out(int port, int v);       /* -1 and 0: the port is not one of these */
void hw_key(int scan, int ascii); int hw_mouse(int dx, int dy, int buttons); long hw_speaker(void);

/* ---- cpu386.c, for both ---- */
extern u16 fs16, gs16; extern u32 fl386;          /* fl386: the flags in real mode that a 286 has not */ extern u8 fpu16;
u32 alu386(int op, u32 a, u32 b, int z); u32 incdec386(u32 a, int down, int z); u32 shift386(int op, u32 v, int n, int z); u32 shd386(int right, u32 v, u32 w, int n, int z);
int cond386(int k); u32 szp386(u32 v, int z);
void umul64(u32 a, u32 b, u32 *hi, u32 *lo); void smul64(u32 a, u32 b, u32 *hi, u32 *lo);
int udiv64(u32 hi, u32 lo, u32 d, u32 *q, u32 *r); int sdiv64(u32 hi, u32 lo, u32 d, u32 *q, u32 *r);
void hw_aux(int on);
/* pcisound.c */
extern u8 snd_kind; int pcis_in(int port); int pcis_out(int port, int v); void pcis_reset(void); void pcis_time(void);
int chip_is(u32 a); u32 chip_rd(u32 a, int z); void chip_wr(u32 a, u32 v, int z);
#endif
