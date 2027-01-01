/* Doze's tests: a folder of this computer as the PC's drive. Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later */
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <strings.h>
static char hd_[400]; static DIR *hdir; static int hopen[64], nhopen;
static const char *hname(const char *p)         /* the same path with the capitals that are really there */
{
    static char o[400]; char d[400]; int k = (int)strlen(share); strcpy(o, share); p += k;
    while (*p) { const char *e = strchr(p, '/'); int n = e ? e - p : (int)strlen(p); snprintf(d, sizeof d, "%.*s", n, p); DIR *q = opendir(o); struct dirent *t; while (q && (t = readdir(q))) if (!strcasecmp(t->d_name, d)) { strcpy(d, t->d_name); break; } if (q) closedir(q); strcat(o, d); p += n; if (*p) { strcat(o, "/"); p++; } }
    return o;
}
static void hstat(const struct stat *s, FOUND_ *f) { struct tm *t = localtime(&s->st_mtime); f->attr = S_ISDIR(s->st_mode) ? 16 : 32; f->size = S_ISDIR(s->st_mode) ? 0 : s->st_size; f->time = t->tm_hour << 11 | t->tm_min << 5 | t->tm_sec / 2; f->date = (t->tm_year - 80) << 9 | (t->tm_mon + 1) << 5 | t->tm_mday; }
int host_next(FOUND_ *f) { struct dirent *e; struct stat s; char b[700]; while (hdir && (e = readdir(hdir))) { if (strlen(e->d_name) > 13) continue; snprintf(b, sizeof b, "%s/%s", hd_, e->d_name); if (stat(b, &s)) continue; strcpy(f->name, e->d_name); hstat(&s, f); return 1; } if (hdir) closedir(hdir); hdir = 0; return 0; }
int host_first(const char *p, FOUND_ *f) { if (hdir) closedir(hdir); strcpy(hd_, hname(p)); hdir = opendir(hd_); return host_next(f); }
int host_info(const char *p, FOUND_ *f) { struct stat s; if (stat(hname(p), &s)) return 0; hstat(&s, f); return 1; }
void host_now(FOUND_ *f) { struct stat s = { 0 }; s.st_mtime = time(0); hstat(&s, f); }
int host_open(const char *p, int m, int a) { int h = open(hname(p), m == 0 ? O_RDONLY : m == 3 ? O_RDWR | O_CREAT | O_TRUNC : O_RDWR, 0644); (void)a; if (h < 0) return -2; hopen[nhopen++ & 63] = h; return h; }
void host_close(int h) { close(h); }
int host_io(int h, int w, u32 pos, int n, u8 *p) { lseek(h, pos, 0); int r = w ? write(h, p, n) : read(h, p, n); return r < 0 ? -5 : r; }
void host_cut(int h, u32 n) { ftruncate(h, n); }
void host_closeall(void) { }
int host_dir(const char *p, int m) { return (m ? mkdir(hname(p), 0755) : rmdir(hname(p))) ? 5 : 0; }
int host_delete(const char *p) { return unlink(hname(p)) ? 2 : 0; }
int host_rename(const char *a, const char *b) { char x[400]; strcpy(x, hname(a)); return rename(x, hname(b)) ? 5 : 0; }
int host_attr(const char *p, int a) { (void)p; (void)a; return 0; }
void host_room(long *k) { k[0] = k[1] = 500000; }
