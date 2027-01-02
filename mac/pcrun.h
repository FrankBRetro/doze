/* Doze for the Mac: the PC in a thread of its own, for the window around it
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see ../LICENSE */
#ifndef PCRUN_H
#define PCRUN_H
#include <stdint.h>
/* Before there is a window or a thread: the other cores are made with fork(). 0: no memory */
int pcrun_make(int megabytes, int cores);
/* before the start: 0 a Sound Blaster 16, 1 AC'97, 2 HD Audio */
void pcrun_card(int kind);
/* the disk image as C:, and a folder as D: (NULL or "": none). 0: it is no disk. The PC runs from now on */
int pcrun_start(const char *image, const char *folder);
int pcrun_floppy(int drive, const char *image);         /* 0 A, 1 B; NULL: out. 0: it is no disk. At any time */
void pcrun_end(void);           /* stops all cores, and the image is complete */
void pcrun_restart(void);
/* from any thread */
void pcrun_key(int scan, int up);               /* as the PC's keyboard says it: set 1; + 256 with E0 before it */
void pcrun_type(int scan, int character);       /* a key is pressed, and its character by this computer's own layout */
void pcrun_mouse(int dx, int dy, int buttons);  /* 1 left, 2 right */
void pcrun_point(int x, int y, int buttons);    /* where it is in the picture */
/* The picture, 0xffRRGGBB. 0: as before. pixels: room for PCRUN_MOST. */
#define PCRUN_MOST (1280 * 1024)
int pcrun_picture(uint32_t *pixels, int *w, int *h, int all);
int pcrun_sound(int16_t *frames, int n, double rate);           /* n frames of two channels for the speaker; how many of them were sound */
double pcrun_mips(void);        /* all cores together, since the last question */
int pcrun_cores(void);
int pcrun_off(void);            /* the PC was switched off */
int pcrun_copy(const char *to); /* the disk image as it is now: for a USB key. 0: it did not work */
#endif
