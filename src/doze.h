/* Doze: a PC with a 286 for the Atari and SpriNT
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#ifndef DOZE_H
#define DOZE_H
typedef unsigned char u8;
typedef signed char s8;
typedef unsigned short u16;
#ifdef HOST
typedef unsigned int u32;
#else
typedef unsigned long u32;
#endif

/* ---- the processor between two runs of compiled code ---- */
typedef struct
{
    u32 r[8];                   /* AX CX DX BX SP BP SI DI, 0-FFFF each */
    u16 s[4];                   /* ES CS SS DS */
    u16 ip, fl;                 /* the flags as the 286 has them */
} CPU;
extern CPU cpu;
#define rAX cpu.r[0]
#define rCX cpu.r[1]
#define rDX cpu.r[2]
#define rBX cpu.r[3]
#define rSP cpu.r[4]
#define rBP cpu.r[5]
#define rSI cpu.r[6]
#define rDI cpu.r[7]
#define sES cpu.s[0]
#define sCS cpu.s[1]
#define sSS cpu.s[2]
#define sDS cpu.s[3]
#define rAL (rAX & 255)
#define rAH (rAX >> 8 & 255)
#define rBL (rBX & 255)
#define rBH (rBX >> 8 & 255)
#define rCL (rCX & 255)
#define rCH (rCX >> 8 & 255)
#define rDL (rDX & 255)
#define rDH (rDX >> 8 & 255)
#define F_C 1
#define F_P 4
#define F_A 16
#define F_Z 64
#define F_S 128
#define F_T 256
#define F_I 512
#define F_D 1024
#define F_O 2048

/* ---- memory: 1 MB, and 64K that FFFF:0010 and up reach ---- */
extern u8 *ram;
#define RAMSIZE 0x110000L
#define LIN(seg, off) (((u32)(u16)(seg) << 4) + (u16)(off))
int rdw(u32 a); void wrw(u32 a, int v);         /* 16 bits, low byte first */

/* ---- pc.c ---- */
extern u16 conv_kb;             /* conventional memory */
extern u8 halted, quit_pc;      /* HLT; the PC was switched off */
extern u8 irqs;                 /* interrupts that wait: bit 0 timer, 1 keyboard, 4 mouse */
extern long idles;              /* how often the PC has asked for a key that was not there, since it was set to 0 */
void pc_init(void);
void pc_boot(void);
void pc_reset(void);            /* the same, by the reset line */
void pc_trap(int n);            /* 0F FF n: the BIOS */
int pc_int(void);               /* the number of an interrupt that is to be taken now, or -1. Only if IF is set */
int pc_ready(void);             /* would pc_int give one? */
void pc_run(int n);             /* so many instructions, or until the PC waits (halted) */
void pc_tick(void);             /* 18.2 times a second */
void pc_key(int scan);          /* a byte from the keyboard */
void pc_mouse(int dx, int dy, int buttons);
void pc_mouse_at(int x, int y); /* where the PC's pointer is to go, in pixels of its screen */
void pc_type(int scan, int ascii);      /* a key and its character */
int pc_pointer(int *x, int *y);  /* the mouse driver's pointer; 1: it is to be seen */
int pc_mouse_used(void);
long pc_speaker(void);          /* the divider of 1193182 Hz, 0: silence */
int pc_in(int port); void pc_out(int port, int v);
void int_to(int n);             /* pushes the flags, CS and IP, and goes there */
u32 dsk_size(int drive);        /* sectors; 0: no such drive. From the program around it */
int dsk_io(int drive, int write, u32 lba, int n, u8 *p);
void clock_now(int *t);         /* year month day hour minute second */
void ram_changed(u32 a, u32 n); /* memory was written without the processor */

int rom_write(u32 a, u32 n);    /* 1: that was ROM, and is as before */

int pc_peek(u32 a); void pc_poke(u32 a, int v); /* a byte of memory, for the BIOS */
void pc_from(u8 *to, u32 a, int n); void pc_to(u32 a, const u8 *p, int n);
void pc_carry(int on);          /* in the flags that the interrupt's caller gets */

/* ---- folder.c: a folder as a drive ---- */
extern char share[160];         /* the folder; empty: none */
int folder_int(void); void folder_start(void); int folder_there(void); void folder_reset(void);
/* from the program around it. Errors are DOS's numbers, 0 is none; those of open and io are negative */
typedef struct { char name[14]; u8 attr; u16 time, date; u32 size; } FOUND_;
#ifdef HOST
#define PATH_SEP '/'
#else
#define PATH_SEP '\\'
#endif
int host_first(const char *folder, FOUND_ *f); int host_next(FOUND_ *f); int host_info(const char *path, FOUND_ *f); void host_now(FOUND_ *f);
int host_open(const char *path, int mode, int attr); void host_close(int h); int host_io(int h, int write, u32 pos, int n, u8 *p); void host_cut(int h, u32 size); void host_closeall(void);
int host_dir(const char *path, int make); int host_delete(const char *path); int host_rename(const char *from, const char *to); int host_attr(const char *path, int attr); void host_room(long *kb);

/* ---- video.c ---- */
extern u8 vmode, vplanar;       /* the BIOS's mode; planar: A0000 goes through vga_rd and vga_wr */
extern u8 vdirty;               /* the mode, the palette or the start has changed */
extern u16 vstart; extern u8 vga_pal[16], dac[256][3];
extern u8 *vplane;              /* 256K: the four planes */
extern u8 font16[256][16], font8[256][8];
int vga_rd(u32 a); void vga_wr(u32 a, int v);
int vga_in(int port); void vga_out(int port, int v);
void int10(void); void video_reset(void); void video_mode(int m);
/* ---- vesa.c ---- */
#define VESA_MODE 0x20          /* vmode from here on */
#define BYTES (vmode == 0x13 || vesa_bits() == 8)
#define DEEP (vesa_bits() > 8)
extern u32 vesa_frame; extern int (*vesa_room)(int w, int h, int bytes); int vesa_bits(void); int vesa_seen(u8 *to, int all);
void vesa_int(void); int vesa_size(int *w, int *h); const u8 *vesa_line(u32 a, int n, u8 *t); void vesa_pixel(int x, int y, int c);
void tty(int c);
void vsize(int *w, int *h, int *planes);        /* what is shown now */
#endif
