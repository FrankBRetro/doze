/* Doze: a VESA BIOS (VBE 1.2) for the PC: pictures of 256 colours with up to 1024 x 768 pixels
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE. Written after the VBE standard

   The picture is in memory of its own, in banks of 64K. One of them is at A0000, where the program draws into it as into
   any memory: that costs nothing until the bank changes. Then the old one is copied back and the new one there. */
#include "doze.h"
#include "pm.h"
#include <string.h>
#include <stdlib.h>

#define BANK 65536L
#define FIRST VESA_MODE         /* our own number for mode 100h; then 101h, 103h, 105h */
#define MODES 4
#define STUB 0x0388             /* in the BIOS's segment: a program may call this instead of INT 10 to change the bank */
static const struct
{
    u16 number, w, h;
    u8 banks;
}
modes[MODES] = { { 0x100, 640, 400, 4 }, { 0x101, 640, 480, 5 }, { 0x103, 800, 600, 8 }, { 0x105, 1024, 768, 12 } };
int (*vesa_room)(int w, int h); /* the program around the PC: can it show this much? */
u16 vesa_new;                   /* which banks were in the window since the picture was looked at */
static u8 *store;
static int banks, bank;         /* how many there is memory for; the one at A0000 */

int vesa_size(int *w, int *h)
{
    int i = vmode - FIRST;
    if (i < 0 || i >= MODES)
    {
        return 0;
    }
    *w = modes[i].w;
    *h = modes[i].h;
    return 1;
}
/* n bytes of the picture from place a on, in t if they are not together */
const u8 *vesa_line(u32 a, int n, u8 *t)
{
    int b = (int)(a >> 16), k;
    u32 o = a & 0xffff;
    if (o + n <= BANK)
    {
        return b == bank ? ram + 0xa0000L + o : store + a;
    }
    k = (int)(BANK - o);
    memcpy(t, b == bank ? ram + 0xa0000L + o : store + a, k);
    memcpy(t + k, b + 1 == bank ? ram + 0xa0000L : store + a + k, n - k);
    return t;
}
void vesa_pixel(int x, int y, int c)
{
    int w, h;
    u32 a;
    u8 *p;
    if (!vesa_size(&w, &h) || x < 0 || x >= w || y < 0 || y >= h)
    {
        return;
    }
    a = (u32)y * w + x;
    p = (int)(a >> 16) == bank ? ram + 0xa0000L + (a & 0xffff) : store + a;
    *p = (u8)(c & 128 ? *p ^ (c & 127) : c);
    vesa_new |= 1 << (a >> 16);
}
static void window(int b)
{
    if (b != bank)
    {
        memcpy(store + bank * BANK, ram + 0xa0000L, BANK);
        memcpy(ram + 0xa0000L, store + b * BANK, BANK);
        bank = b;
    }
    vesa_new |= 1 << b;
}
static int find(int number)
{
    int i;
    for (i = 0; i < MODES && modes[i].number != number; i++)
    {
    }
    return i;
}
static int possible(int i)
{
    u8 *p;
    if (i >= MODES || (vesa_room && !vesa_room(modes[i].w, modes[i].h)))
    {
        return 0;
    }
    if (banks < modes[i].banks)
    {
        if (vmode >= FIRST && vmode < FIRST + MODES)            /* the picture that shows is in there */
        {
            p = realloc(store, modes[i].banks * BANK);
        }
        else
        {
            free(store);
            store = 0;
            banks = 0;
            p = malloc(modes[i].banks * BANK);
        }
        if (!p)
        {
            return 0;
        }
        store = p;
        banks = modes[i].banks;
    }
    return 1;
}
static void clear(u32 a, int n)
{
    while (n--)
    {
        pc_poke(a++, 0);
    }
}
static void about(u32 a)                        /* 4F00: the card */
{
    static const char name[] = "Doze";
    int i, k = 0;
    clear(a, 256);
    for (i = 0; i < 4; i++)
    {
        pc_poke(a + i, "VESA"[i]);
    }
    wrw(a + 4, 0x0102);
    wrw(a + 6, (int)(rDI + 0xe0));              /* the name and the list of modes are in the same block */
    wrw(a + 8, sES);
    wrw(a + 14, (int)(rDI + 0xc0));
    wrw(a + 16, sES);
    wrw(a + 18, 12);                            /* memory, in 64K */
    for (i = 0; i < 5; i++)
    {
        pc_poke(a + 0xe0 + i, name[i]);
    }
    for (i = 0; i < MODES; i++)
    {
        wrw(a + 0xc0 + 2 * k++, modes[i].number);               /* whether there is memory for it turns out when it is chosen */
    }
    wrw(a + 0xc0 + 2 * k, 0xffff);
}
static void mode_info(u32 a, int i)             /* 4F01 */
{
    clear(a, 256);
    wrw(a, 0x1b);                               /* there, all of this is filled in, colour, graphics */
    pc_poke(a + 2, 7);                          /* one window: there, to read, to write */
    wrw(a + 4, 64);
    wrw(a + 6, 64);
    wrw(a + 8, 0xa000);
    wrw(a + 12, STUB);
    wrw(a + 14, 0xf000);
    wrw(a + 16, modes[i].w);
    wrw(a + 18, modes[i].w);
    wrw(a + 20, modes[i].h);
    pc_poke(a + 22, 8);
    pc_poke(a + 23, 16);
    pc_poke(a + 24, 1);
    pc_poke(a + 25, 8);
    pc_poke(a + 26, 1);
    pc_poke(a + 27, 4);                         /* a byte a pixel */
    pc_poke(a + 30, 1);
}
static void done(int ok)
{
    rAX = ok ? 0x004f : 0x014f;
}
void vesa_int(void)                             /* INT 10, AH = 4F */
{
    int i, k, w, h, now = vesa_size(&w, &h);
    u32 a = LIN(sES, rDI);
    switch ((int)rAL)
    {
    case 0:
        about(a);
        done(1);
        return;
    case 1:
        i = find((int)rCX & 0x1ff);
        k = i < MODES;
        if (k)
        {
            mode_info(a, i);
        }
        done(k);
        return;
    case 2:
        i = (int)rBX & 0x1ff;
        if (i < 0x100)
        {
            video_mode((i & 127) | (rBX & 0x8000UL ? 128 : 0));
            done(1);
            return;
        }
        i = find(i);
        if (!possible(i))
        {
            done(0);
            return;
        }
        bank = 0;
        if (!(rBX & 0x8000UL))
        {
            memset(store, 0, modes[i].banks * BANK);
            memset(ram + 0xa0000L, 0, BANK);
        }
        video_mode(FIRST + i);
        vesa_new = 0xffff;
        done(1);
        return;
    case 3:
        rBX = now ? modes[vmode - FIRST].number : vmode;
        done(1);
        return;
    case 5:
        if (!now || rBL)
        {
            done(0);
            return;
        }
        if (rBH == 1)
        {
            rDX = (u32)bank;
            done(1);
            return;
        }
        i = (int)rDX & 0xffff;
        if (i < modes[vmode - FIRST].banks)
        {
            window(i);
            done(1);
            return;
        }
        done(0);
        return;
    case 6:                                     /* the length of a line: as it is */
        if (now)
        {
            rBX = rCX = (u32)w;
            rDX = (u32)h;
        }
        done(now);
        return;
    case 7:                                     /* where the picture begins: at the beginning */
        if (rBL == 1)
        {
            rBX &= 0xff;
            rCX = rDX = 0;
            done(now);
            return;
        }
        done(now && !rCX && !rDX);
        return;
    case 8:                                     /* the palette has 6 bits */
        rBX = (rBX & 0xff) | 0x600;
        done(now);
        return;
    case 9:
        for (i = 0; i < (int)rCX && i < 256; i++, a += 4)
        {
            u8 *c = dac[((int)rDX + i) & 255];
            for (k = 0; k < 3; k++)
            {
                if (rBL == 1)
                {
                    pc_poke(a + 2 - k, c[k]);
                }
                else
                {
                    c[k] = (u8)(pc_peek(a + 2 - k) & 63);
                }
            }
        }
        vdirty = 1;
        done(1);
        return;
    }
    done(0);
}
