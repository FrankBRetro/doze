/* Doze: what the compiler, its runtime and the interpreter share
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#ifndef JIT_H
#define JIT_H
/* what compiled code finds at a6. m68k.s knows these places, too */
typedef struct
{
    u16 fl;                     /* 0: N 8, Z 4, V 2, C 1 in the low byte, as the 68000 has them */
    short cyc;                  /* 2: instructions left */
    u8 *ht;                     /* 4: the table of blocks: 4096 times CS:IP and the code */
    u8 *ssb;                    /* 8: where SS begins */
    u8 *mem;                    /* 12: ram */
    u16 s[4];                   /* 16: ES CS SS DS */
    u16 op1, op2, res;          /* 24: AF is bit 4 of op1 ^ op2 ^ res, PF the parity of res */
    u16 iff, df;                /* 30: 200 or 0, 400 or 0 */
    u8 *map;                    /* 34: codemap */
    u8 *vlo, *vhi;              /* 38: the video memory that is planes; else both 0 */
    u16 hit;                    /* 46: compiled code was written to */
    u16 pend;                   /* 48: an interrupt waits */
    u8 *xmap;                   /* 50: codemap - ram / 8: ram begins at a multiple of 8 */
    u8 *ht3;                    /* 54: the table of blocks with 32 bits: 16384 times EIP and the code */
    u8 *b[6];                   /* 58: where the segments begin, in our memory */
} CTX;
#define C_FL 0
#define C_CYC 2
#define C_HT 4
#define C_SSB 8
#define C_MEM 12
#define C_ES 16
#define C_CS 18
#define C_SS 20
#define C_DS 22
#define C_OP1 24
#define C_OP2 26
#define C_RES 28
#define C_IFF 30
#define C_DF 32
#define C_MAP 34
#define C_VLO 38
#define C_VHI 42
#define C_HIT 46
#define C_PEND 48
#define C_XMAP 50
#define C_B 58
extern CTX ctx;
extern u8 *codemap;             /* one byte for 8 of memory: there is compiled code */
extern u8 code_hit;
extern u8 *jit_buf; extern long jit_size;
extern u8 opt_exact, opt_link, opt_step, cpu020;
extern u32 jit_blocks, jit_flushes, jit_kills;
extern u16 xcode;               /* why run_cpu came back: 0 time, 1 HLT */
void interp(void);
void code_write(u32 a);
extern u8 *jit_tabs;
void jit_init(void); void jit_flush(void);
u8 *jit_lookup(u32 csip); u8 *jit_link(u16 *stub); u8 *jit_relink(u16 *entry);
void run_cpu(void);             /* from cpu, for ctx.cyc instructions, and back to it */
void flush_cache(void);
extern u16 op_movesr;
void t_disp(void); void t_dispi(void); void t_exit(void); void t_miss(void); void t_link(void); void t_relink(void);
void t_one(void); void t_wchk(void); void t_rb(void); void t_rw(void); void t_wb(void); void t_ww(void);
void t_getfl(void); void t_setfl(void); void t_int(void); void t_iret(void); void t_retf(void); void t_callf(void); void t_setss(void);
/* ---- jit3.c and m386.s: code with 32 bits */
extern u32 mapsize;             /* bytes of codemap */
extern u8 *jit3_buf; extern long jit3_size; extern u8 *tab3; extern void **heads3;
extern u32 cs3, jit3_blocks, jit3_flushes, jit3_kills; extern u8 slow3;
#define LOW3 0x110000UL         /* below this, code with 32 bits is for the interpreter */
void jit3_init(void); void jit3_flush(void); void changed3(u32 a, u32 n); void run_cpu3(void);
u8 *jit3_lookup(u32 ip); u8 *jit3_link(u16 *stub); u8 *jit3_relink(u16 *entry);
void t3_disp(void); void t3_dispi(void); void t3_exit(void); void t3_miss(void); void t3_link(void); void t3_relink(void); void t3_one(void); void t3_slow(void); void t3_wchk(void);
void t3_rb(void); void t3_rw(void); void t3_rl(void); void t3_wb(void); void t3_ww(void); void t3_wl(void); void t3_movs(void); void t3_stos(void);
void t_mulf(void); void t_slow(void); void t_out(void); void t_outw(void); void t_in(void); void t_movs(void); void t_stos(void);
#endif
