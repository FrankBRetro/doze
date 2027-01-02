/* Doze for SpriNT, in the computer's own code: the window, the keys, the mouse, the sound and the menus. The PC is behind ../mac/pcrun.h.
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see ../LICENSE

   It needs SpriNTtoMac's library for native programs (native/ there). DOZE.INF, C.IMG and DRIVE_D are those of the Doze for
   the 68030, and the menus are nearly the same. What is different: the PC is always the whole machine, as in the Mac's Doze.app, the
   picture fills a window of any size, and another number of processors or more memory needs a new start. */
#include <gem.h>
#include <mint/osbind.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "../mac/pcrun.h"

#define VERSION "1.1"
#define KIND (NAME | CLOSER | MOVER | SIZER | FULLER | SMALLER)
#define RATE 44100

/* what the engine tells anyway */
extern unsigned char vmode;
int pc_pointer(int *x, int *y);
int pc_mouse_used(void);
long pc_speaker(void);

static double seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* ---- settings: DOZE.INF beside the program. Lines that only the other Doze knows stay as they are ---- */
static char home[256], disk[3][256], folder[256], fpath[256], fname[256];
static int memory = 64, cores = 4, card, sound = 1;
static char others[2000];

static void cut(char *to, const char *from)
{
    snprintf(to, 256, "%.255s", from);
}
static void load_inf(void)
{
    char name[300], l[400];
    FILE *f;
    snprintf(name, sizeof name, "%sDOZE.INF", home);
    f = fopen(name, "rb");
    while (f && fgets(l, sizeof l, f))
    {
        char *v = strchr(l, '='), whole[400];
        int n;
        l[strcspn(l, "\r\n")] = 0;
        strcpy(whole, l);
        if (!v)
        {
            continue;
        }
        *v++ = 0;
        n = atoi(v);
        if (!strcmp(l, "a"))
        {
            cut(disk[0], v);
        }
        else if (!strcmp(l, "b"))
        {
            cut(disk[1], v);
        }
        else if (!strcmp(l, "c"))
        {
            cut(disk[2], v);
        }
        else if (!strcmp(l, "d"))
        {
            cut(folder, v);
        }
        else if (!strcmp(l, "path"))
        {
            cut(fpath, v);
        }
        else if (!strcmp(l, "nativememory"))
        {
            memory = n < 8 ? 8 : n > 512 ? 512 : n;
        }
        else if (!strcmp(l, "nativecores"))
        {
            cores = n < 1 ? 1 : n > 4 ? 4 : n;
        }
        else if (!strcmp(l, "card"))
        {
            card = n > 0 && n < 3 ? n : 0;
        }
        else if (!strcmp(l, "sound"))
        {
            sound = n != 0;
        }
        else if (strlen(others) + strlen(whole) + 3 < sizeof others)
        {
            strcat(strcat(others, whole), "\r\n");
        }
    }
    if (f)
    {
        fclose(f);
    }
}
static void save_inf(void)
{
    char name[300];
    FILE *f;
    snprintf(name, sizeof name, "%sDOZE.INF", home);
    f = fopen(name, "wb");
    if (f)
    {
        fprintf(f, "a=%s\r\nb=%s\r\nc=%s\r\nd=%s\r\npath=%s\r\nsound=%d\r\ncard=%d\r\nnativememory=%d\r\nnativecores=%d\r\n%s", disk[0], disk[1], disk[2], folder, fpath,
            sound, card, memory, cores, others);
        fclose(f);
    }
}

/* ---- the window ---- */
static short vdi, win = -1, cw, ch;
static GRECT desk, all, small;                  /* small: where it was before it was made large */
static int front = 1, iconified, whole;         /* whole: all of the screen, without a frame */
static uint32_t *pixels, *before;               /* the PC's picture, and the one that is shown */
static uint32_t *out;                           /* as large as the window, in the machine's memory */
static int out_w, out_h;
static int pic_w, pic_h;
static double scale = 1;
static int left, top, wide, high;               /* where the picture is in the window */
static int dirty_from, dirty_to;                /* lines of the window that are not on the screen yet: from, and behind the last */
static int again_all = 1;
static uint16_t col[8192];
static uint8_t part[8192];

static void dirty(int from, int to)
{
    from = from < 0 ? 0 : from;
    to = to > out_h ? out_h : to;
    if (from >= to)
    {
        return;
    }
    if (dirty_from >= dirty_to)
    {
        dirty_from = from;
        dirty_to = to;
        return;
    }
    dirty_from = from < dirty_from ? from : dirty_from;
    dirty_to = to > dirty_to ? to : dirty_to;
}
/* how large is it, and where: again after each change of the window or of the PC's mode */
static int measure(void)
{
    GRECT r;
    int x;
    wind_get_grect(win, WF_WORKXYWH, &r);
    if (r.g_w < 1 || r.g_h < 1)
    {
        return 0;
    }
    if (!out || r.g_w != out_w || r.g_h != out_h)
    {
        if (out)
        {
            Mfree(out);
        }
        out_w = r.g_w;
        out_h = r.g_h;
        out = Mxalloc(4L * ((out_w + 15) & ~15) * out_h, 3);
        if (!out)
        {
            return 0;
        }
    }
    if (pic_w && pic_h)
    {
        double a = (double)out_w / pic_w, b = (double)out_h / pic_h;
        scale = a < b ? a : b;
        wide = (int)(pic_w * scale + 0.5);
        high = (int)(pic_h * scale + 0.5);
        wide = wide < 1 ? 1 : wide > out_w ? out_w : wide;
        high = high < 1 ? 1 : high > out_h ? out_h : high;
        left = (out_w - wide) / 2;
        top = (out_h - high) / 2;
        for (x = 0; x < wide && x < 8192; x++)
        {
            double at = (x + 0.5) / scale - 0.5;
            int i = at < 0 ? 0 : (int)at;
            i = i > pic_w - 1 ? pic_w - 1 : i;
            col[x] = (uint16_t)i;
            part[x] = at <= 0 || i == pic_w - 1 ? 0 : (uint8_t)((at - i) * 255);
        }
    }
    memset(out, 0, 4L * ((out_w + 15) & ~15) * out_h);
    return 1;
}
/* between two pixels: k of 256 is the second one */
static inline uint32_t mix(uint32_t a, uint32_t b, uint32_t k)
{
    uint32_t rb = a & 0xff00ff, g = a & 0xff00;
    rb += ((b & 0xff00ff) - rb) * k >> 8;
    g += ((b & 0xff00) - g) * k >> 8;
    return (rb & 0xff00ff) | (g & 0xff00);
}
static inline uint32_t to_screen(uint32_t p)
{
    return nv_rgb(p >> 16 & 255, p >> 8 & 255, p & 255);
}
/* the PC's lines from and below to are new: into the window's picture */
static void render(int from, int to)
{
    int y, x, y0, y1, exact = scale >= 1 && scale == (int)scale, stride = (out_w + 15) & ~15;
    y0 = (int)((from - 1) * scale) - 1;
    y1 = (int)((to + 1) * scale) + 2;
    y0 = y0 < 0 ? 0 : y0;
    y1 = y1 > high ? high : y1;
    for (y = y0; y < y1; y++)
    {
        double at = (y + 0.5) / scale - 0.5;
        int i = at < 0 ? 0 : (int)at;
        uint32_t k, *o = out + (size_t)(y + top) * stride + left;
        const uint32_t *a, *b;
        if (exact)
        {
            int n = (int)scale, c;
            a = pixels + (size_t)(y / n) * pic_w;
            if (y % n && y > y0)                /* the same as the line above */
            {
                memcpy(o, o - stride, (size_t)wide * 4);
                continue;
            }
            for (x = 0; x < pic_w; x++)
            {
                uint32_t p = to_screen(a[x]);
                for (c = 0; c < n; c++)
                {
                    *o++ = p;
                }
            }
            continue;
        }
        i = i > pic_h - 1 ? pic_h - 1 : i;
        k = at <= 0 || i == pic_h - 1 ? 0 : (uint32_t)((at - i) * 255);
        a = pixels + (size_t)i * pic_w;
        b = i == pic_h - 1 ? a : a + pic_w;
        for (x = 0; x < wide; x++)
        {
            int c = col[x], d = c + (c < pic_w - 1);
            uint32_t p = mix(mix(a[c], a[d], part[x]), mix(b[c], b[d], part[x]), k);
            o[x] = to_screen(p);
        }
    }
    dirty(top + y0, top + y1);
}
/* to the screen, in the parts of the window that can be seen. area: only there, or NULL */
static void blit(const GRECT *area)
{
    MFDB from, to;
    GRECT r, in;
    short xy[8];
    memset(&from, 0, sizeof from);
    memset(&to, 0, sizeof to);
    from.fd_addr = out;
    from.fd_w = (short)((out_w + 15) & ~15);
    from.fd_h = (short)out_h;
    from.fd_wdwidth = (short)((out_w + 15) / 16);
    from.fd_nplanes = 32;
    wind_get_grect(win, WF_WORKXYWH, &in);
    if (!out || in.g_w != out_w || in.g_h != out_h)
    {
        return;                                 /* it has just got another size: see measure() */
    }
    for (wind_get_grect(win, WF_FIRSTXYWH, &r); r.g_w && r.g_h; wind_get_grect(win, WF_NEXTXYWH, &r))
    {
        if (rc_intersect(&in, &r) && rc_intersect(&all, &r) && (!area || rc_intersect(area, &r)))
        {
            xy[0] = (short)(r.g_x - in.g_x);
            xy[1] = (short)(r.g_y - in.g_y);
            xy[2] = (short)(xy[0] + r.g_w - 1);
            xy[3] = (short)(xy[1] + r.g_h - 1);
            xy[4] = r.g_x;
            xy[5] = r.g_y;
            xy[6] = (short)(r.g_x + r.g_w - 1);
            xy[7] = (short)(r.g_y + r.g_h - 1);
            vro_cpyfm(vdi, S_ONLY, xy, &from, &to);
        }
    }
}
/* the window for a picture of so many times its size, as far as there is room */
static void window_for(double times, GRECT *r)
{
    int w = pic_w ? pic_w : 640, h = pic_h ? pic_h : 400;
    short x, y, bw, bh;
    if (times == 0)                             /* twice for the small ones */
    {
        times = w <= 400 ? 2 : 1;
    }
    wind_calc(WC_WORK, KIND, desk.g_x, desk.g_y, desk.g_w, desk.g_h, &x, &y, &bw, &bh);
    if (w * times > bw)
    {
        times = (double)bw / w;
    }
    if (h * times > bh)
    {
        times = (double)bh / h;
    }
    wind_calc(WC_BORDER, KIND, 0, 0, (short)(w * times + 0.5), (short)(h * times + 0.5), &x, &y, &r->g_w, &r->g_h);
}
static void set_size(double times)
{
    GRECT r, n;
    if (iconified || whole)
    {
        return;
    }
    wind_get_grect(win, WF_CURRXYWH, &r);
    window_for(times, &n);
    n.g_x = r.g_x;
    n.g_y = r.g_y;
    if (n.g_x + n.g_w > desk.g_x + desk.g_w)
    {
        n.g_x = (short)(desk.g_x + desk.g_w - n.g_w);
    }
    if (n.g_y + n.g_h > desk.g_y + desk.g_h)
    {
        n.g_y = (short)(desk.g_y + desk.g_h - n.g_h);
    }
    wind_set_grect(win, WF_CURRXYWH, &n);
    small.g_w = 0;
    again_all = 1;
}
static void show(void)
{
    int w = pic_w, h = pic_h, from, to;
    if (pcrun_picture(pixels, &w, &h, 0) && w > 0)
    {
        if (w != pic_w || h != pic_h)
        {
            int first = !pic_w, like = pic_w && !small.g_w;     /* it has not been made large: it goes with the PC's mode */
            pic_w = w;
            pic_h = h;
            if (first || like)
            {
                set_size(0);
            }
            again_all = 1;
        }
        if (!again_all)
        {
            for (from = 0; from < h && !memcmp(pixels + (size_t)from * w, before + (size_t)from * w, (size_t)w * 4); from++)
            {
            }
            for (to = h; to > from && !memcmp(pixels + (size_t)(to - 1) * w, before + (size_t)(to - 1) * w, (size_t)w * 4); to--)
            {
            }
            if (from < to)
            {
                render(from, to);
                memcpy(before + (size_t)from * w, pixels + (size_t)from * w, (size_t)(to - from) * w * 4);
            }
        }
    }
    if (again_all && pic_w && measure())
    {
        again_all = 0;
        render(0, pic_h);
        memcpy(before, pixels, (size_t)pic_w * pic_h * 4);
        dirty(0, out_h);
    }
    if (dirty_from < dirty_to && wind_update(BEG_UPDATE | 0x100))       /* a menu is open: later, and the sound goes on meanwhile */
    {
        GRECT r;
        wind_get_grect(win, WF_WORKXYWH, &r);
        r.g_y = (short)(r.g_y + dirty_from);
        r.g_h = (short)(dirty_to - dirty_from);
        blit(&r);
        wind_update(END_UPDATE);
        nv_flush();
        dirty_from = dirty_to = 0;
    }
}
static void name(void)
{
    static char was[80];
    char t[80];
    double m = pcrun_mips();
    if (pcrun_off())
    {
        strcpy(t, "Doze: the PC is switched off");
    }
    else
    {
        snprintf(t, sizeof t, "Doze: %d processor%s, %.*f MIPS", pcrun_cores(), pcrun_cores() == 1 ? "" : "s", m < 10 ? 1 : 0, m);
    }
    if (!whole && strcmp(t, was))
    {
        strcpy(was, t);
        wind_set_str(win, WF_NAME, iconified ? "Doze" : t);
    }
}

/* ---- sound: to SpriNTtoMac's mixer ---- */
enum { AUDIO_RATE = 0x4101, AUDIO_FORMAT, AUDIO_CHANNELS, AUDIO_LENGTH = 0x4106, AUDIO_WAITING = 0x4112, LITTLE_16 = 0x110 };
static long speaker = -1;
static int32_t *word;                           /* in the machine's memory */
static int audio(int what, int v)
{
    if (!word)
    {
        word = Mxalloc(4, 3);
    }
    if (!word)
    {
        return -1;
    }
    nv_set_long(word, v);
    return Fcntl((short)speaker, (long)nv_addr(word), (short)what) < 0 ? -1 : nv_long(word);
}
static void play(void)
{
    static int16_t b[4096 * 2];
    static int quiet = 1000;
    static double phase;
    long tone;
    int n, i, heard;
    if (speaker == -1)
    {
        speaker = Fopen("U:\\DEV\\AUDIO", 0x101);               /* it does not wait */
        if (speaker > 0)
        {
            audio(AUDIO_RATE, RATE);
            audio(AUDIO_FORMAT, LITTLE_16);
            audio(AUDIO_CHANNELS, 2);
            audio(AUDIO_LENGTH, 8192);
        }
        else
        {
            speaker = -2;
        }
    }
    if (speaker < 0)
    {
        return;
    }
    n = audio(AUDIO_WAITING, 0);
    n = n < 0 ? 441 : RATE * 6 / 100 - n;
    if (n < 64)
    {
        return;
    }
    n = n > 4096 ? 4096 : n;
    heard = pcrun_sound(b, n, RATE);
    tone = pc_speaker();
    if (tone > 60 && tone < 60000 && !pcrun_off())              /* the PC's own little speaker */
    {
        double step = 1193182.0 / (double)tone / RATE;
        heard = 1;
        for (i = 0; i < n; i++)
        {
            int v;
            phase += step;
            phase -= (int)phase;
            v = phase < 0.5 ? 3000 : -3000;
            b[i * 2] = (int16_t)(b[i * 2] / 2 + v);
            b[i * 2 + 1] = (int16_t)(b[i * 2 + 1] / 2 + v);
        }
    }
    quiet = heard ? 0 : quiet + 1;
    if (quiet < 60 && sound)
    {
        Fwrite((short)speaker, n * 4L, b);
    }
}

/* ---- keys. Each that is pressed or let go comes from nv_key(); the characters, and their repetition, from the AES ---- */
static unsigned char down[128], told[128];      /* the key is down; the PC has been told so */
static int pc_scan(int s)                       /* 0: the PC has no such key. + 256: one that comes with E0 */
{
    static const unsigned char pad[16] = { 0x45, 0x46, 0x35, 0x37, 0x47, 0x48, 0x49, 0x4b, 0x4c, 0x4d, 0x4f, 0x50, 0x51, 0x52, 0x53, 0x1c };       /* ( ) / * 7 8 9 4 5 6 1 2 3 0 . Enter */
    if (s >= 0x63 && s <= 0x72)
    {
        return pad[s - 0x63] + (s == 0x65 || s == 0x72 ? 256 : 0);
    }
    if (s == 0x47 || s == 0x48 || s == 0x4b || s == 0x4d || s == 0x50 || s == 0x52 || s == 0x53)
    {
        return s + 256;
    }
    if (s == 0x60)
    {
        return 0x56;
    }
    if (s == 0x62)                              /* Help: F11, Undo: End */
    {
        return 0x57;
    }
    if (s == 0x61)
    {
        return 0x4f + 256;
    }
    return s < 0x59 ? s : 0;
}
static int is_shift(int s)
{
    return s == 0x1d || s == 0x2a || s == 0x36 || s == 0x38 || s == 0x3a;
}
static void keys_up(void)
{
    int s;
    while (nv_key() >= 0)
    {
    }
    for (s = 1; s < 128; s++)
    {
        if (told[s])
        {
            pcrun_key(pc_scan(s), 1);
        }
        told[s] = down[s] = 0;
    }
}
static int rep_key;
static double rep_at;
static void keys(void)
{
    int k;
    if (!front)
    {
        while (nv_key() >= 0)
        {
        }
        return;
    }
    while ((k = nv_key()) >= 0)
    {
        int s = k & 127, c = pc_scan(s);
        if (!c)
        {
            continue;
        }
        if (k & 128)
        {
            down[s] = 0;
            rep_key = rep_key == s ? 0 : rep_key;
            if (told[s])
            {
                pcrun_key(c, 1);
                told[s] = 0;
            }
            continue;
        }
        down[s] = 1;
        /* what has a character comes as an event, too. With Control and Alternate it is ours, or one of the PC's without a character */
        if (is_shift(s) || c & 256 || (s >= 0x3b && s <= 0x46) || s == 0x62 || ((down[0x1d] || down[0x38]) && !(down[0x1d] && down[0x38])))
        {
            pcrun_key(c, 0);
            told[s] = 1;
            if (!is_shift(s))
            {
                rep_key = s;
                rep_at = seconds() + 0.45;
            }
        }
    }
    if (rep_key && seconds() > rep_at)
    {
        pcrun_key(pc_scan(rep_key), 0);
        rep_at = seconds() + 0.05;
    }
}
static void character(int key, int shift)
{
    int s = key >> 8 & 127, a = key & 255, c = pc_scan(s);
    if (shift & (K_CTRL | K_ALT) || !c || c & 256 || (s >= 0x3b && s <= 0x46) || s == 0x62 || s > 0x72)
    {
        return;
    }
    if (a >= 32 && a < 127)
    {
        pcrun_type(c & 127, a);
    }
    else
    {
        pcrun_key(c, 0);
    }
    if (down[s])
    {
        told[s] = 1;
    }
    else                                        /* it has been let go already */
    {
        pcrun_key(c, 1);
    }
}

/* ---- the mouse: the PC's pointer is where GEM's is ---- */
static int hidden_pointer, holds;               /* holds: 1 the buttons are the PC's, 2 they are not, until they are let go */
static void pointer(int off)                    /* the PC draws one itself: GEM's is a single dot then */
{
    short dot[37] = { 0, 0, 1, 0, 1 };
    if (off == hidden_pointer)
    {
        return;
    }
    hidden_pointer = off;
    dot[5] = dot[21] = (short)0x8000;
    graf_mouse(off ? USER_DEF : ARROW, off ? dot : NULL);
}
static void mouse(void)
{
    static int lx = -1, ly, lb;
    short x, y, b, k;
    GRECT r;
    int over, px, py, n;
    graf_mkstate(&x, &y, &b, &k);
    wind_get_grect(win, WF_WORKXYWH, &r);
    over = front && !iconified && x >= r.g_x && y >= r.g_y && x < r.g_x + r.g_w && y < r.g_y + r.g_h && wind_find(x, y) == win;
    if (!b)
    {
        holds = 0;
    }
    else if (!holds)                            /* not if a menu or a dialog of another program has the mouse */
    {
        holds = 2;
        if (over && wind_update(BEG_MCTRL | 0x100))
        {
            wind_update(END_MCTRL);
            holds = 1;
        }
    }
    pointer(over && vmode > 3 && vmode != 7 && (pc_pointer(&px, &py) || pc_mouse_used()));
    if (!(over || holds == 1) || !pic_w)
    {
        return;
    }
    px = (int)((x - r.g_x - left) / scale);
    py = (int)((y - r.g_y - top) / scale);
    px = px < 0 ? 0 : px > pic_w - 1 ? pic_w - 1 : px;
    py = py < 0 ? 0 : py > pic_h - 1 ? pic_h - 1 : py;
    n = holds == 1 ? b & 3 : 0;
    if (px != lx || py != ly || n != lb)
    {
        pcrun_point(px, py, n);
        lx = px;
        ly = py;
        lb = n;
    }
}

/* ---- the menu ---- */
enum
{
    M_ABOUT, M_DISKC, M_DISKA, M_DISKB, M_DISKD, M_OUTA, M_OUTB, M_USB, M_QUIT, M_RESET, M_THREE, M_C1, M_C2, M_C3, M_C4, M_16, M_32, M_64, M_128, M_256, M_512,
    M_SB, M_AC, M_HDA, M_SIZE1, M_SIZE15, M_SIZE2, M_FULL, M_SOUND, M_COUNT
};
typedef struct
{
    const char *text;
    int id;
} ENTRY;
static const char *const titles[] = { " Doze ", " File ", " PC ", " View " };
static const ENTRY entries[4][18] =
{
    { { "  About Doze...       ", M_ABOUT }, { "----------------------", -1 }, { "  1", -1 }, { "  2", -1 }, { "  3", -1 }, { "  4", -1 }, { "  5", -1 }, { "  6", -1 } },
    { { "  Hard disk C...          ", M_DISKC }, { "  Floppy disk A... ^Alt O ", M_DISKA }, { "  Floppy disk B...        ", M_DISKB }, { "  Folder for D...         ", M_DISKD },
      { "-", -1 }, { "  Take disk A out         ", M_OUTA }, { "  Take disk B out         ", M_OUTB }, { "-", -1 }, { "  Image for a USB key...  ", M_USB }, { "-", -1 },
      { "  Quit             ^Alt Q ", M_QUIT } },
    { { "  Restart          ^Alt R ", M_RESET }, { "  Control-Alt-Delete      ", M_THREE }, { "-", -1 }, { "  1 processor             ", M_C1 }, { "  2 processors            ", M_C2 },
      { "  3 processors            ", M_C3 }, { "  4 processors            ", M_C4 }, { "-", -1 }, { "  16 MB of memory         ", M_16 }, { "  32 MB of memory         ", M_32 },
      { "  64 MB of memory         ", M_64 }, { "  128 MB of memory        ", M_128 }, { "  256 MB of memory        ", M_256 }, { "  512 MB of memory        ", M_512 } },
    { { "  Actual size      ^Alt 1 ", M_SIZE1 }, { "  One and a half          ", M_SIZE15 }, { "  Twice            ^Alt 2 ", M_SIZE2 }, { "  Full screen      ^Alt F ", M_FULL },
      { "-", -1 }, { "  Sound                   ", M_SOUND }, { "  Sound Blaster 16        ", M_SB }, { "  AC'97                   ", M_AC }, { "  HD Audio                ", M_HDA } }
};
static OBJECT *menu;
static short item_ob[M_COUNT];
static int objects;
static char *words;                             /* the texts, in the machine's memory */

static int32_t text(const char *s)
{
    char *t = words;
    strcpy(t, s);
    words += (strlen(s) + 2) & ~(size_t)1;
    return (int32_t)nv_addr(t);
}
static int object(int parent, int type, int32_t spec, int x, int y, int w, int h)
{
    int n = objects++;
    ob_set(menu, n, OB_NEXT, NIL);
    ob_set(menu, n, OB_HEAD, NIL);
    ob_set(menu, n, OB_TAIL, NIL);
    ob_set(menu, n, OB_TYPE, type);
    ob_set(menu, n, OB_FLAGS, 0);
    ob_set(menu, n, OB_STATE, 0);
    ob_set(menu, n, OB_SPEC, spec);
    ob_set(menu, n, OB_X, x);
    ob_set(menu, n, OB_Y, y);
    ob_set(menu, n, OB_W, w);
    ob_set(menu, n, OB_H, h);
    if (parent >= 0)
    {
        int last = ob_get(menu, parent, OB_TAIL);
        ob_set(menu, n, OB_NEXT, parent);
        if (last < 0)
        {
            ob_set(menu, parent, OB_HEAD, n);
        }
        else
        {
            ob_set(menu, last, OB_NEXT, n);
        }
        ob_set(menu, parent, OB_TAIL, n);
    }
    return n;
}
static int make_menu(void)
{
    enum { BOX = 20, TEXT_ = 28, TITLE = 32, IBOX = 25, LINES = 0x08 };
    int bar, act, scr, t, i, x, k, box, n, tx[4];
    menu = Mxalloc(80 * 24 + 4000, 3);
    if (!menu)
    {
        return 0;
    }
    words = (char *)menu + 80 * 24;
    object(-1, IBOX, 0, 0, 0, all.g_w, all.g_h);
    bar = object(0, BOX, 0x1100, 0, 0, all.g_w, desk.g_y);
    act = object(bar, IBOX, 0, 2 * cw, 0, 0, desk.g_y);
    for (t = 0, x = 0; t < 4; t++)
    {
        k = (int)strlen(titles[t]) * cw;
        tx[t] = x;
        object(act, TITLE, text(titles[t]), x, 0, k, desk.g_y - 1);
        x += k;
    }
    ob_set(menu, act, OB_W, x);
    scr = object(0, IBOX, 0, 0, desk.g_y, all.g_w, all.g_h - desk.g_y);
    for (t = 0; t < 4; t++)
    {
        for (n = 0; entries[t][n].text; n++)
        {
        }
        k = (int)strlen(entries[t][0].text) * cw;
        box = object(scr, BOX, 0xff1100, 2 * cw + tx[t], 0, k, n * ch);
        for (i = 0; i < n; i++)
        {
            const char *s = entries[t][i].text;
            char line[40];
            int o;
            if (!strcmp(s, "-"))
            {
                memset(line, '-', sizeof line);
                line[strlen(entries[t][0].text)] = 0;
                s = line;
            }
            o = object(box, TEXT_, text(s), 0, i * ch, k, ch);
            if (*s == '-')
            {
                ob_set(menu, o, OB_STATE, LINES);
            }
            if (entries[t][i].id >= 0)
            {
                item_ob[entries[t][i].id] = (short)o;
            }
        }
    }
    ob_set(menu, objects - 1, OB_FLAGS, 0x20);
    return 1;
}
static void check(int id, int on)
{
    menu_icheck(menu, item_ob[id], (short)(on != 0));
}
static void marks(void)
{
    int i;
    for (i = 0; i < 4; i++)
    {
        check(M_C1 + i, cores == i + 1);
    }
    for (i = 0; i < 6; i++)
    {
        check(M_16 + i, memory == 16 << i);
    }
    for (i = 0; i < 3; i++)
    {
        check(M_SB + i, card == i);
    }
    check(M_SOUND, sound);
    menu_ienable(menu, item_ob[M_OUTA], disk[0][0] != 0);
    menu_ienable(menu, item_ob[M_OUTB], disk[1][0] != 0);
}

/* ---- commands ---- */
static int quit, once_more;
static int ask(int button, const char *s)
{
    int r;
    pointer(0);
    graf_mouse(ARROW, NULL);
    keys_up();
    r = form_alert((short)button, s);
    keys_up();
    return r;
}
static int pick(const char *what, char *to)     /* the file selector; fpath keeps the folder */
{
    short ok = 0, r;
    char *s;
    if (!fpath[0])
    {
        snprintf(fpath, sizeof fpath, "%.240s*.*", home);
    }
    pointer(0);
    keys_up();
    r = fsel_exinput(fpath, fname, &ok, what);
    keys_up();
    if (!r || !ok || !fname[0] || strlen(fpath) + strlen(fname) > 250)
    {
        return 0;
    }
    strcpy(to, fpath);
    s = strrchr(to, '\\');
    s = s ? s : strrchr(to, ':');
    to[s ? s - to + 1 : 0] = 0;
    strcat(to, fname);
    return 1;
}
/* what only a new start can change: the cores are made before all else */
static void new_start(void)
{
    save_inf();
    if (ask(1, "[2][The PC has to start anew for|that. Is everything saved in it?][Restart|Later]") == 1)
    {
        quit = once_more = 1;
    }
}
static void choose(int u)
{
    static const char *const t[3] = { "Disk image for drive A", "Disk image for drive B", "Hard disk image for C" };
    char f[512];
    if (!pick(t[u], f))
    {
        return;
    }
    if (u == 2)
    {
        cut(disk[2], f);
        new_start();
        return;
    }
    if (!pcrun_floppy(u, f))
    {
        ask(1, "[1][This file cannot be used|as a disk.][  OK  ]");
        return;
    }
    cut(disk[u], f);
    save_inf();
}
static void choose_folder(void)
{
    char f[512], *s;
    if (folder[0] && strcmp(folder, "-"))
    {
        switch (ask(1, "[2][The PC has a folder of yours|as its drive D.][Another|None|Cancel]"))
        {
        case 2:
            strcpy(folder, "-");                /* not DRIVE_D either */
            new_start();
            return;
        case 3:
            return;
        }
    }
    strcpy(fname, "X");                         /* OK with no name is no answer for us */
    if (pick("Open the folder for D, then OK", f) && (s = strrchr(f, '\\')) != NULL)
    {
        s[1] = 0;
        cut(folder, f);
        new_start();
    }
    fname[0] = 0;
}
static void usb(void)
{
    char f[512];
    strcpy(fname, "DOZEUSB.IMG");
    if (pick("The PC's hard disk, for a USB key", f))
    {
        graf_mouse(BUSYBEE, NULL);
        if (pcrun_copy(f))
        {
            ask(1, "[1][The image is ready. Write it to|a USB key with balenaEtcher, for|example: all that was on the key is|lost then. The PC has to start from|it in the old way (Legacy, CSM).][  OK  ]");
        }
        else
        {
            ask(3, "[3][The image could not be written.|Is there room for it?][ Cancel ]");
        }
    }
    fname[0] = 0;
}
/* all of the screen below the menu bar, without a frame */
static void full(void)
{
    static GRECT was;
    short w;
    GRECT r = whole ? was : desk;
    int k = whole ? KIND : 0;
    keys_up();
    w = wind_create((short)k, all.g_x, all.g_y, all.g_w, all.g_h);
    if (w < 0)
    {
        return;
    }
    if (!whole)
    {
        wind_get_grect(win, WF_CURRXYWH, &was);
    }
    else
    {
        wind_set_str(w, WF_NAME, "Doze");
    }
    wind_open(w, r.g_x, r.g_y, r.g_w, r.g_h);
    wind_close(win);
    wind_delete(win);
    win = w;
    whole = !whole;
    again_all = 1;
}
static void command(int id)
{
    static const int k[3] = { 0x1d, 0x38, 0x53 + 256 };
    int i;
    switch (id)
    {
    case M_ABOUT:
        ask(1, "[1][Doze " VERSION ", a PC with up to four 486,|in this computer's own code.|(C) 2026-2027 Francis C Bullen|Free software: GPL 2 or later|FreeDOS and OpenGEM: see README][  OK  ]");
        break;
    case M_DISKA:
    case M_DISKB:
        choose(id - M_DISKA);
        break;
    case M_DISKC:
        choose(2);
        break;
    case M_DISKD:
        choose_folder();
        break;
    case M_OUTA:
    case M_OUTB:
        pcrun_floppy(id - M_OUTA, NULL);
        disk[id - M_OUTA][0] = 0;
        save_inf();
        break;
    case M_USB:
        usb();
        break;
    case M_QUIT:
        quit = 1;
        break;
    case M_RESET:
        pcrun_restart();
        break;
    case M_THREE:
        for (i = 0; i < 3; i++)
        {
            pcrun_key(k[i], 0);
        }
        for (i = 2; i >= 0; i--)
        {
            pcrun_key(k[i], 1);
        }
        break;
    case M_C1: case M_C2: case M_C3: case M_C4:
        if (cores != id - M_C1 + 1)
        {
            cores = id - M_C1 + 1;
            new_start();
        }
        break;
    case M_16: case M_32: case M_64: case M_128: case M_256: case M_512:
        if (memory != 16 << (id - M_16))
        {
            memory = 16 << (id - M_16);
            new_start();
        }
        break;
    case M_SB: case M_AC: case M_HDA:
        if (card != id - M_SB)
        {
            card = id - M_SB;
            new_start();
        }
        break;
    case M_SIZE1:
        set_size(1);
        break;
    case M_SIZE15:
        set_size(1.5);
        break;
    case M_SIZE2:
        set_size(2);
        break;
    case M_FULL:
        full();
        break;
    case M_SOUND:
        sound = !sound;
        save_inf();
        break;
    }
    marks();
}
/* Control + Alternate + a key: all others are the PC's */
static int shortcut(int key, int shift)
{
    int id;
    if ((shift & (K_CTRL | K_ALT)) != (K_CTRL | K_ALT))
    {
        return 0;
    }
    switch (key >> 8 & 255)
    {
    case 0x18: id = M_DISKA; break;
    case 0x10: id = M_QUIT; break;
    case 0x13: id = M_RESET; break;
    case 0x21: case 0x44: id = M_FULL; break;
    case 0x02: case 0x78: id = M_SIZE1; break;
    case 0x03: case 0x79: id = M_SIZE2; break;
    default: return 0;
    }
    keys_up();
    command(id);
    return 1;
}
static void message(const short *m)
{
    GRECT r = { m[4], m[5], m[6], m[7] };
    int i;
    if (m[0] >= 20 && m[0] < 40 && m[3] != win)
    {
        return;
    }
    switch (m[0])
    {
    case MN_SELECTED:
        menu_tnormal(menu, m[3], 1);
        for (i = 0; i < M_COUNT; i++)
        {
            if (item_ob[i] == m[4])
            {
                command(i);
                break;
            }
        }
        break;
    case WM_REDRAW:
        wind_update(BEG_UPDATE);
        blit(&r);
        wind_update(END_UPDATE);
        break;
    case WM_TOPPED:
        wind_set(win, WF_TOP, win, 0, 0, 0);
        front = 1;
        break;
    case WM_NEWTOP:
    case WM_ONTOP:
        front = 1;
        break;
    case WM_BOTTOMED:
        wind_set(win, WF_BOTTOM, 0, 0, 0, 0);
        /* fall through */
    case WM_UNTOPPED:
        front = 0;
        rep_key = 0;
        keys_up();
        pointer(0);
        break;
    case WM_CLOSED:
    case AP_TERM:
        quit = 1;
        break;
    case WM_MOVED:
        wind_set_grect(win, WF_CURRXYWH, &r);
        break;
    case WM_SIZED:
        r.g_w = r.g_w < 200 ? 200 : r.g_w;
        r.g_h = r.g_h < 140 ? 140 : r.g_h;
        wind_set_grect(win, WF_CURRXYWH, &r);
        small = r;                              /* the user's own size stays when the PC takes another mode */
        again_all = 1;
        break;
    case WM_FULLED:
        wind_get_grect(win, WF_CURRXYWH, &r);
        if (r.g_w >= desk.g_w && r.g_h >= desk.g_h)
        {
            if (small.g_w && small.g_w < desk.g_w)
            {
                wind_set_grect(win, WF_CURRXYWH, &small);
            }
            else
            {
                set_size(0);
            }
        }
        else
        {
            small = r;
            wind_set_grect(win, WF_CURRXYWH, &desk);
        }
        again_all = 1;
        break;
    case WM_ICONIFY:
        wind_set_grect(win, WF_ICONIFY, &r);
        wind_set_str(win, WF_NAME, "Doze");
        iconified = again_all = 1;
        break;
    case WM_UNICONIFY:
        wind_set_grect(win, WF_UNICONIFY, &r);
        iconified = 0;
        again_all = 1;
        break;
    }
}
static void loop(void)
{
    double drawn = 0, named = 0, t;
    short m[8], x, e, key, k;
    while (!quit)
    {
        e = evnt_multi(MU_KEYBD | MU_MESAG | MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, m, 8, &x, &x, &x, &k, &key, &x);
        keys();
        if (e & MU_KEYBD && front && !shortcut(key, k))
        {
            character(key, k);
        }
        if (e & MU_MESAG)
        {
            message(m);
            continue;
        }
        play();
        mouse();
        t = seconds();
        if (t - drawn >= 0.015)
        {
            drawn = t;
            show();
        }
        if (t - named >= 1)
        {
            named = t;
            name();
        }
    }
}

/* ---- the beginning ---- */
static int there(const char *n)
{
    struct stat s;
    return *n && !stat(n, &s);
}
int main(int argc, char **argv)
{
    static char real[1024];
    char f[512];
    short in[11], work[57], x;
    GRECT r;
    int i;
    home[0] = (char)('A' + Dgetdrv());
    home[1] = ':';
    Dgetpath(home + 2, 0);
    if (home[strlen(home) - 1] != '\\')
    {
        strcat(home, "\\");
    }
    load_inf();
    if (argc > 1 && argv[1][0] != '-')          /* an image that was dropped on Doze */
    {
        cut(disk[2], argv[1]);
    }
    if (!pcrun_make(memory, cores))             /* first of all: see pcrun.h */
    {
        return 1;
    }
    pixels = calloc(PCRUN_MOST, 4);
    before = calloc(PCRUN_MOST, 4);
    if (!pixels || !before || appl_init() < 0)
    {
        pcrun_end();
        return 1;
    }
    vdi = graf_handle(&cw, &ch, &x, &x);
    for (i = 0; i < 10; i++)
    {
        in[i] = 1;
    }
    in[10] = 2;
    v_opnvwk(in, &vdi, work);
    all.g_w = (short)(work[0] + 1);
    all.g_h = (short)(work[1] + 1);
    vq_extnd(vdi, 1, work);
    wind_get_grect(0, WF_WORKXYWH, &desk);
    if (work[4] != 32 || !make_menu())
    {
        ask(1, "[1][This version of Doze needs a screen|with 32 bits for a pixel. On others the|one for the 68030 runs.][ Cancel ]");
        goto out;
    }
    menu_bar(menu, 1);
    graf_mouse(ARROW, NULL);
    pcrun_card(card);
    if (!there(disk[2]))
    {
        snprintf(disk[2], sizeof disk[2], "%.240sC.IMG", home);
    }
    if (!folder[0])
    {
        snprintf(folder, sizeof folder, "%.240sDRIVE_D", home);
        folder[there(folder) ? 255 : 0] = 0;
    }
    if (!strcmp(folder, "-") || !folder[0] || !nv_path(folder, real, sizeof real))
    {
        real[0] = 0;
    }
    while (!there(disk[2]) || !pcrun_start(disk[2], real))
    {
        ask(1, "[1][Doze needs a hard disk image.|Please choose C.IMG.|It is looked for beside Doze.][  OK  ]");
        if (!pick("Hard disk image for C", f))
        {
            goto out;
        }
        cut(disk[2], f);
    }
    for (i = 0; i < 2; i++)
    {
        if (disk[i][0] && !pcrun_floppy(i, disk[i]))
        {
            disk[i][0] = 0;
        }
    }
    marks();
    win = wind_create(KIND, desk.g_x, desk.g_y, desk.g_w, desk.g_h);
    if (win < 0)
    {
        ask(1, "[1][There is no window left.][ Cancel ]");
        goto out;
    }
    window_for(1, &r);
    wind_set_str(win, WF_NAME, "Doze");
    wind_open(win, (short)(desk.g_x + (desk.g_w - r.g_w) / 2), (short)(desk.g_y + (desk.g_h - r.g_h) / 3), r.g_w, r.g_h);
    loop();
    save_inf();
    pointer(0);
    wind_close(win);
    wind_delete(win);
out:
    if (menu)
    {
        menu_bar(menu, 0);
    }
    pcrun_end();
    if (speaker > 0)
    {
        Fclose((short)speaker);
    }
    v_clsvwk(vdi);
    if (once_more)
    {
        snprintf(f, sizeof f, "%.240sDOZE.PRG", home);
        shel_write(1, 1, 1, f, "");
    }
    appl_exit();
    return 0;
}
