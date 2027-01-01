/* Doze: what the programs around the PC share: main.c, full.c and view.c
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#ifndef APP_H
#define APP_H
/* ---- view.c: the PC's screen as a picture for the Atari's */
extern u8 *vbuf;                /* the picture; whole lines of words */
extern int vplanes;             /* 1 2 4 8, or 16 or 32 bits for a pixel */
extern long vline;              /* bytes in a line */
extern int pw, ph;              /* how large the PC's screen is */
extern u8 vfull;                /* the picture is for a screen of our own: a colour of the PC is a colour of the Atari */
extern u8 vsmall;               /* text with 8 lines a letter, for 200 lines */
extern u8 vown;                 /* in a window with 16 colours: they are the PC's */
extern short band[24][2]; extern int nbands;    /* after view_draw: which lines are new, from and to */
extern u8 vpix[256];            /* pixel of the Atari's screen for a VDI colour: main.c fills it, with the colours: */
extern short vrgb[256][3]; extern int vpens;
int view_init(void);            /* 0: no memory */
int view_size(void);            /* looks at the PC's mode. 1: pw and ph are others than before */
void view_all(void);            /* everything is new */
void view_colours(void);        /* the pens have changed */
void view_draw(int cursor);     /* cursor: the text cursor is visible */
void pc_rgb(int c, int *rgb);   /* colour c of the 16, 0-63 each */
/* ---- hw.s */
extern u8 kbd_on, hook_alive, leave_full, mouse_b; extern short mouse_x, mouse_y;
extern u8 kring[256]; extern volatile u8 khead; extern void *kbd_old;
enum { LEFT_UNDO = 1, LEFT_BEHIND, LEFT_ASLEEP, LEFT_END };     /* leave_full. Undo; with Control-Alternate F10: it runs on, also in the background; F9: it sleeps; Esc: Doze ends */
void kbd_new(void); void kbd_hook(void); void ikbd_irq(void); long ticks(void); void *Kbdvbase(void); long VsetMode(int m); long VgetMonitor(void); long VsetScreen(void *l, void *p, int mode);
void nap(void); long Psignal(int sig, void *f); void Pterm(int code); int have_aes(void); void psg(int r, int v);
/* ---- main.c */
extern int video_kind;          /* _VDO: 0 ST, 1 STE, 2 TT, 3 Falcon */
extern int is_sprint; extern u8 in_full;
extern u8 quit, want_off, no_gem;       /* no_gem: there is no desktop to go back to */
long now(void);                 /* 200 a second */
void pace_start(void);
int run_a_bit(void);            /* the PC for some milliseconds. How long it may rest then, in ticks of 5 ms; 0: not at all */
void keys_flush(void);          /* all keys are up */
void sound_off(void);
/* ---- full.c */
int full_run(void);             /* 0: back; -1: no screen of ours is possible */
long full_bytes(void); int view_room(long bytes);
#endif
