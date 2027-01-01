/* Doze: the files of the folder that is the PC's drive D:, through GEMDOS
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE */
#include "doze.h"
#include <tos.h>
#include <string.h>

long gemdos_call(int number, const char *kinds, ...);           /* spasm's library */
static DTA dta;
static u8 is_open[256];         /* by GEMDOS's handle */

/* GEMDOS's numbers are DOS's, turned round and 31 further down */
static int dos_error(long e)
{
    if (e >= 0)
    {
        return 0;
    }
    return e <= -32 && e >= -49 ? (int)(-e - 31) : 5;
}
static void found(FOUND_ *f)
{
    strncpy(f->name, dta.d_fname, 13);
    f->name[13] = 0;
    f->attr = (u8)(dta.d_attrib & 0x37);
    f->time = dta.d_time;
    f->date = dta.d_date;
    f->size = f->attr & 16 ? 0 : (u32)dta.d_length;
}
static int search(const char *mask, FOUND_ *f)  /* mask 0: the next one */
{
    DTA *old = Fgetdta();
    long r;
    Fsetdta(&dta);
    r = mask ? Fsfirst(mask, 0x17) : Fsnext();
    Fsetdta(old);
    if (r < 0)
    {
        return 0;
    }
    found(f);
    return 1;
}
int host_first(const char *folder, FOUND_ *f)
{
    char mask[300];
    int n = (int)strlen(folder);
    strcpy(mask, folder);
    strcpy(mask + n, n && folder[n - 1] == '\\' ? "*.*" : "\\*.*");
    return search(mask, f);
}
int host_next(FOUND_ *f)
{
    return search(0, f);
}
int host_info(const char *path, FOUND_ *f)
{
    return search(path, f);
}
void host_now(FOUND_ *f)
{
    f->time = (u16)Tgettime();
    f->date = (u16)Tgetdate();
}
/* mode: 0 read, 1 write, 2 both, 3 a new file. The handle, or a negative number of DOS */
int host_open(const char *path, int mode, int attr)
{
    long h;
    if (mode == 3)
    {
        h = Fcreate(path, attr & 7);
        if (h > 0 && !(attr & 1))               /* some GEMDOSes let one only write to it */
        {
            Fclose((int)h);
            h = Fopen(path, 2);
        }
    }
    else
    {
        h = Fopen(path, mode ? 2 : 0);          /* DOS programs also read from what they have opened for writing */
    }
    if (h < 0)
    {
        return -dos_error(h);
    }
    if (h < 256)
    {
        is_open[h] = 1;
    }
    return (int)h;
}
void host_close(int h)
{
    if (h >= 0 && h < 256 && is_open[h])
    {
        is_open[h] = 0;
        Fclose(h);
    }
}
void host_closeall(void)
{
    int h;
    for (h = 0; h < 256; h++)
    {
        host_close(h);
    }
}
static long longer(int h, u32 size)             /* GEMDOS cannot go behind the end: zeros up to there */
{
    static const u8 none[512];
    long end = Fseek(0, h, 2), r;
    while (end >= 0 && (u32)end < size)
    {
        r = size - (u32)end > 512 ? 512 : (long)(size - (u32)end);
        r = Fwrite(h, r, none);
        if (r <= 0)
        {
            return r < 0 ? r : -39;
        }
        end += r;
    }
    return end;
}
int host_io(int h, int write, u32 pos, int n, u8 *p)
{
    long r = Fseek((long)pos, h, 0);
    if (r != (long)pos)
    {
        if (!write)
        {
            return 0;
        }
        r = longer(h, pos);
        if (r < 0)
        {
            return -dos_error(r);
        }
        Fseek((long)pos, h, 0);
    }
    r = write ? Fwrite(h, (long)n, p) : Fread(h, (long)n, p);
    return r < 0 ? -dos_error(r) : (int)r;
}
void host_cut(int h, u32 size)                  /* the file's new end. TOS cannot make a file shorter; MiNT and SpriNT can */
{
    long n = (long)size, end = Fseek(0, h, 2);
    if (end > n)
    {
        gemdos_call(260, "wlw", h, (long)&n, 0x4604);           /* Fcntl, FTRUNCATE */
    }
    else
    {
        longer(h, size);
    }
}
int host_dir(const char *path, int make)
{
    return dos_error(make ? Dcreate(path) : Ddelete(path));
}
int host_delete(const char *path)
{
    return dos_error(Fdelete(path));
}
int host_rename(const char *from, const char *to)
{
    return dos_error(Frename(0, from, to));
}
int host_attr(const char *path, int attr)
{
    return dos_error(Fattrib(path, 1, attr));
}
void host_room(long *kb)                        /* all, free */
{
    unsigned long d[4];
    u32 unit;
    int drive = share[0] && share[1] == ':' ? (share[0] & 31) : 0;
    kb[0] = kb[1] = 0;
    if (Dfree(d, drive) < 0)
    {
        return;
    }
    unit = (u32)(d[2] * d[3]);
    while (unit >= 2048)
    {
        unit >>= 1;
        d[0] <<= 1;
        d[1] <<= 1;
    }
    kb[0] = (long)(unit == 1024 ? d[1] : d[1] / 2);
    kb[1] = (long)(unit == 1024 ? d[0] : d[0] / 2);
}
