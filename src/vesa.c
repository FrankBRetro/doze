/* Doze: a VESA BIOS (VBE 2.0) for the PC: pictures of 256 colours, and with 15, 16 and 32 bits a pixel, up to 1280 x 1024 pixels
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE. Written after the VBE standard

   With a 386 the picture is memory of the PC's own, behind all that it knows of: the linear frame buffer. So drawing there costs
   no more than in any other memory. Without one it is somewhere else. Programs can see it in banks of 64K at A0000, too: one of
   them is there, as plain memory, and when the bank changes the old one is copied back and the new one there. */
#include "doze.h"
#include "pm.h"
#include <string.h>
#include <stdlib.h>

#define BANK 65536L
#define FIRST VESA_MODE         /* our own number for the first one in the table */
#define STUB 0x0388             /* in the BIOS's segment: a program may call this instead of INT 10 to change the bank */
static const struct
{
    u16 number, w, h;
    u8 bits;                    /* 4: planes, as in VGA's modes */
}
modes[] =
{
    { 0x100, 640, 400, 8 }, { 0x101, 640, 480, 8 }, { 0x102, 800, 600, 4 }, { 0x103, 800, 600, 8 }, { 0x105, 1024, 768, 8 }, { 0x107, 1280, 1024, 8 },
    { 0x10d, 320, 200, 15 }, { 0x10e, 320, 200, 16 }, { 0x10f, 320, 200, 32 }, { 0x110, 640, 480, 15 }, { 0x111, 640, 480, 16 }, { 0x112, 640, 480, 32 },
    { 0x113, 800, 600, 15 }, { 0x114, 800, 600, 16 }, { 0x115, 800, 600, 32 }, { 0x116, 1024, 768, 15 }, { 0x117, 1024, 768, 16 }, { 0x118, 1024, 768, 32 },
    { 0x119, 1280, 1024, 15 }, { 0x11a, 1280, 1024, 16 }, { 0x11b, 1280, 1024, 32 }
};
#define MODES ((int)(sizeof modes / sizeof modes[0]))
int (*vesa_room)(int w, int h, int bytes);      /* the program around the PC: can it show this much? */
u8 vesa_new[128];               /* which banks were in the window since the picture was looked at */
u32 vesa_frame;                 /* bytes at the end of ramsize that are the picture's: set before the PC starts */
static u8 *store;
static int banks, bank;         /* how many there is memory for; the one at A0000, -1: none, the program draws into all of it */

static int bytes_of(int i)
{
    return modes[i].bits == 32 ? 4 : modes[i].bits > 8 ? 2 : 1;
}
static u32 size_of(int i)
{
    return (u32)modes[i].w * modes[i].h * bytes_of(i);
}
static int banks_of(int i)
{
    return (int)((size_of(i) + BANK - 1) / BANK);
}
int vesa_bits(void)             /* 0: it is not one of these modes */
{
    return vmode < FIRST || vmode >= FIRST + MODES ? 0 : modes[vmode - FIRST].bits;
}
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
/* what has been drawn into since the last time: with the whole picture in the PC's memory nobody knows */
int vesa_seen(u8 *to, int all)
{
    int i, any = 0;
    for (i = 0; i < 128; i++)
    {
        to[i] = (u8)(vesa_new[i] | all | (bank < 0));
        any |= to[i];
        vesa_new[i] = 0;
    }
    return any;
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
    int w, h, n, k;
    u32 a, v;
    if (!vesa_size(&w, &h) || x < 0 || x >= w || y < 0 || y >= h)
    {
        return;
    }
    n = bytes_of(vmode - FIRST);
    a = ((u32)y * w + x) * n;
    v = (u32)(c & 127);
    if (n > 1)                                  /* the BIOS's letters, in the colour that the number has usually */
    {
        u8 *q = dac[c & 127];
        v = n == 4 ? (u32)q[0] << 18 | (u32)q[1] << 10 | (u32)q[2] << 2 : vesa_bits() == 15 ? (u32)(q[0] >> 1) << 10 | (q[1] >> 1) << 5 | q[2] >> 1 : (u32)(q[0] >> 1) << 11 | q[1] << 5 | q[2] >> 1;
    }
    for (k = 0; k < n; k++, a++, v >>= 8)
    {
        u8 *p = (int)(a >> 16) == bank ? ram + 0xa0000L + (a & 0xffff) : store + a;
        *p = (u8)(c & 128 ? *p ^ v : v);
        vesa_new[a >> 16 & 127] = 1;
    }
}
static void window(int b)
{
    if (b != bank)
    {
        memcpy(store + bank * BANK, ram + 0xa0000L, BANK);
        memcpy(ram + 0xa0000L, store + b * BANK, BANK);
        bank = b;
    }
    vesa_new[b] = 1;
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
    if (i >= MODES || (vesa_room && !vesa_room(modes[i].w, modes[i].h, bytes_of(i))))
    {
        return 0;
    }
    if (modes[i].bits == 4)
    {
        return 1;
    }
    if (vesa_frame)
    {
        store = ram + ramsize - vesa_frame;
        return size_of(i) <= vesa_frame;
    }
    if (modes[i].bits > 8)
    {
        return 0;
    }
    if (banks < banks_of(i))
    {
        if (vesa_bits() == 8)                   /* the picture that shows is in there */
        {
            p = realloc(store, banks_of(i) * BANK);
        }
        else
        {
            free(store);
            store = 0;
            banks = 0;
            p = malloc(banks_of(i) * BANK);
        }
        if (!p)
        {
            return 0;
        }
        store = p;
        banks = banks_of(i);
    }
    return 1;
}
static void wrl(u32 a, u32 v)
{
    wrw(a, (int)(v & 0xffff));
    wrw(a + 2, (int)(v >> 16));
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
    wrw(a + 4, 0x0200);
    wrw(a + 6, (int)(rDI + 0xa0));              /* the name and the list of modes are in the same block */
    wrw(a + 8, sES);
    wrw(a + 14, (int)(rDI + 0xb0));
    wrw(a + 16, sES);
    wrw(a + 18, vesa_frame ? (int)(vesa_frame >> 16) : 12);     /* memory, in 64K */
    for (i = 0; i < 5; i++)
    {
        pc_poke(a + 0xa0 + i, name[i]);
    }
    for (i = 0; i < MODES; i++)
    {
        if (vesa_frame ? modes[i].bits == 4 || size_of(i) <= vesa_frame : modes[i].bits <= 8)
        {
            wrw(a + 0xb0 + 2 * k++, modes[i].number);           /* whether the window has memory for it turns out when it is chosen */
        }
    }
    wrw(a + 0xb0 + 2 * k, 0xffff);
}
static void mode_info(u32 a, int i)             /* 4F01 */
{
    static const u8 field[3][8] = { { 5, 10, 5, 5, 5, 0, 1, 15 }, { 5, 11, 6, 5, 5, 0, 0, 0 }, { 8, 16, 8, 8, 8, 0, 8, 24 } };         /* red, green, blue, the rest: bits, place */
    int bits = modes[i].bits, line = bits == 4 ? modes[i].w / 8 : modes[i].w * bytes_of(i), k;
    clear(a, 256);
    wrw(a, vesa_frame && bits > 4 ? 0x9b : 0x1b);               /* there, all of this is filled in, colour, graphics; a linear picture */
    pc_poke(a + 2, 7);                          /* one window: there, to read, to write */
    wrw(a + 4, 64);
    wrw(a + 6, 64);
    wrw(a + 8, 0xa000);
    wrw(a + 12, STUB);
    wrw(a + 14, 0xf000);
    wrw(a + 16, line);
    wrw(a + 18, modes[i].w);
    wrw(a + 20, modes[i].h);
    pc_poke(a + 22, 8);
    pc_poke(a + 23, 16);
    pc_poke(a + 24, bits == 4 ? 4 : 1);
    pc_poke(a + 25, bits);
    pc_poke(a + 26, 1);
    pc_poke(a + 27, bits == 4 ? 3 : bits == 8 ? 4 : 6);         /* planes, a byte a pixel, colours */
    pc_poke(a + 30, 1);
    if (bits > 8)
    {
        for (k = 0; k < 8; k++)
        {
            pc_poke(a + 31 + k, field[bits == 15 ? 0 : bits == 16 ? 1 : 2][k]);
        }
    }
    if (vesa_frame && bits > 4)
    {
        wrl(a + 40, ramsize - vesa_frame);
    }
}
static int linear;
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
        k = i < MODES && (modes[i].bits <= 8 || size_of(i) <= vesa_frame);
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
        k = (rBX & 0x4000UL) != 0;              /* all of it, and no window */
        if (!possible(i) || (k && (!vesa_frame || modes[i].bits == 4)))
        {
            done(0);
            return;
        }
        if (modes[i].bits != 4)
        {
            bank = k ? -1 : 0;
            if (!(rBX & 0x8000UL))
            {
                memset(store, 0, size_of(i));
                memset(ram + 0xa0000L, 0, BANK);
            }
            else if (!k)
            {
                memcpy(ram + 0xa0000L, store, BANK);
            }
        }
        linear = k;
        video_mode(FIRST + i);
        if (modes[i].bits == 4 && !(rBX & 0x8000UL))
        {
            memset(vplane, 0, 262144L);
        }
        memset(vesa_new, 1, sizeof vesa_new);
        done(1);
        return;
    case 3:
        rBX = now ? modes[vmode - FIRST].number | (linear ? 0x4000 : 0) : vmode;
        done(1);
        return;
    case 5:
        if (!now || rBL || bank < 0 || vesa_bits() == 4)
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
        if (i < banks_of(vmode - FIRST))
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
            rCX = (u32)w;
            rBX = (u32)(vesa_bits() == 4 ? w / 8 : w * bytes_of(vmode - FIRST));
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
