/* Doze: a folder of the Atari's as a drive of the PC, by the interface that DOS has for networks (INT 2F, AH=11).
   DOS gives a whole path or an open file's entry in its table, and the work is done here with the files themselves.
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include <string.h>
#include <stdlib.h>
char share[160];                        /* the folder, with a \ or / at its end; empty: none */
static int letter;                      /* 'D' when DOS knows of it */
static u32 dosds, sda;                  /* DOS's data, and the part of it that says what is asked */
static u16 old_seg, old_off;
#define FN1 0x9e                        /* places in it, as DOS has them since version 4 */
#define FN2 0x11e
#define SDB 0x19e
#define FOUND 0x1b3
#define FCB1 0x22b
#define ATTR 0x24d
#define XACT 0x2dd
#define XATTR 0x2df
#define XMODE 0x2e1

static int b(u32 a) { return pc_peek(a); }
static u32 l(u32 a) { return (u32)rdw(a) | (u32)rdw(a + 2) << 16; }
static void wrl(u32 a, u32 v) { wrw(a, (int)(v & 0xffff)); wrw(a + 2, (int)(v >> 16)); }

/* ---- what has been looked up: whole folders, so that one that changes meanwhile does no harm ---- */
typedef struct { FOUND_ *f; int n; u16 key; } LIST;
static LIST list[6]; static u16 keys;
static LIST *look(const char *path)     /* of all the names in it */
{
    int i, old = 0, max = 64, h; LIST *v; FOUND_ one;
    for (i = 1; i < 6; i++) if ((u16)(keys - list[i].key) > (u16)(keys - list[old].key) || !list[i].f) old = i;
    v = &list[old]; if (v->f) free(v->f);
    v->n = 0; v->key = ++keys; v->f = malloc(max * sizeof(FOUND_)); if (!v->f) return 0;
    for (h = host_first(path, &one); h; h = host_next(&one))
    {
        if (one.name[0] == '.' && strlen(path) <= strlen(share)) continue;               /* a root has no . and .. */
        if (v->n == max) { FOUND_ *m = realloc(v->f, (max *= 2) * sizeof(FOUND_)); if (!m) break; v->f = m; }
        v->f[v->n++] = one;
    }
    return v;
}
/* "NAME.EXT" to the 11 letters of a directory entry. 0: no name for DOS */
static int to_fcb(const char *s, u8 *f)
{
    int i = 0, c; memset(f, ' ', 11);
    if (*s == '.') { for (; *s == '.' && i < 2; s++) f[i++] = '.'; return !*s; }
    for (; (c = (u8)*s) != 0 && c != '.'; s++) { if (i == 8 || c <= ' ' || strchr("\"*+,/:;<=>?[\\]|", c)) return 0; f[i++] = (u8)(c >= 'a' && c <= 'z' ? c - 32 : c); }
    if (!i) return 0; if (!c) return 1;
    for (i = 8, s++; (c = (u8)*s) != 0; s++) { if (i == 11 || c <= ' ' || strchr("\"*+,/:;<=>?[\\]|.", c)) return 0; f[i++] = (u8)(c >= 'a' && c <= 'z' ? c - 32 : c); }
    return 1;
}
/* ---- paths ---- */
static int path(u32 a, char *o)         /* DOS's "D:\DIR\NAME" to ours. 0: not on our drive */
{
    int i, n = (int)strlen(share), c, k = 2;
    if ((b(a) & 0xdf) != letter || b(a + 1) != ':') return 0;
    strcpy(o, share); if (b(a + 2) == '\\') k = 3;
    for (i = 0; i < 100 && (c = b(a + k + i)) != 0; i++) o[n + i] = (char)(c == '\\' ? PATH_SEP : c);
    o[n + i] = 0; if (i && o[n + i - 1] == PATH_SEP) o[n + i - 1] = 0; return 1;
}
/* ---- the answer ---- */
static int ok(void) { pc_carry(0); return 1; }
static int bad(int e) { rAX = (u32)(e < 1 ? 5 : e); pc_carry(1); return 1; }
static int ans(int e) { return e ? bad(e) : ok(); }
static void fill_sft(u32 s, int h, const FOUND_ *f, const char *name)
{
    u8 n[11]; int i; const char *q = strrchr(name, PATH_SEP);
    to_fcb(q ? q + 1 : name, n); pc_poke(s + 4, f->attr); wrw(s + 5, 0x8000 | 0x40 | (letter - 'A')); wrl(s + 7, 0); wrw(s + 11, h); wrw(s + 13, f->time); wrw(s + 15, f->date); wrl(s + 17, f->size); wrl(s + 21, 0);
    wrl(s + 25, 0); wrl(s + 29, 0); for (i = 0; i < 11; i++) pc_poke(s + 32 + i, n[i]);
}
#define info host_info
static int open_(int make, int mode, int attr)
{
    char p[300]; FOUND_ f; int h; u32 s = LIN(sES, rDI);
    if (!path(sda + FN1, p)) return 0;
    if (!make) { if (!info(p, &f)) return bad(2); if (f.attr & 16) return bad(5); if ((mode & 3) && (f.attr & 1)) return bad(5); }
    h = host_open(p, make ? 3 : mode & 3, attr & 0x27); if (h < 0) return bad(-h);
    if (!info(p, &f)) memset(&f, 0, sizeof f); if (make) f.size = 0;
    wrw(s + 2, (rdw(s + 2) & 0xff80) | (make ? 2 : mode & 0x7f)); fill_sft(s, h, &f, p); return ok();
}
static int find_on(void)                /* the next one that fits the block for searching */
{
    u32 d = sda + SDB; int i, at = rdw(d + 15), want = b(d + 12), key = rdw(d + 13); u8 m[11], n[11]; LIST *v = 0;
    for (i = 0; i < 6; i++) if (list[i].f && list[i].key == key) v = &list[i];
    if (!v) return bad(18);
    for (i = 0; i < 11; i++) m[i] = (u8)b(d + 1 + i);
    for (; at < v->n; at++)
    {
        FOUND_ *f = &v->f[at]; if (!to_fcb(f->name, n)) continue;
        if ((f->attr & ~want & 0x16) != 0) continue;
        for (i = 0; i < 11 && (m[i] == '?' || m[i] == n[i]); i++) ;
        if (i < 11) continue;
        wrw(d + 15, at + 1);
        for (i = 0; i < 11; i++) pc_poke(sda + FOUND + i, n[i]);
        pc_poke(sda + FOUND + 11, f->attr); for (i = 12; i < 22; i++) pc_poke(sda + FOUND + i, 0);
        wrw(sda + FOUND + 22, f->time); wrw(sda + FOUND + 24, f->date); wrw(sda + FOUND + 26, 0); wrl(sda + FOUND + 28, f->size); return ok();
    }
    wrw(d + 15, at); return bad(18);
}
static int find_first(void)
{
    char p[300], *q; int i, want = b(sda + ATTR); LIST *v; u32 d = sda + SDB; FOUND_ f;
    if (!path(sda + FN1, p)) return 0;
    if (want == 8)                      /* the disk's name */
    {
        static const char nm[] = "FOLDER     "; for (i = 0; i < 11; i++) pc_poke(sda + FOUND + i, nm[i]); pc_poke(sda + FOUND + 11, 8); for (i = 12; i < 32; i++) pc_poke(sda + FOUND + i, 0);
        pc_poke(d, 0xc0 | (letter - 'A')); wrw(d + 13, 0); return ok();
    }
    q = strrchr(p, PATH_SEP); if (!q || q < p + strlen(share) - 1) return bad(3);
    if (q > p + strlen(share) - 1) { *q = 0; if (!info(p, &f) || !(f.attr & 16)) return bad(3); } else q[1] = 0;
    v = look(p); if (!v) return bad(8);
    pc_poke(d, 0xc0 | (letter - 'A')); for (i = 0; i < 11; i++) pc_poke(d + 1 + i, b(sda + FCB1 + i));
    pc_poke(d + 12, want); wrw(d + 13, v->key); wrw(d + 15, 0); return find_on();
}
static int ours(u32 s) { return letter && (rdw(s + 5) & 0x8000) && (rdw(s + 5) & 63) == letter - 'A'; }
static int io(int write)
{
    static u8 buf[1024]; u32 s = LIN(sES, rDI), dta = LIN(rdw(sda + 14), 0) + rdw(sda + 12), pos = l(s + 21), n = rCX & 0xffff, done = 0; int h = rdw(s + 11), k, r; FOUND_ f;
    if (!ours(s)) return 0;
    if (write ? !(rdw(s + 2) & 3) : (rdw(s + 2) & 3) == 1) return bad(5);
    if (write && !n) { host_cut(h, pos); wrl(s + 17, pos); return ok(); }
    while (n)
    {
        k = n > 1024 ? 1024 : (int)n;
        if (write) { pc_from(buf, dta + done, k); r = host_io(h, 1, pos + done, k, buf); }
        else { r = host_io(h, 0, pos + done, k, buf); if (r > 0) pc_to(dta + done, buf, r); }
        if (r < 0) return bad(-r);
        done += r; n -= r; if (r < k) break;
    }
    wrl(s + 21, pos + done);
    if (write) { if (pos + done > l(s + 17)) wrl(s + 17, pos + done); host_now(&f); wrw(s + 13, f.time); wrw(s + 15, f.date); wrw(s + 5, rdw(s + 5) & ~0x40); }
    rCX = done; return ok();
}
static int asked(void)
{
    char p[300], q[300]; FOUND_ f; u32 s = LIN(sES, rDI); int i; long z[2];
    switch (rAL)
    {
    case 0x01: case 0x02: if (!path(sda + FN1, p)) return 0; return ans(host_dir(p, 0));
    case 0x03: case 0x04: if (!path(sda + FN1, p)) return 0; return ans(host_dir(p, 1));
    case 0x05: if (!path(sda + FN1, p)) return 0; if (strlen(p) < strlen(share)) return ok(); return ans(p[strlen(p) - 1] == PATH_SEP || (info(p, &f) && (f.attr & 16)) ? 0 : 3);
    case 0x06:
        if (!ours(s)) return 0;
        i = rdw(s); if (i) wrw(s, i - 1); if (i <= 1) { host_close(rdw(s + 11)); } return ok();
    case 0x07: return ours(s) ? ok() : 0;
    case 0x08: return io(0);
    case 0x09: return io(1);
    case 0x0a: case 0x0b: return ours(s) ? ok() : 0;
    case 0x0c:
        if ((pc_peek(LIN(sES, rDI)) & 0xdf) != letter) return 0;
        host_room(z); rAX = 64; rCX = 512; rBX = z[0] > 2097000 ? 65535 : (u32)(z[0] / 32); rDX = z[1] > 2097000 ? 65535 : (u32)(z[1] / 32); return ok();      /* in KB; clusters of 32K */
    case 0x0e: if (!path(sda + FN1, p)) return 0; return ans(host_attr(p, rdw(LIN(sSS, rSP + 6)) & 0x27));
    case 0x0f:
        if (!path(sda + FN1, p)) return 0;
        if (strlen(p) <= strlen(share)) { rAX = 16; return ok(); }
        if (!info(p, &f)) return bad(2); rAX = f.attr; rBX = f.size >> 16; rDI = f.size & 0xffff; rCX = f.time; rDX = f.date; return ok();
    case 0x11: if (!path(sda + FN1, p) || !path(sda + FN2, q)) return 0; if (strchr(p, '?') || strchr(p, '*')) return bad(5); return ans(host_rename(p, q));
    case 0x13:
        if (!path(sda + FN1, p)) return 0;
        if (!strchr(p, '?') && !strchr(p, '*')) return ans(host_delete(p));
        {
            LIST *v; char *e = strrchr(p, PATH_SEP); u8 m[11], n[11]; int k, any = 0; if (!e) return bad(3);
            if (e > p + strlen(share) - 1) *e = 0; else e[1] = 0;
            v = look(p); if (!v) return bad(8); for (i = 0; i < 11; i++) m[i] = (u8)b(sda + FCB1 + i);
            for (k = 0; k < v->n; k++) if (!(v->f[k].attr & 0x17) && to_fcb(v->f[k].name, n)) { for (i = 0; i < 11 && (m[i] == '?' || m[i] == n[i]); i++) ; if (i == 11) { int j = (int)strlen(p); strcpy(q, p); if (q[j - 1] != PATH_SEP) { q[j++] = PATH_SEP; q[j] = 0; } strcpy(q + j, v->f[k].name); if (!host_delete(q)) any = 1; } }
            return ans(any ? 0 : 2);
        }
    case 0x16: return open_(0, rdw(LIN(sSS, rSP + 6)), 0);
    case 0x17: case 0x18: return open_(1, 2, rdw(LIN(sSS, rSP + 6)));
    case 0x1b: case 0x19: return find_first();
    case 0x1c: case 0x1a: if ((b(sda + SDB) & 0xc0) != 0xc0 || (b(sda + SDB) & 63) != letter - 'A') return 0; return find_on();
    case 0x21: if (!ours(s)) return 0; { u32 v = l(s + 17) + (rCX << 16 | (rDX & 0xffff)); wrl(s + 21, v); rDX = v >> 16; rAX = v & 0xffff; } return ok();
    case 0x2e:
        if (!path(sda + FN1, p)) return 0; i = rdw(sda + XACT);
        { int there = info(p, &f) && !(f.attr & 16), r; if (there && (i & 15) == 0) return bad(80); if (!there && !(i & 0xf0)) return bad(2); r = open_(!there || (i & 15) == 2, rdw(sda + XMODE), rdw(sda + XATTR)); rCX = there ? (i & 15) == 2 ? 3 : 1 : 2; return r; }
    }
    return 0;
}
/* A drive more in DOS's table of them. That is made anew while DOS starts: this is done again whenever ours is not there. 0: not that far yet */
static int drive_in(void)
{
    u32 cds, e; int n, last;
    if (!dosds || !share[0] || share[0] == '-') return 0;
    cds = LIN(rdw(dosds + 0x26 + 0x18), rdw(dosds + 0x26 + 0x16)); last = b(dosds + 0x26 + 0x21);
    if (last < 4 || last > 26 || b(cds + 2 * 0x58) != 'C' || b(cds + 2 * 0x58 + 1) != ':') return 0;
    if (letter && rdw(cds + (letter - 'A') * 0x58 + 0x43) & 0x8000) return 1;
    letter = 0; for (n = 3; n < last && rdw(cds + n * 0x58 + 0x43); n++) ;
    if (n == last) return 0;
    e = cds + n * 0x58; for (last = 0; last < 0x58; last++) pc_poke(e + last, 0);
    pc_poke(e, 'A' + n); pc_poke(e + 1, ':'); pc_poke(e + 2, '\\'); wrw(e + 0x43, 0xc000); wrl(e + 0x49, 0xffffffffUL); wrw(e + 0x4d, 0xffff); wrw(e + 0x4f, 2);
    if (!old_seg) { old_off = (u16)rdw(0x2f * 4); old_seg = (u16)rdw(0x2f * 4 + 2); wrw(0x2f * 4, 0x360); wrw(0x2f * 4 + 2, 0xf000); }
    letter = 'A' + n; return 1;
}
/* INT 2F, before DOS has it. 1: done */
int folder_int(void)
{
    if (rAH == 0x11 && letter) { u32 ax = rAX; if (asked()) return 1; rAX = ax; }
    sCS = old_seg; cpu.ip = old_off; return 0;
}
void folder_start(void) { dosds = LIN(sDS, 0); sda = dosds + 0x320; drive_in(); }       /* DOS's data is at DS */
int folder_there(void) { return dosds ? drive_in() ? 2 : 1 : 0; }   /* 0: DOS has to be asked where its data is, 2: the drive is there */
void folder_reset(void) { letter = 0; dosds = 0; old_seg = 0; host_closeall(); }
