/* Doze: the program around the PC: clock, keyboard, disks, speaker, and with GEM a window and a menu
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include "jit.h"
#include "pm.h"
#include "sys.h"
#include "cores.h"
#include "app.h"
#include <tos.h>
#include <mintbind.h>
#include <gem.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define VERSION "1.0"
#define PLAIN (NAME | CLOSER | MOVER | FULLER)                  /* all of the PC's screen is in the window */
#define BARS (PLAIN | SIZER | UPARROW | DNARROW | VSLIDE | LFARROW | RTARROW | HSLIDE)
static int kind = PLAIN; static GRECT small_r;       /* small_r: where the window was when it was smaller */
u8 *jit_tabs; extern u16 cpu_type; extern u8 *codemap;
u8 quit, no_gem;
static u8 opt_pause, opt_sound = 1, opt_mine, opt_full; static int opt_mem = 640, opt_ext = 16; static u8 opt_386 = 1, opt_sys; static int opt_cores = 1;
static u8 behind; static int hidden, on_top = 1;          /* hidden: SpriNT shows another workspace */
static int vdi, win, planes, npens, menu_on; static short scr_w, scr_h; static GRECT desk;
static int scroll_x, scroll_y;
static char home[160], disk[3][160], fpath[200], fname[100], title[80], msg[300];       /* disk: A, B, C */
static MFDB from, screen; static short work[60], sys_rgb[16][3]; static int pal_set;

/* ---- the clock ---- */
static long last_t, tick_acc, busy_t; static int chunk = 500, bored;
static int speed;                       /* thousands of instructions a second */
static long sp_n, sp_t;
long now(void) { return in_full ? ticks() : Supexec(ticks); }
void pace_start(void) { last_t = now(); busy_t = last_t; tick_acc = 0; bored = 0; sp_t = last_t; sp_n = 0; speed = 0; }

/* ---- the keyboard: the PC's keys have almost the ST's scan codes ----
   With the key vector (TOS 2 and later, MiNT, SpriNT) or in full screen we see keys pressed and let go, and the
   characters come from the system's own tables. Without it from GEM. */
static u8 ktail, is_down[128], rep_key; static long rep_t; static u8 *ktab[3]; static u8 caps;
extern void *Keytables(void);
static int pc_scan(int s)               /* 0: the PC has no such key. + 256: one that comes with E0 */
{
    static const u8 pad[16] = { 0x45, 0x46, 0x35, 0x37, 0x47, 0x48, 0x49, 0x4b, 0x4c, 0x4d, 0x4f, 0x50, 0x51, 0x52, 0x53, 0x1c };     /* ( ) / * 7 8 9 4 5 6 1 2 3 0 . Enter */
    if (s >= 0x63 && s <= 0x72) return pad[s - 0x63] + (s == 0x65 || s == 0x72 ? 256 : 0);
    if (s == 0x47 || s == 0x48 || s == 0x4b || s == 0x4d || s == 0x50 || s == 0x52 || s == 0x53) return s + 256;
    if (s == 0x60) return 0x56; if (s == 0x62) return 0x57; if (s == 0x61) return 0x4f + 256;   /* Help: F11, Undo: End */
    return s < 0x59 ? s : 0;
}
static int shifted(void) { return is_down[0x2a] || is_down[0x36]; }
static void send(int s, int up)
{
    int c = pc_scan(s), a = 0;
    if (!c) return;
    if (!up && ktab[0] && s < 0x54 && s != 0x3a && !is_down[0x1d] && !is_down[0x38]) { a = ktab[shifted() ? 1 : caps ? 2 : 0][s]; if (a < 32) a = 0; }
    if (c & 256) pc_key(0xe0);
    if (a) pc_type(c & 127, a); else pc_key((c & 127) | (up ? 128 : 0));
}
static void keys_take(void)
{
    long t = now();
    while (ktail != khead)
    {
        int b = kring[ktail++], s = b & 127;
        if (!s) continue;
        if (b & 128) { if (is_down[s]) { is_down[s] = 0; send(s, 1); } if (rep_key == s) rep_key = 0; continue; }
        is_down[s] = 1; if (s == 0x3a) caps ^= 1; send(s, 0); busy_t = t;
        if (s != 0x1d && s != 0x2a && s != 0x36 && s != 0x38 && s != 0x3a) { rep_key = (u8)s; rep_t = t + 90; }
    }
    if (rep_key && t - rep_t >= 0) { if (is_down[rep_key]) send(rep_key, 0); rep_t = t + 12; busy_t = t; }
}
void keys_flush(void)
{
    int i; ktail = khead; rep_key = 0;
    for (i = 1; i < 128; i++) if (is_down[i]) { is_down[i] = 0; send(i, 1); }
}
/* no key vector: GEM's event is all there is */
static void gem_shift(int k)
{
    static const u8 bit[4] = { K_RSHIFT, K_LSHIFT, K_CTRL, K_ALT }, sc[4] = { 0x36, 0x2a, 0x1d, 0x38 }; int i, d;
    for (i = 0; i < 4; i++) { d = (k & bit[i]) != 0; if (d != is_down[sc[i]]) { is_down[sc[i]] = (u8)d; pc_key(sc[i] | (d ? 0 : 128)); } }
}
static void gem_key(int key, int k)
{
    int s = key >> 8 & 255, a = key & 255, c;
    gem_shift(k);
    if (s >= 0x78 && s <= 0x83) { s -= 0x76; a = 0; } else if (s >= 0x54 && s <= 0x5d) s -= 0x19; else if (s == 0x73) s = 0x4b; else if (s == 0x74) s = 0x4d; else if (s == 0x77) s = 0x47;
    c = pc_scan(s); if (!c) return;
    if (c & 256) pc_key(0xe0);
    if (a >= 32 && !(k & (K_CTRL | K_ALT)) && !(c & 256)) pc_type(c & 127, a); else pc_key(c & 127);
    if (c & 256) pc_key(0xe0); pc_key((c & 127) | 128); busy_t = now();
}
static void hook(int on)
{
    static void **vec; void **v;
    if (on)
    {
        v = Kbdvbase(); if (!vec && v) { vec = v - 1; kbd_old = 0; }
    }
    if (!vec) return;
    if (on) { kbd_old = *vec; *vec = kbd_hook; return; }
    for (v = vec; *v != (void *)kbd_hook; v = (void **)*v - 1) if (((long *)*v)[-3] != 0x58425241L) return;     /* XBRA: a later one is before us */
    *v = kbd_old;
}
static long hook_on(void)
{
    u8 *os = *(u8 **)0x4f2L; if (!os || *(u16 *)(os + 2) < 0x200) return 0;     /* TOS 2 and later have it */
    hook(1); return 1;
}
static long hook_off(void) { hook(0); return 0; }
static void killed(long sig) { (void)sig; Supexec(hook_off); cores_close(); Pterm(1); }        /* SIGTERM: without the hook, or the next key is fatal */

/* ---- the speaker: a tone of the sound chip ---- */
static int tone_now;
static void reg(int r, int v) { if (in_full) psg(r, v); else Giaccess(v, r | 128); }
static void tone(int p)
{
    if (p == tone_now) return;
    if (p) { reg(0, p & 255); reg(1, p >> 8); if (!tone_now) { reg(7, 0xfe); reg(8, 12); } } else { reg(8, 0); reg(7, 0xff); }
    tone_now = p;
}
void sound_off(void) { tone(0); }
static void speaker(void)
{
    long d = opt_sound && ((on_top && !hidden) || !opt_pause || behind) ? pc_speaker() : 0;
    d = d * 107 / 1021; if (d > 4095 || (d && d < 8)) d = d > 4095 ? 4095 : 0; tone((int)d);        /* 1193182 Hz / divider = 125000 Hz / period */
}

/* ---- the Sound Blaster: to SpriNTtoMac's U:\DEV\AUDIO, which mixes it with what others play. Without that it is silent ---- */
static short card_buf[1024][2]; static int card_n; static long card_to = -1, card_hz;
static void card_flush(void)
{
    if (card_to > 0 && card_n) Fwrite((int)card_to, (long)card_n * 4, card_buf);
    card_n = 0;
}
static void card(const short *b, int n, long hz)
{
    if (!opt_sound) return;
    if (card_to == -1)
    {
        long k = 6144; card_to = Fopen("U:\\DEV\\AUDIO", 0x101); card_hz = 0;      /* it does not wait */
        if (card_to > 0) Fcntl((int)card_to, (long)&k, 0x4106); else card_to = -2;      /* AUDIO_LENGTH: so many frames may wait */
    }
    if (card_to < 0) return;
    if (hz != card_hz) { long r = hz; card_flush(); Fcntl((int)card_to, (long)&r, 0x4101); card_hz = hz; }      /* AUDIO_RATE */
    while (n) { int k = 1024 - card_n < n ? 1024 - card_n : n; memcpy(card_buf[card_n], b, k * 4L); card_n += k; b += 2 * k; n -= k; if (card_n == 1024) card_flush(); }
}
static void card_off(void) { if (card_to > 0) Fclose((int)card_to); card_to = -1; card_n = 0; }

/* ---- the PC, for about 20 ms. Returns how many ticks of 5 ms it may rest ---- */
int run_a_bit(void)
{
    long t = now(), t0 = t, dt = t - last_t, n = 0; int k, quiet;
    if (dt > 100)                       /* it stood still, behind another workspace perhaps: the clock starts anew */
    {
        keys_flush(); pace_start(); dt = 0;
    }
    last_t = t; tick_acc += dt * 91;    /* 18.2 a second of 200 */
    snd_clock += (u32)dt * 5966UL; snd_put = card;
    if (full386 && dt > 0) hw_time((u32)dt * 5966UL);            /* 1193182 Hz: an operating system may want more than 18.2 */
    if (tick_acc >= 1000) { tick_acc -= 1000; pc_tick(); if (tick_acc > 5000) tick_acc = 5000; }
    keys_take(); idles = 0; quiet = bored > 8 && t - busy_t > 60;
    do
    {
        long a = t; int c = quiet ? chunk >> 2 : chunk; pc_run(c); k = c - (ctx.cyc > 0 ? ctx.cyc : 0); n += k; t = now();
        if (halted && cores_n > 1 && !quit_pc && cores_busy()) { core_sleep(5); t = now(); continue; }        /* another core may want something of this one at once */
        if (halted || quit_pc || quiet) break;          /* nothing going on: a short look is enough */
        if (t - a > 1 && chunk > 200) chunk >>= 1; else if (t == a && chunk < 15000) chunk += chunk >> 1;
    }
    while (t - t0 < 4);
    if (!full386) snd_time(); card_flush(); speaker(); if (quit_pc) quit = 1;
    sp_n += n; if (t - sp_t >= 400) { speed = (int)(sp_n / ((t - sp_t) * 5)); sp_n = 0; sp_t = t; }
    /* asking for a key or for the mouse again and again is all it does, and nothing happens: let others work */
    if (halted || idles * 1500 > n) { if (bored < 100) bored++; } else bored = 0;
    if (kring[0] && ktail != khead) return 0;
    if (halted || (quiet && bored > 8)) { k = (int)((1000 - tick_acc) / 91); return k < 1 || full386 ? 1 : k; }
    return 0;
}

/* ---- disks: files with the sectors one after another ---- */
static int fh[3] = { -1, -1, -1 }; static u32 fsize[3]; static u8 fro[3];
static int unit(int d) { return d == 0x80 ? 2 : d < 2 ? d : -1; }
u32 dsk_size(int d) { int u = unit(d); return u < 0 ? 0 : fsize[u]; }
int dsk_io(int d, int w, u32 l, int n, u8 *p)
{
    int u = unit(d); long z = (long)n * 512;
    if (u < 0 || fh[u] < 0 || (w && fro[u])) return 1;
    if (Fseek((long)l * 512, fh[u], 0) < 0) return 1;
    busy_t = last_t; return (w ? Fwrite(fh[u], z, p) : Fread(fh[u], z, p)) != z;
}
static void disk_out(int u) { if (fh[u] >= 0) Fclose(fh[u]); fh[u] = -1; fsize[u] = 0; }
static int disk_in(int u, const char *name)
{
    long h, z; if (!name[0]) return 0;
    h = Fopen(name, 2); fro[u] = 0; if (h < 0) { h = Fopen(name, 0); fro[u] = 1; } if (h < 0) return 0;
    z = Fseek(0, (int)h, 2); if (z < 512) { Fclose((int)h); return 0; }
    disk_out(u); fh[u] = (int)h; fsize[u] = (u32)z / 512; if (name != disk[u]) strcpy(disk[u], name); return 1;
}
void clock_now(int *t)
{
    int d = Tgetdate(), h = Tgettime();
    t[0] = (d >> 9 & 127) + 1980; t[1] = d >> 5 & 15; t[2] = d & 31; t[3] = h >> 11 & 31; t[4] = h >> 5 & 63; t[5] = (h & 31) * 2;
}

/* ---- the machine we are on ---- */
static long cookies(void)
{
    long *p = *(long **)0x5a0L; int v = 0;
    if (p) for (; p[0]; p += 2)
    {
        if (p[0] == 0x5f435055L) cpu_type = (u16)p[1];  /* _CPU */
        if (p[0] == 0x53707254L) is_sprint = 1;         /* SprT */
        if (p[0] == 0x5f56444fL) v = (int)(p[1] >> 16); /* _VDO */
    }
    video_kind = v;
    if (cpu_type) op_movesr = 0x42c0;                   /* MOVE from SR is privileged there; MOVE from CCR is not */
    cpu020 = cpu_type >= 20; if (cpu020) flush_cache();
    return 0;
}

/* ---- the window ---- */
static int pixel(int pen)               /* VDI colour number -> what is in the screen's memory */
{
    static const u8 p4[16] = { 0, 15, 1, 2, 4, 6, 3, 5, 7, 8, 9, 10, 12, 14, 11, 13 }, p2[4] = { 0, 3, 1, 2 };
    if (planes == 1) return pen & 1; if (planes == 2) return p2[pen & 3];
    if (planes == 4) return p4[pen & 15]; return pen < 16 ? (pen == 1 ? 255 : p4[pen]) : pen == 255 ? 15 : pen;
}
/* GEM's 16 colours become the PC's, or what they were */
static void palette(int on)
{
    int i, c[3]; short r[3];
    if (planes != 4 || (!on && !pal_set)) return;
    for (i = 0; i < 16; i++)
    {
        if (on) { pc_rgb(pixel(i), c); r[0] = (short)(c[0] * 125L / 8); r[1] = (short)(c[1] * 125L / 8); r[2] = (short)(c[2] * 125L / 8); vs_color(vdi, i, r); }
        else vs_color(vdi, i, sys_rgb[i]);
    }
    pal_set = on;
}
static void pens(void)
{
    int i; vpens = npens;
    for (i = 0; i < npens; i++) { vq_color(vdi, i, 0, vrgb[i]); vpix[i] = (u8)pixel(i); }
    vown = (u8)(opt_mine && planes == 4);
}
static u8 *wbuf;
/* VESA's modes: has the window's picture room, and is there a window? */
static int big_picture(int w, int h, int bytes)
{
    static long have = 38400L;
    long n = (long)(w >> 4) * 2 * h;
    u8 *p;
    if (!view_room((long)w * h * bytes))
    {
        return 0;
    }
    if (no_gem || in_full)
    {
        return w <= 640;
    }
    if (n > have)
    {
        p = malloc(n * planes);
        if (!p)
        {
            return 0;
        }
        memcpy(p, wbuf, have * planes);
        wbuf = p;                               /* the first one stays: it is of the program's own memory */
        have = n;
        vbuf = wbuf;
        from.fd_addr = wbuf;
    }
    return 1;
}
static void window_picture(void)
{
    vplanes = planes; vline = (long)(pw >> 4) * 2 * planes; vbuf = wbuf; vsmall = 0; pens(); view_size(); vline = (long)(pw >> 4) * 2 * planes; vdirty = 1;
    from.fd_addr = vbuf; from.fd_w = (short)pw; from.fd_h = (short)ph; from.fd_wdwidth = (short)(pw >> 4); from.fd_stand = 0; from.fd_nplanes = (short)planes;
}
static void inside(GRECT *r) { wind_rect(win, WF_WORKXYWH, r); }
static void sliders(void)
{
    GRECT r; int mx, my; inside(&r); mx = pw - r.w; my = ph - r.h; if (mx < 0) mx = 0; if (my < 0) my = 0;
    if (scroll_x > mx) scroll_x = mx; if (scroll_y > my) scroll_y = my; if (scroll_x < 0) scroll_x = 0; if (scroll_y < 0) scroll_y = 0;
    if (kind == PLAIN) return;
    wind_set(win, WF_VSLSIZE, my ? (int)(r.h * 1000L / ph) : 1000, 0, 0, 0); wind_set(win, WF_VSLIDE, my ? (int)(scroll_y * 1000L / my) : 0, 0, 0, 0);
    wind_set(win, WF_HSLSIZE, mx ? (int)(r.w * 1000L / pw) : 1000, 0, 0, 0); wind_set(win, WF_HSLIDE, mx ? (int)(scroll_x * 1000L / mx) : 0, 0, 0, 0);
}
/* where the picture's corner is on the screen */
static void corner(const GRECT *in, int *x, int *y) { *x = in->x - scroll_x + (in->w > pw ? (in->w - pw) / 2 : 0); *y = in->y - scroll_y + (in->h > ph ? (in->h - ph) / 2 : 0); }
/* shows a part of the picture, in the window's visible rectangles only */
static void blit(const GRECT *area)
{
    GRECT in, r, s; short p[8]; int ox, oy;
    if (!win) return;
    wind_update(BEG_UPDATE);
    inside(&in); corner(&in, &ox, &oy);
    wind_rect(win, WF_FIRSTXYWH, &r);
    while (r.w && r.h)
    {
        if (rc_intersect(area, &r) && rc_intersect(&desk, &r) && rc_intersect(&in, &r))
        {
            s.x = (short)ox; s.y = (short)oy; s.w = (short)pw; s.h = (short)ph;
            if (rc_intersect(&r, &s))
            {
                p[4] = s.x; p[5] = s.y; p[6] = (short)(s.x + s.w - 1); p[7] = (short)(s.y + s.h - 1);
                p[0] = (short)(p[4] - ox); p[1] = (short)(p[5] - oy); p[2] = (short)(p[6] - ox); p[3] = (short)(p[7] - oy);
                vs_clip(vdi, 1, &r); vro_cpyfm(vdi, 3, p, &from, &screen);
            }
            if (in.w > pw || in.h > ph)                 /* around it: black */
            {
                GRECT b; int k;
                vsf_interior(vdi, 1); vsf_color(vdi, 1); vswr_mode(vdi, 1); vs_clip(vdi, 1, &r);
                for (k = 0; k < 4; k++)
                {
                    b = in;
                    if (k == 0) b.h = (short)(oy - in.y); else if (k == 1) { b.y = (short)(oy + ph); b.h = (short)(in.y + in.h - b.y); }
                    else { b.y = (short)oy; b.h = (short)ph; if (k == 2) b.w = (short)(ox - in.x); else { b.x = (short)(ox + pw); b.w = (short)(in.x + in.w - b.x); } }
                    if (b.w > 0 && b.h > 0 && rc_intersect(&r, &b)) vr_recfl(vdi, &b);
                }
            }
        }
        wind_rect(win, WF_NEXTXYWH, &r);
    }
    wind_update(END_UPDATE);
}
/* a window for w x h of the picture, as far as the desktop has room. Returns which gadgets it needs */
static int outer(int w, int h, GRECT *r)
{
    GRECT a; int k = w >= pw && h >= ph ? PLAIN : BARS;
    a.x = (short)((desk.x + (desk.w - w) / 2 + 8) & ~15); a.y = (short)(desk.y + 20); a.w = (short)w; a.h = (short)h; wind_calc(WC_BORDER, k, &a, r);
    if (k == PLAIN && (r->w > desk.w || r->h > desk.h)) { k = BARS; wind_calc(WC_BORDER, k, &a, r); }
    if (r->w > desk.w) r->w = desk.w; if (r->h > desk.h) r->h = desk.h;
    r->y = (short)(desk.y + (desk.h - r->h) / 2); if (r->x < desk.x || r->x + r->w > desk.x + desk.w) r->x = (short)(desk.x + (desk.w - r->w) / 2);
    if (r->x < desk.x) r->x = desk.x;
    return k;
}
static void name(void);
static void top(int on);
/* the window at r, with these gadgets: GEM can only give others to a new window */
static void place(int k, const GRECT *r)
{
    if (k != kind)
    {
        int old = win, h = wind_create(k, &desk);
        if (h >= 0)
        {
            win = h; kind = k; title[0] = 0; name(); wind_open(win, r); wind_close(old); wind_delete(old); if (!on_top) top(1);
            sliders(); return;
        }
        if (kind == PLAIN) { outer(pw, ph, &small_r); return; }         /* no window left: it stays as it is */
    }
    wind_set(win, WF_CURRXYWH, r->x, r->y, r->w, r->h); sliders();
}
static void show(void)
{
    GRECT in, a; int i, ox, oy, ow = pw, oh = ph;
    if (vdirty)
    {
        view_size();
        if (pw != ow || ph != oh)                       /* another mode of the PC, another size */
        {
            GRECT r; window_picture(); scroll_x = scroll_y = 0; small_r.w = 0; i = outer(pw, ph, &r); place(i, &r);
        }
        if (pal_set || (vown && on_top)) palette(1);
    }
    view_draw(!on_top || (int)(now() >> 6 & 1)); if (!nbands) return;
    inside(&in); corner(&in, &ox, &oy);
    if (nbands == 1 && band[0][0] == 0 && band[0][1] == ph - 1) { blit(&in); return; }
    for (i = 0; i < nbands; i++) { a.x = (short)ox; a.y = (short)(oy + band[i][0]); a.w = (short)pw; a.h = (short)(band[i][1] - band[i][0] + 1); blit(&a); }
}

/* ---- the mouse: in the window the PC's pointer is where GEM's is ---- */
static int form_off, mine, left_x = -1, left_y;
static void pointer(int off)            /* a PC program in graphics draws one itself: GEM's is a single dot then */
{
    static short dot[37]; if (off == form_off) return;
    if (!dot[2]) { dot[2] = 1; dot[4] = 1; dot[5] = (short)0x8000; dot[21] = (short)0x8000; }
    form_off = off; if (off) graf_mouse(255, dot); else graf_mouse(ARROW, 0);
}
static void button(short *x, short *y, short *b)         /* vq_mouse */
{
    short at[2], now_[1]; at[0] = *x; at[1] = *y; now_[0] = *b;
    vdi_call(vdi, 124, 0, 0, 0, 0, 0, at, 1, now_, 1); *x = at[0]; *y = at[1]; *b = now_[0];
}
/* is a press here for this window? Not if another one is there, or if a dialog of another program has the mouse */
static int ours(int x, int y)
{
    if (wind_find(x, y) != win) return 0;
    if (!is_sprint) return 1;
    if (!wind_update(BEG_MCTRL | 0x100)) return 0;
    wind_update(END_MCTRL); return 1;
}
static void mouse(int x, int y, int b)
{
    GRECT in; int ox, oy, over, k, px_, py_, seen;
    if (!on_top || hidden) { pointer(0); return; }
    inside(&in); over = x >= in.x && y >= in.y && x < in.x + in.w && y < in.y + in.h;
    if (!b) mine = 0; else if (!mine) mine = over && ours(x, y) ? 1 : 2;               /* a button that was pressed elsewhere is not the PC's */
    seen = pc_pointer(&px_, &py_); pointer(over && vmode > 3 && vmode != 7 && !seen && pc_mouse_used());
    k = mine == 1 ? b & 3 : 0;
    if (over || mine == 1)
    {
        corner(&in, &ox, &oy); ox = x - ox; oy = y - oy; if (pw == 320) ox *= 2; if (ph == 400 && vmode < 8) oy >>= 1;
        if (ox < 0) ox = 0; if (oy < 0) oy = 0; if (ox != left_x || oy != left_y) busy_t = last_t; left_x = ox; left_y = oy;
        pc_mouse_at(ox, oy);
    }
    { static int was; if (k != was) { was = k; busy_t = last_t; pc_mouse(0, 0, k); } }
}

/* ---- the menu, made by hand: no resource file ---- */
enum { M_ABOUT, M_DISKC, M_DISKA, M_DISKB, M_DISKD, M_OUTA, M_OUTB, M_QUIT, M_RESET, M_COLD, M_SLEEP, M_640, M_512, M_386, M_SYS, M_C1, M_C2, M_C3, M_C4, M_FULL, M_PAUSE, M_SOUND, M_COLOUR, M_EXACT, M_START, M_COUNT };
static OBJECT menu[70]; static short item_ob[M_COUNT]; static int mobs;
static int mob(int parent, int type, long spec, int x, int y, int w, int h)
{
    OBJECT *o = &menu[mobs], *p; int n = mobs++;
    o->ob_next = -1; o->ob_head = o->ob_tail = -1; o->ob_type = (unsigned short)type; o->ob_flags = 0; o->ob_state = 0; o->ob_spec = spec; o->ob_x = (short)x; o->ob_y = (short)y; o->ob_width = (short)w; o->ob_height = (short)h;
    if (parent >= 0)
    {
        p = &menu[parent]; o->ob_next = (short)parent;
        if (p->ob_head < 0) p->ob_head = (short)n; else menu[p->ob_tail].ob_next = (short)n;
        p->ob_tail = (short)n;
    }
    return n;
}
static void make_menu(void)
{
    static const char *const titles[] = { " Desk ", " File ", " PC ", " Options " };
    static const char *const items[4][16] = {
        { "  About Doze...       ", "---------------------", "  1", "  2", "  3", "  4", "  5", "  6", 0 },
        { "  Hard disk C...          ", "  Floppy disk A...    ^\7O ", "  Floppy disk B...        ", "  Folder for D...         ", "--------------------------", "  Take disk A out         ", "  Take disk B out         ", "--------------------------", "  Quit                ^\7Q ", 0 },
        { "  Restart             ^\7R ", "  Switch off and on       ", "  Sleep              ^\7F9 ", "--------------------------", "  640 KB of memory        ", "  512 KB of memory        ", "--------------------------", "  386 with DPMI           ", "  386, the whole machine  ", "--------------------------", "  1 processor             ", "  2 processors            ", "  3 processors            ", "  4 processors            ", 0 },
        { "  Full screen         ^\7F ", "--------------------------", "  Pause in background     ", "  Sound                   ", "  PC's colours            ", "  Exact flags             ", "--------------------------", "  Start in full screen    ", 0 } };
    static const signed char ids[4][16] = { { M_ABOUT, -1, -1, -1, -1, -1, -1, -1 }, { M_DISKC, M_DISKA, M_DISKB, M_DISKD, -1, M_OUTA, M_OUTB, -1, M_QUIT }, { M_RESET, M_COLD, M_SLEEP, -1, M_640, M_512, -1, M_386, M_SYS, -1, M_C1, M_C2, M_C3, M_C4 }, { M_FULL, -1, M_PAUSE, M_SOUND, M_COLOUR, M_EXACT, -1, M_START } };
    short cw, ch, bw, bh; int bar, act, scr, t, i, x, k, box, n, tx[4];
    graf_handle(&cw, &ch, &bw, &bh);
    mob(-1, G_IBOX, 0, 0, 0, scr_w, scr_h);
    bar = mob(0, G_BOX, 0x1100, 0, 0, scr_w, bh + (scr_h < 300 ? 0 : 1)); act = mob(bar, G_IBOX, 0, 2 * cw, 0, 0, bh + 1);
    for (t = 0, x = 0; t < 4; t++) { k = (int)strlen(titles[t]) * cw; tx[t] = x; mob(act, G_TITLE, (long)titles[t], x, 0, k, bh); x += k; }
    menu[act].ob_width = (short)x;
    scr = mob(0, G_IBOX, 0, 0, bh + 1, scr_w, scr_h - bh - 1);
    for (t = 0; t < 4; t++)
    {
        for (n = 0; items[t][n]; n++) ;
        k = (int)strlen(items[t][0]) * cw; i = 2 * cw + tx[t]; if (i + k > scr_w - 4) i = scr_w - 4 - k;
        box = mob(scr, G_BOX, 0xff1100L, i, 0, k, n * ch);
        for (i = 0; i < n; i++)
        {
            k = mob(box, G_STRING, (long)items[t][i], 0, i * ch, menu[box].ob_width, ch);
            if (items[t][i][0] == '-') menu[k].ob_state = OS_DISABLED;
            if (ids[t][i] >= 0) item_ob[ids[t][i]] = (short)k;
        }
    }
    menu[mobs - 1].ob_flags = OF_LASTOB;
}
static void check(int id, int on) { menu_icheck(menu, item_ob[id], on); }
static void allow(int id, int on) { menu_ienable(menu, item_ob[id], on); }
static u8 asleep, behind;               /* Control-Alternate-F9: it stands still until that comes again, or full screen or a restart; after F10 it runs on while other windows are in front */
static void marks(void)
{
    check(M_SLEEP, asleep); check(M_640, opt_mem == 640); check(M_512, opt_mem == 512); check(M_386, use386 && !full386); check(M_SYS, full386); { int i; for (i = 0; i < 4; i++) { check(M_C1 + i, opt_cores == i + 1); allow(M_C1 + i, i == 0 || (full386 && is_sprint)); } } check(M_PAUSE, opt_pause); check(M_SOUND, opt_sound); check(M_COLOUR, opt_mine); check(M_EXACT, opt_exact); check(M_START, opt_full);
    allow(M_OUTA, fh[0] >= 0); allow(M_OUTB, fh[1] >= 0); allow(M_COLOUR, planes == 4);
}
static void name(void)
{
    static char t[80];
    if (asleep) strcpy(t, " Doze (asleep: ^\7F9 wakes it) "); else if (opt_pause && !behind && (!on_top || hidden)) strcpy(t, " Doze (paused) "); else if (bored > 8 || speed <= 0) strcpy(t, " Doze "); else if (speed < 1000) sprintf(t, " Doze: 0.%02d MIPS ", speed / 10); else sprintf(t, " Doze: %d.%d MIPS ", speed / 1000, speed / 100 % 10);
    if (win && strcmp(t, title)) { strcpy(title, t); wind_str(win, WF_NAME, title); }
}

/* ---- settings: DOZE.INF, plain text beside the program ---- */
static void inf_name(char *b) { sprintf(b, "%sDOZE.INF", home); }
static int load_inf(void)
{
    char b[180]; int h; long n; char *s; static char t[1000];
    inf_name(b); h = (int)Fopen(b, 0); if (h < 0) return 0;
    n = Fread(h, 999L, t); Fclose(h); if (n < 0) return 0; t[n] = 0;
    for (s = strtok(t, "\r\n"); s; s = strtok(0, "\r\n"))
    {
        char *v = strchr(s, '='); int k; if (!v) continue; *v++ = 0; k = atoi(v); if (strlen(v) > 150) continue;
        if (!strcmp(s, "a")) strcpy(disk[0], v); else if (!strcmp(s, "b")) strcpy(disk[1], v); else if (!strcmp(s, "c")) strcpy(disk[2], v); else if (!strcmp(s, "d")) strcpy(share, v); else if (!strcmp(s, "path")) strcpy(fpath, v);
        else if (!strcmp(s, "memory")) opt_mem = k == 512 ? 512 : 640; else if (!strcmp(s, "cpu")) opt_386 = (u8)(k != 286); else if (!strcmp(s, "machine")) opt_sys = (u8)(k != 0); else if (!strcmp(s, "cores")) opt_cores = k < 1 ? 1 : k > CORES ? CORES : k; else if (!strcmp(s, "card")) snd_kind = (u8)(k > 0 && k < 3 ? k : 0); else if (!strcmp(s, "extended")) opt_ext = k < 1 ? 1 : k > 128 ? 128 : k; else if (!strcmp(s, "rest")) opt_pause = (u8)k; else if (!strcmp(s, "sound")) opt_sound = (u8)k; else if (!strcmp(s, "colours")) opt_mine = (u8)k; else if (!strcmp(s, "full")) opt_full = (u8)k;
    }
    return 1;
}
static void save_inf(void)
{
    char b[180]; int h; static char t[1000];
    inf_name(b); h = (int)Fcreate(b, 0); if (h < 0) return;
    sprintf(t, "a=%s\r\nb=%s\r\nc=%s\r\nd=%s\r\nmemory=%d\r\ncpu=%d\r\nmachine=%d\r\ncores=%d\r\nextended=%d\r\nrest=%d\r\nsound=%d\r\ncard=%d\r\ncolours=%d\r\nfull=%d\r\npath=%s\r\n", fh[0] < 0 ? "" : disk[0], fh[1] < 0 ? "" : disk[1], disk[2], share, opt_mem, opt_386 ? 386 : 286, opt_sys, opt_cores, opt_ext, opt_pause, opt_sound, snd_kind, opt_mine, opt_full, fpath);
    Fwrite(h, (long)strlen(t), t); Fclose(h);
}

/* ---- commands ---- */
static int folder_wanted(void)
{
    return share[0] && strcmp(share, "-");
}
static void say(const char *s) { pointer(0); graf_mouse(ARROW, 0); sprintf(msg, "[1][%s][  OK  ]", s); form_alert(1, msg); }
static void start_cores(void)
{
    static char name[180];
    if (opt_cores > 1 && full386 && is_sprint)  /* when the PC is switched on, and then they stay */
    {
        sprintf(name, "%sDOZE.PRG", home);
        cores_open(opt_cores, name);
    }
}
static void restart(void) { asleep = 0; conv_kb = (u16)opt_mem; quit_pc = 0; use386 = opt_386 && can386; full386 = use386 && opt_sys; start_cores(); pm = 0; jit_flush(); pc_boot(); vdirty = 1; }
static int pick(const char *what, char *out)            /* the file selector; fpath keeps the folder */
{
    short ok = 0; char *s; int r;
    if (!fpath[0]) sprintf(fpath, "%s*.*", home);
    sound_off(); pointer(0); r = fsel_exinput(fpath, fname, &ok, what); pace_start(); if (!r || !ok || !fname[0]) return 0;
    if (strlen(fpath) + strlen(fname) > 150) return 0;
    strcpy(out, fpath); s = strrchr(out, '\\'); if (!s) s = strrchr(out, ':'); if (s) s[1] = 0; else out[0] = 0;
    strcat(out, fname); return 1;
}
static void choose(int u)
{
    static const char *const t[3] = { "Disk image for drive A", "Disk image for drive B", "Hard disk image for C" }; static char f[300];
    if (!pick(t[u], f)) return;
    if (u == 2 && form_alert(2, "[2][The PC starts again with|the other hard disk.][  OK  | Cancel ]") != 1) return;
    if (!disk_in(u, f)) { say("This file cannot be used|as a disk."); return; }
    if (fro[u]) say("The file is read-only:|the PC cannot write to it.");
    if (u == 2) restart();
}
/* ---- drive D: a folder ---- */
static void no_folder(void)
{
    strcpy(share, "-");                         /* DOZE.INF keeps it: not DRIVE_D either */
}
static void choose_folder(void)
{
    static char f[300];
    char *s;
    if (folder_wanted())
    {
        switch (form_alert(1, "[2][The PC has a folder of yours|as its drive D.][Another|None|Cancel]"))
        {
        case 2:
            no_folder();
            save_inf();
            restart();
            return;
        case 3:
            return;
        }
    }
    strcpy(fname, "X");                         /* OK with no name is no answer for us */
    if (!pick("Open the folder for D, then OK", f))
    {
        fname[0] = 0;
        return;
    }
    fname[0] = 0;
    s = strrchr(f, '\\');
    if (!s || s - f > 120)
    {
        say("This folder cannot be used.");
        return;
    }
    s[1] = 0;
    strcpy(share, f);
    save_inf();
    restart();
}
/* The key that asked for full screen must be up before the keyboard is ours: the system would not see it let go and
   repeat it for ever, and SpriNT's AES would be woken by that all the time and leave no processor for us. */
static void let_go(void)
{
    long t = now();
    while (hook_alive && now() - t < 200)
    {
        if (kring[(u8)(khead - 1)] & 0x80) break;
        evnt_timer(20);
    }
}
static void full(void)
{
    int r; u8 k = kbd_on;
    if (pw > 640)
    {
        say("Full screen shows up to|640 x 480 pixels.");
        return;
    }
    sound_off(); let_go(); pointer(0); palette(0); keys_flush(); kbd_on = 0;
    if (!is_sprint) { wind_update(BEG_UPDATE); graf_mouse(M_OFF, 0); }  /* with a workspace of its own nothing is locked: the others go on */
    asleep = behind = 0; r = full_run();
    if (!r) { asleep = leave_full == LEFT_ASLEEP; behind = leave_full == LEFT_BEHIND; if (leave_full == LEFT_END) quit = 1; }
    if (!is_sprint) { graf_mouse(M_ON, 0); wind_update(END_UPDATE); }
    if (r == -1) say("Full screen is not possible|on this screen."); else if (r == -2) say("There is not enough memory|for full screen.");
    while (Cconis()) Crawcin();
    window_picture(); if (vown && on_top) palette(1);
    keys_flush(); kbd_on = k; pace_start(); show(); { GRECT q; inside(&q); blit(&q); } marks(); name();
}
static void command(int id)
{
    int k;
    switch (id)
    {
    case M_ABOUT: sound_off(); say("Doze " VERSION ", a PC with a 286 or 386|(C) 2026 Francis C Bullen|Free software: GPL 2 or later|FreeDOS and OpenGEM: see README"); break;
    case M_DISKC: choose(2); break; case M_DISKA: choose(0); break; case M_DISKB: choose(1); break; case M_DISKD: choose_folder(); break;
    case M_OUTA: disk_out(0); break; case M_OUTB: disk_out(1); break;
    case M_QUIT: quit = 1; break;
    case M_RESET: case M_COLD: restart(); break;
    case M_640: case M_512: opt_mem = id == M_640 ? 640 : 512; restart(); break;
    case M_FULL: full(); break;
    case M_PAUSE: opt_pause ^= 1; behind = 0; save_inf(); break;
    case M_SLEEP: sound_off(); keys_flush(); asleep ^= 1; break;
    case M_SOUND: sound_off(); card_off(); opt_sound ^= 1; break;
    case M_COLOUR: opt_mine ^= 1; palette(0); pens(); vdirty = 1; break;
    case M_386: case M_SYS:
        if (!can386 && !opt_386) { opt_386 = 1; opt_sys = id == M_SYS; say("The 386 is there when|Doze is started again."); break; }
        if (!can386) { say("The 386 needs a 68020 or better|and about 8 MB of free memory."); break; }
        if (opt_386 && opt_sys == (id == M_SYS)) opt_386 = 0; else { opt_386 = 1; opt_sys = id == M_SYS; }
        restart(); break;
    case M_C1: case M_C2: case M_C3: case M_C4:
        k = id - M_C1 + 1;
        if (k == opt_cores) break;
        opt_cores = k;
        if (cores) cores_close();
        restart(); break;
    case M_EXACT: opt_exact ^= 1; jit_flush(); if (can386) jit3_flush(); break;
    case M_START: opt_full ^= 1; break;
    }
    marks(); name(); pace_start();
}
static void top(int on)
{
    if (on == on_top) return;
    on_top = on; on = on && !hidden; keys_flush(); kbd_on = (u8)on; if (vown) palette(on);
    if (!on) { sound_off(); pointer(0); } else pace_start();
    name();
}
/* SpriNT: is the workspace with the window the one that is shown? If not, it is like a window in the background. */
static void look(void)
{
    short n, own, shown, first; int h, t = on_top;
    if (!is_sprint || !appl_getinfo(0x5753, &n, &own, &shown, &first)) return;
    h = own != shown; if (h == hidden) return;
    hidden = h; on_top = !(t && !h); top(t); on_top = t; name();
    if (!h) { GRECT r; inside(&r); blit(&r); }
}
static void message(short *m)
{
    GRECT r, w; int i;
    if (m[0] >= 20 && m[0] < 40 && m[3] != win) return;
    switch (m[0])
    {
    case MN_SELECTED:
        for (i = 0; i < M_COUNT; i++) if (item_ob[i] == m[4]) { menu_tnormal(menu, m[3], 1); command(i); return; }
        menu_tnormal(menu, m[3], 1); break;
    case WM_REDRAW: r.x = m[4]; r.y = m[5]; r.w = m[6]; r.h = m[7]; blit(&r); break;
    case WM_TOPPED: wind_set(win, WF_TOP, win, 0, 0, 0); if (!on_top) behind = 0; top(1); break;
    case WM_NEWTOP: case WM_ONTOP: if (!on_top) behind = 0; top(1); break;
    case WM_UNTOPPED: top(0); break;
    case WM_BOTTOMED: wind_set(win, WF_BOTTOM, 0, 0, 0, 0); top(0); break;
    case WM_CLOSED: quit = 1; break;
    case WM_MOVED: case WM_SIZED:
        r.x = m[4]; r.y = m[5]; r.w = m[6]; r.h = m[7]; i = kind;
        if (m[0] == WM_SIZED) { wind_calc(WC_WORK, PLAIN, &r, &w); i = w.w >= pw && w.h >= ph ? PLAIN : BARS; }
        wind_calc(WC_WORK, i, &r, &w);
        if (planes <= 8) w.x = (short)((w.x + 8) & ~15);                /* even words: the blits are much faster */
        if (w.w > pw) w.w = (short)pw; if (w.h > ph) w.h = (short)ph;
        wind_calc(WC_BORDER, i, &w, &r); if (r.y < desk.y) r.y = desk.y;
        place(i, &r); if (m[0] == WM_SIZED) { inside(&r); blit(&r); } break;
    case WM_FULLED:
        wind_rect(win, WF_CURRXYWH, &r); i = outer(pw, ph, &w);
        if (r.w == w.w && r.h == w.h)                                   /* it is: smaller, as it was or three quarters */
        {
            if (!small_r.w) outer((pw * 3 / 4) & ~15, ph * 3 / 4, &small_r);
            w = small_r; i = BARS;
        }
        else small_r = r;
        place(i, &w); inside(&r); blit(&r); break;
    case WM_ARROWED:
        inside(&r); i = m[4] & 7; scroll_y += i == WA_UPPAGE ? -r.h : i == WA_DNPAGE ? r.h : i == WA_UPLINE ? -16 : i == WA_DNLINE ? 16 : 0;
        scroll_x += i == WA_LFPAGE ? -r.w : i == WA_RTPAGE ? r.w : i == WA_LFLINE ? -16 : i == WA_RTLINE ? 16 : 0; scroll_x &= ~15; sliders(); blit(&r); break;
    case WM_VSLID: inside(&r); scroll_y = (int)(m[4] * (long)(ph - r.h) / 1000); sliders(); blit(&r); break;
    case WM_HSLID: inside(&r); scroll_x = (int)(m[4] * (long)(pw - r.w) / 1000) & ~15; sliders(); blit(&r); break;
    case AP_TERM: quit = 1; break;
    }
}
/* Control + Alternate + a letter: all others are the PC's */
static int shortcut(int key, int shift)
{
    int s = key >> 8 & 255; if ((shift & (K_CTRL | K_ALT)) != (K_CTRL | K_ALT)) return 0;
    switch (s) { case 0x18: s = M_DISKA; break; case 0x10: s = M_QUIT; break; case 0x13: s = M_RESET; break; case 0x21: case 0x44: s = M_FULL; break; case 0x43: s = M_SLEEP; break; default: return 0; }
    keys_flush(); command(s); return 1;
}
static void loop(void)
{
    short m[8], x, y, b = 0, k, key, n; int e, rest = 0, count = 0; long t, drawn = 0;
    pace_start();
    while (!quit)
    {
        int run = !asleep && ((on_top && !hidden) || !opt_pause || behind);
        e = evnt_multi(MU_KEYBD | MU_MESAG | (b ? 0 : MU_BUTTON) | (run || hidden ? MU_TIMER : 0), 0x101, 3, 0, 0, 0, 0, 0, m, run ? rest * 5L : 300L, &x, &y, &b, &k, &key, &n);
        if (e & MU_MESAG) { message(m); if (!mine && (m[0] == MN_SELECTED || m[0] == WM_TOPPED)) mine = 2; continue; }           /* that click was GEM's */
        if (e & MU_KEYBD) { if (shortcut(key, k)) continue; if (!hook_alive) gem_key(key, k); }
        if (!run) { if (hidden) look(); continue; }
        if (!hook_alive) gem_shift(k);
        /* the button as it is now, from the VDI: the AES keeps a click back until it knows that there is no second one, and makes one of two */
        button(&x, &y, &b); mouse(x, y, b); rest = run_a_bit(); t = now();
        if (rest > 2) rest = 2;                         /* the mouse is looked at 100 times a second */
        if (t - drawn >= 8 && !hidden) { drawn = t; show(); if (nbands) busy_t = t; }
        if (++count >= 40) { count = 0; name(); look(); }
    }
}

/* ---- the beginning ---- */
static void *want(long n) { long p = Mxalloc(n, 3); if (p > 0) return (void *)p; return p == -32 || !p ? Malloc(n) : 0; }      /* fast memory first, if there is a choice */
static int memory(void)
{
    long most = Mxalloc(-1L, 3), ext = (long)opt_ext << 20;
    if (most <= 0) most = (long)Malloc(-1L);
    while (ext > 1L << 20 && ext + ext / 4 + 5000000L > most) ext >>= 1;                /* half of it, and so on, if there is not enough */
    if (!opt_386 || !cpu020 || ext + ext / 4 + 5000000L > most) ext = 0;
    if (ext)                                    /* VESA's pictures: 1280 x 1024 or 1024 x 768 with 32 bits */
    {
        long left = most - (ext + ext / 4 + 5000000L);
        vesa_frame = left > 0x500000L ? 0x500000UL : left > 0x300000L ? 0x300000UL : 0;
    }
    if (!pc_memory(want, ext) || !view_init()) return 0;
    if (win >= 0 && planes) { wbuf = want(38400L * planes); if (!wbuf) return 0; }
    most = Mxalloc(-1L, 3); if (most <= 0) most = (long)Malloc(-1L);
    jit_size = most - (planes ? 100000L : 200000L); if (jit_size > 800000L) jit_size = 800000L; if (jit_size < 80000L) return 0;
    jit_buf = want(jit_size); return jit_buf != 0;
}
/* Fattrib() says "not there" of every folder before TOS 4 */
static int is_folder(const char *name)
{
    static char dta[44];
    long was = Fgetdta(), r;
    Fsetdta(dta);
    r = Fsfirst(name, 0x10);
    Fsetdta((void *)was);
    return r >= 0 && dta[21] & 0x10;
}
/* DOZE.INF names a folder, or there is one with the name DRIVE_D beside Doze */
static void drive_d(void)
{
    char f[200];
    int n;
    if (!share[0])
    {
        sprintf(f, "%sDRIVE_D", home);
        if (is_folder(f))
        {
            strcpy(share, f);
        }
    }
    n = (int)strlen(share);
    if (folder_wanted() && share[n - 1] != '\\')
    {
        strcpy(share + n, "\\");
    }
}
static int hard_disk(void)
{
    static char f[200];
    if (disk[2][0] && disk_in(2, disk[2])) return 1;
    sprintf(f, "%sC.IMG", home); return disk_in(2, f);
}
/* without GEM: full screen or nothing */
static int alone(void)
{
    no_gem = 1;
    if (!load_inf()) { strcat(home, "DOZE\\"); if (!load_inf() && Fattrib(home, 0, 0) == -34) home[strlen(home) - 5] = 0; }
    if (!memory()) { puts("Doze: there is not enough memory."); return 1; }
    if (!hard_disk()) { puts("Doze: there is no C.IMG."); return 1; }
    disk_in(0, disk[0]); disk_in(1, disk[1]); drive_d(); ktab[0] = 0; { u8 **k = Keytables(); if (k) memcpy(ktab, k, 12); }
    conv_kb = (u16)opt_mem; full386 = use386 && opt_sys; start_cores(); vesa_room = big_picture; pc_init(); jit_init(); pc_boot(); if (full_run() < 0) { puts("Doze: this screen cannot be used."); return 1; }
    cores_close(); disk_out(0); disk_out(1); disk_out(2); return 0;
}
int main(int argc, char **argv)
{
    short in[11]; int i; GRECT r; 
    if (core_child(argc, argv)) return 0;
    i = Dgetdrv(); home[0] = (char)('A' + i); home[1] = ':'; Dgetpath(home + 2, 0); strcat(home, "\\");
    Supexec(cookies);
    if (!have_aes() || appl_init() < 0) return alone();
    graf_mouse(ARROW, 0);
    for (i = 0; i < 10; i++) in[i] = 1; in[10] = 2;
    vdi = v_opnvwk(in, work); scr_w = work[0] + 1; scr_h = work[1] + 1; npens = work[13];
    { short ext[60]; short one = 1; vdi_call(vdi, 102, 0, 0, 0, &one, 1, ext + 45, 6, ext, 45); planes = ext[4]; }
    if (planes < 1) planes = 1; if (npens > 256 || npens < 2) npens = 256; if (planes < 8 && npens > 1 << planes) npens = 1 << planes;
    if (planes > 8 && planes != 32) planes = 16;        /* 16: RRRRRGGG GG0BBBBB, 32: 00 RR GG BB */
    for (i = 0; i < 16; i++) vq_color(vdi, i, 0, sys_rgb[i]);
    wind_rect(0, WF_WORKXYWH, &desk); make_menu(); menu_bar(menu, 1); menu_on = 1; graf_mouse(BUSYBEE, 0);
    load_inf();
    if (!memory()) { say("There is not enough memory:|Doze needs about 2 MB."); goto out; }
    { u8 **k = Keytables(); if (k) memcpy(ktab, k, 12); }
    if (!hard_disk())
    {
        static char f[300]; say("Doze needs a hard disk image.|Please choose C.IMG.|It is looked for beside Doze.");
        if (!pick("Hard disk image for C", f) || !disk_in(2, f)) goto out;
    }
    disk_in(0, disk[0]); disk_in(1, disk[1]); drive_d();
    conv_kb = (u16)opt_mem; full386 = use386 && opt_sys; start_cores(); vesa_room = big_picture; pc_init(); jit_init(); pc_boot(); window_picture();
    kind = outer(pw, ph, &r); win = wind_create(kind, &desk); if (win < 0) { win = 0; say("There is no window left."); goto out; }
    name(); wind_open(win, &r); sliders(); if (vown) palette(1);
    Psignal(15, killed); Supexec(hook_on); kbd_on = 1; marks(); graf_mouse(ARROW, 0);
    if (opt_full) full();
    loop();
    save_inf(); keys_flush(); Supexec(hook_off); sound_off(); card_off();
out:
    cores_close(); pointer(0); if (win) { wind_close(win); wind_delete(win); }
    palette(0); disk_out(0); disk_out(1); disk_out(2); if (menu_on) menu_bar(menu, 0); v_clsvwk(vdi); appl_exit();
    return 0;
}
