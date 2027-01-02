/* Doze for the Mac (and any other Unix): the PC in real time, in a thread. The Mac's own things are in main.m.
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see ../LICENSE

   This is the whole 486 of sys386.c, as SpriNTtoDOS wants it, compiled for this computer's own processor. Real mode is interp.c's. */
#include "../src/doze.h"
#include "../src/jit.h"
#include "../src/pm.h"
#include "../src/sys.h"
#include "../src/cores.h"
#include "pcrun.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include "../tests/hostdir.h"
#include "../tests/hostcore.h"

/* ---- what the engine wants from the program around it ---- */
u8 *codemap, code_hit;
void code_write(u32 a)
{
    if (!core_me)
    {
        rom_write(a, 1);
    }
}
void ram_changed(u32 a, u32 n)
{
    (void)a;
    (void)n;
}
static FILE *disk, *floppy[2];
static u32 sectors, floppy_size[2];
static pthread_mutex_t disk_lock = PTHREAD_MUTEX_INITIALIZER;
u32 dsk_size(int d)
{
    return d == 0x80 ? sectors : d >= 0 && d < 2 ? floppy_size[d] : 0;
}
int dsk_io(int d, int write, u32 at, int n, u8 *p)
{
    int bad;
    FILE *disk_;
    if (d != 0x80 && (d < 0 || d > 1))
    {
        return 1;
    }
    pthread_mutex_lock(&disk_lock);
    disk_ = d == 0x80 ? disk : floppy[d];
    if (!disk_)
    {
        pthread_mutex_unlock(&disk_lock);
        return 1;
    }
    bad = fseeko(disk_, (off_t)at * 512, SEEK_SET) != 0;
    bad = bad || (write ? fwrite(p, 512, (size_t)n, disk_) : fread(p, 512, (size_t)n, disk_)) != (size_t)n;
    if (write)
    {
        fflush(disk_);
    }
    pthread_mutex_unlock(&disk_lock);
    return bad;
}
int pcrun_floppy(int d, const char *image)
{
    FILE *f = NULL, *was;
    u32 n = 0;
    if (image && *image)
    {
        f = fopen(image, "r+b");
        f = f ? f : fopen(image, "rb");
        if (!f)
        {
            return 0;
        }
        fseeko(f, 0, SEEK_END);
        n = (u32)(ftello(f) / 512);
        if (!n)
        {
            fclose(f);
            return 0;
        }
    }
    pthread_mutex_lock(&disk_lock);
    was = floppy[d & 1];
    floppy[d & 1] = f;
    floppy_size[d & 1] = n;
    pthread_mutex_unlock(&disk_lock);
    if (was)
    {
        fclose(was);
    }
    return 1;
}
void clock_now(int *t)
{
    time_t now = time(NULL);
    struct tm *m = localtime(&now);
    t[0] = m->tm_year + 1900;
    t[1] = m->tm_mon + 1;
    t[2] = m->tm_mday;
    t[3] = m->tm_hour;
    t[4] = m->tm_min;
    t[5] = m->tm_sec;
}
static double seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* ---- sound: what the Sound Blaster plays, until the speaker wants it ---- */
#define RING 16384
static int16_t ring[RING][2];
static atomic_uint ring_in, ring_out;
static _Atomic long ring_rate = 44100;
static void sound_put(const short *f, int n, long rate)
{
    unsigned in = atomic_load(&ring_in), out = atomic_load(&ring_out);
    ring_rate = rate;
    while (n-- > 0 && in - out < RING)
    {
        ring[in % RING][0] = f[0];
        ring[in % RING][1] = f[1];
        f += 2;
        in++;
    }
    atomic_store(&ring_in, in);
}
int pcrun_sound(int16_t *f, int n, double rate)
{
    static double part;
    static int16_t last[2];
    static int playing;
    double step = (double)ring_rate / rate;
    unsigned in = atomic_load(&ring_in), out = atomic_load(&ring_out);
    int i, real = 0;
    if (!playing && in - out < (unsigned)(ring_rate / 20))      /* a bit in advance, or every small delay would be heard */
    {
        memset(f, 0, (size_t)n * 4);
        return 0;
    }
    playing = 1;
    for (i = 0; i < n; i++)
    {
        part += step;
        while (part >= 1)
        {
            part -= 1;
            if (out != in)
            {
                last[0] = ring[out % RING][0];
                last[1] = ring[out % RING][1];
                out++;
                real++;
            }
            else
            {
                last[0] = (int16_t)(last[0] * 15 / 16);
                last[1] = (int16_t)(last[1] * 15 / 16);
                playing = 0;
            }
        }
        f[i * 2] = last[0];
        f[i * 2 + 1] = last[1];
    }
    if (in - out > RING / 2)                    /* the PC's clock is a little faster than the speaker's */
    {
        out = in - RING / 4;
    }
    atomic_store(&ring_out, out);
    return real;
}

/* ---- keys and the mouse ---- */
typedef struct
{
    int what, a, b, c;
} INPUT;
static INPUT line[256];
static int line_in, line_out;
static pthread_mutex_t line_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int want_restart, want_end, is_off;
static void put(int what, int a, int b, int c)
{
    pthread_mutex_lock(&line_lock);
    if (what == 2 && line_in != line_out)       /* movements with the same buttons are one */
    {
        INPUT *l = &line[(line_in - 1) & 255];
        if (l->what == what && l->c == c)
        {
            l->a += a;
            l->b += b;
            pthread_mutex_unlock(&line_lock);
            return;
        }
    }
    if (((line_in + 1) & 255) != line_out)
    {
        INPUT *l = &line[line_in];
        l->what = what;
        l->a = a;
        l->b = b;
        l->c = c;
        line_in = (line_in + 1) & 255;
    }
    pthread_mutex_unlock(&line_lock);
    core_wake(0);
}
void pcrun_key(int scan, int up)
{
    put(1, scan, up, 0);
}
void pcrun_type(int scan, int character)
{
    put(4, scan, character, 0);
}
void pcrun_mouse(int dx, int dy, int buttons)
{
    put(2, dx, dy, buttons);
}
void pcrun_point(int x, int y, int buttons)
{
    put(3, x, y, buttons);
}
void pcrun_restart(void)
{
    want_restart = 1;
    core_wake(0);
}
static void take(void)
{
    static int buttons;
    for (;;)
    {
        INPUT l;
        pthread_mutex_lock(&line_lock);
        if (line_in == line_out)
        {
            pthread_mutex_unlock(&line_lock);
            return;
        }
        l = line[line_out];
        line_out = (line_out + 1) & 255;
        pthread_mutex_unlock(&line_lock);
        switch (l.what)
        {
        case 1:
            if (l.a & 256)
            {
                pc_key(0xe0);
            }
            pc_key((l.a & 127) | (l.b ? 128 : 0));
            break;
        case 4:
            pc_type(l.a & 127, l.b);
            break;
        case 2:
            pc_mouse(l.a, l.b, l.c);
            break;
        case 3:
        {
            int w, h, p;
            vsize(&w, &h, &p);                  /* the mouse's driver counts as it always has: 640 across, and 8 for a line of text */
            pc_mouse_at(w == 320 ? l.a * 2 : l.a, h == 400 && vmode < 8 ? l.b / 2 : l.b);
        }
            if (l.c != buttons)
            {
                buttons = l.c;
                pc_mouse(0, 0, buttons);
            }
            return;                             /* a click is not over before the PC has seen it */
        }
    }
}

/* ---- the first core ---- */
static _Atomic uint64_t ran;
/* up to n instructions. What was done of them */
static long some(long n)
{
    long i = 0;
    while (i < n && !quit_pc)
    {
        int was = 0, k;
        if (sys_again)
        {
            pc_reset();
        }
        if (pm)
        {
            was = 2000 - sys_run(2000);
        }
        else
        {
            do
            {
                if (cpu.fl & 512 && !(was & 31) && (k = pc_int()) >= 0)
                {
                    int_to(k);
                    halted = 0;
                }
                if (halted)
                {
                    break;
                }
                interp();
                was++;
            }
            while (!pm && was < 2000 && !quit_pc && !sys_again);
        }
        i += was;
        hw_ran(was);
        if (halted && !was)
        {
            break;
        }
    }
    return i;
}
static void *machine(void *none)
{
    double last = seconds(), tick = last, idle_from = last;
    (void)none;
    while (!want_end)
    {
        double t = seconds(), dt = t - last;
        long n;
        if (want_restart)
        {
            want_restart = 0;
            quit_pc = 0;
            pm = 0;
            pc_boot();
            full386 = 1;
            last = tick = seconds();
            continue;
        }
        if (quit_pc)
        {
            is_off = 1;
            usleep(20000);
            last = tick = seconds();
            continue;
        }
        is_off = 0;
        last = t;
        if (dt > 0.25)                          /* the computer has slept */
        {
            dt = 0.25;
            tick = t;
        }
        hw_time((u32)(dt * 1193182.0));
        if (t - tick >= 65536 / 1193182.0)
        {
            tick += 65536 / 1193182.0;
            pc_tick();
        }
        take();
        n = some(20000);
        ran += (uint64_t)n;
        if (halted)
        {
            core_sleep(1);
        }
        else if (!pm && idles > 20)             /* a program of DOS asks for a key again and again */
        {
            if (t - idle_from > 0.5)
            {
                core_sleep(4);                  /* a key or the mouse ends it at once */
            }
        }
        else
        {
            idle_from = t;
        }
        idles = 0;
    }
    return NULL;
}

/* ---- the picture ---- */
static uint32_t colour(const u8 *d)
{
    return 0xff000000u | (uint32_t)(d[0] * 255 / 63) << 16 | (uint32_t)(d[1] * 255 / 63) << 8 | (uint32_t)(d[2] * 255 / 63);
}
int pcrun_picture(uint32_t *to, int *pw, int *ph, int all)
{
    static u8 *old;
    static int oldw, oldh, oldmode;
    static u8 oldpal[16], olddac[256][3];
    uint32_t c16[16], c256[256];
    int w, h, p, x, y, i, changed = all, bits = vesa_bits();
    u32 from = vstart;
    if (!ram)
    {
        return 0;
    }
    vsize(&w, &h, &p);
    if (w < 1 || h < 1 || w * h > PCRUN_MOST)
    {
        return 0;
    }
    if (!old && !(old = malloc(PCRUN_MOST * 4)))
    {
        return 0;
    }
    if (w != oldw || h != oldh || vmode != oldmode || memcmp(oldpal, vga_pal, 16) || memcmp(olddac, dac, sizeof olddac))
    {
        oldw = w;
        oldh = h;
        oldmode = vmode;
        memcpy(oldpal, vga_pal, 16);
        memcpy(olddac, dac, sizeof olddac);
        changed = all = 1;
    }
    *pw = w;
    *ph = h;
    for (i = 0; i < 256; i++)
    {
        c256[i] = colour(olddac[i]);
    }
    for (i = 0; i < 16; i++)
    {
        c16[i] = c256[vga_pal[i]];
    }
    if (vmode < 4 || vmode == 7)                /* text */
    {
        int cols = vmode < 2 ? 40 : 80, rows = h / 16;
        const u8 *b = ram + 0x400, *t = ram + (vmode == 7 ? 0xb0000 : 0xb8000) + from * 2;
        int at = b[0x51] * cols + b[0x50], blink = (int)(seconds() * 4) & 1;
        static int oldat = -1;
        if (b[0x61] & 0x20 || !blink)
        {
            at = -1;
        }
        for (y = 0; y < rows; y++)
        {
            for (x = 0; x < cols; x++)
            {
                int k = y * cols + x, ch = t[k * 2], a = t[k * 2 + 1], r;
                if (!all && old[k * 2] == ch && old[k * 2 + 1] == a && k != at && k != oldat)
                {
                    continue;
                }
                old[k * 2] = (u8)ch;
                old[k * 2 + 1] = (u8)a;
                changed = 1;
                for (r = 0; r < 16; r++)
                {
                    int g = k == at && r > 12 && r < 15 ? 255 : font16[ch][r];
                    uint32_t *o = to + (size_t)(y * 16 + r) * w + x * 8, f = c16[a & 15], z = c16[a >> 4 & 7];
                    for (i = 0; i < 8; i++)
                    {
                        o[i] = g >> (7 - i) & 1 ? f : z;
                    }
                }
            }
        }
        oldat = at;
        return changed;
    }
    for (y = 0; y < h; y++)
    {
        static u8 t[1280 * 4 + 8];
        const u8 *s;
        int len;
        uint32_t *o = to + (size_t)y * w;
        if (bits > 8)
        {
            len = w * (bits == 32 ? 4 : 2);
            s = vesa_line((u32)y * (u32)len, len, t);
        }
        else if (bits == 8)
        {
            len = w;
            s = vesa_line((u32)y * w, w, t);
        }
        else if (vmode == 0x13)
        {
            len = w;
            s = ram + 0xa0000 + y * 320;
        }
        else if (vplanar)
        {
            len = w / 2;
            s = vplane + (((from + y * (w >> 3)) & 0xffff) << 2);
        }
        else if (vmode == 0x11)
        {
            len = 80;
            s = ram + 0xa0000 + from + y * 80;
        }
        else                                    /* CGA */
        {
            len = 80;
            s = ram + 0xb8000 + (y & 1) * 0x2000 + (y >> 1) * 80;
        }
        if (!all && !memcmp(old + (size_t)y * w * 4, s, (size_t)len))
        {
            continue;
        }
        memcpy(old + (size_t)y * w * 4, s, (size_t)len);
        s = old + (size_t)y * w * 4;            /* what is shown is what is compared with */
        changed = 1;
        if (bits == 32)
        {
            for (x = 0; x < w; x++, s += 4)
            {
                o[x] = 0xff000000u | (uint32_t)s[2] << 16 | (uint32_t)s[1] << 8 | s[0];
            }
        }
        else if (bits > 8)
        {
            for (x = 0; x < w; x++, s += 2)
            {
                uint32_t v = (uint32_t)(s[0] | s[1] << 8), r, g, b;
                if (bits == 15)
                {
                    v = (v & 0x7fe0) << 1 | (v & 31);
                }
                r = v >> 11 & 31;
                g = v >> 5 & 63;
                b = v & 31;
                o[x] = 0xff000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
            }
        }
        else if (bits == 8 || vmode == 0x13)
        {
            for (x = 0; x < w; x++)
            {
                o[x] = c256[s[x]];
            }
        }
        else if (vplanar)
        {
            for (x = 0; x < w; x++)
            {
                const u8 *q = s + (x >> 3) * 4;
                int b = 7 - (x & 7);
                o[x] = c16[(q[0] >> b & 1) | (q[1] >> b & 1) << 1 | (q[2] >> b & 1) << 2 | (q[3] >> b & 1) << 3];
            }
        }
        else if (vmode == 4 || vmode == 5)
        {
            for (x = 0; x < w; x++)
            {
                int c = s[x >> 2] >> (6 - (x & 3) * 2) & 3;
                static const u8 pal[4] = { 0, 11, 13, 15 };
                o[x] = c256[vga_pal[pal[c]]];
            }
        }
        else
        {
            for (x = 0; x < w; x++)
            {
                o[x] = s[x >> 3] >> (7 - (x & 7)) & 1 ? c16[15] : c16[0];
            }
        }
    }
    return changed;
}

/* ---- begin and end ---- */
static pthread_t thread;
static int running;
int pcrun_make(int megabytes, int cores_)
{
    if (megabytes < 8)
    {
        megabytes = 8;
    }
    if (megabytes > 512)
    {
        megabytes = 512;
    }
    vesa_frame = 0x500000;
    ramsize = RAMSIZE + ((u32)megabytes << 20) + vesa_frame;
    ram = common(ramsize + 65536);
    codemap = calloc(1, ramsize / 8 + 8192);
    vplane = calloc(1, 262144);
    if (!ram || !codemap || !vplane)
    {
        return 0;
    }
    use386 = full386 = 1;
    cpu64 = 1;                                  /* with long mode and SSE2; a system that wants nothing of them does not notice */
    memset(codemap + 0x18000, 1, 0x8000);       /* ROM: see rom_write() */
    conv_kb = 640;
    cores_make(cores_);
    return 1;
}
void pcrun_card(int kind)
{
    snd_kind = kind > 0 && kind < 3 ? (u8)kind : 0;
}
int pcrun_start(const char *image, const char *folder)
{
    disk = fopen(image, "r+b");
    if (!disk)
    {
        disk = fopen(image, "rb");
    }
    if (!disk)
    {
        return 0;
    }
    fseeko(disk, 0, SEEK_END);
    sectors = (u32)(ftello(disk) / 512);
    if (!sectors)
    {
        fclose(disk);
        disk = NULL;
        return 0;
    }
    share[0] = 0;
    if (folder && *folder && strlen(folder) < sizeof share - 2)
    {
        snprintf(share, sizeof share, "%s%s", folder, folder[strlen(folder) - 1] == '/' ? "" : "/");
    }
    snd_put = sound_put;
    pc_init();
    pc_boot();
    running = !pthread_create(&thread, NULL, machine, NULL);
    return running;
}
void pcrun_end(void)
{
    want_end = 1;
    if (running)
    {
        core_wake(0);
        pthread_join(thread, NULL);
        running = 0;
    }
    cores_end();
    if (disk)
    {
        fclose(disk);
        disk = NULL;
    }
}
int pcrun_cores(void)
{
    return cores_n;
}
int pcrun_off(void)
{
    return is_off;
}
double pcrun_mips(void)
{
    static uint64_t was;
    static double then;
    uint64_t n = ran;
    double t = seconds(), r;
    int i;
    for (i = 1; i < cores_n; i++)
    {
        static u32 had[CORES];
        static uint64_t sum[CORES];
        u32 k = cores->ran[i];
        sum[i] += k - had[i];
        had[i] = k;
        n += sum[i];
    }
    r = then && t > then ? (double)(n - was) / (t - then) / 1e6 : 0;
    was = n;
    then = t;
    return r;
}
int pcrun_copy(const char *name)
{
    static u8 b[1 << 20];
    FILE *to = fopen(name, "wb");
    u32 at = 0;
    int good = to != NULL;
    while (good && at < sectors)
    {
        u32 n = sectors - at > sizeof b / 512 ? (u32)(sizeof b / 512) : sectors - at;
        good = !dsk_io(0x80, 0, at, (int)n, b) && fwrite(b, 512, n, to) == n;
        at += n;
    }
    if (to && fclose(to))
    {
        good = 0;
    }
    if (!good && to)
    {
        unlink(name);
    }
    return good;
}
