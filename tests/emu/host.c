/* Runs TESTER.TOS on the host and compares the compiled code with the interpreter in x86.c.
   host [-c 0-3] [-prof] TESTER.TOS image slices [flags]    -c 1: each slice and BIOS call; 2: also each time a block is looked up; 3: memory, too
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later */
#include "cpu.h"
#include "x86.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <strings.h>
uint32_t io_rd(uint32_t a, int n) { (void)a; (void)n; return 0; } void io_wr(uint32_t a, uint32_t v, int n) { (void)a; (void)v; (void)n; }
extern uint32_t *prof;
static uint32_t brk_, base; static int running = 1, check, shot, frame, retcode; static const char *shotname;
static struct { char n[24]; uint32_t a; } sy[4000]; static int nsy;
static uint32_t S(const char *n) { for (int i = 0; i < nsy; i++) if (!strcmp(sy[i].n, n)) return sy[i].a; fprintf(stderr, "no symbol %s\n", n); exit(2); }
void fault(int v, const char *w) { fprintf(stderr, "68000 exception %d at %x (%s) frame %d\n", v, pc - base, w ? w : "", frame); for (int i = 0; i < 16; i++) fprintf(stderr, "%x%c", R[i], i % 8 == 7 ? '\n' : ' '); int b = 0; for (int i = 1; i < nsy; i++) if (sy[i].a <= pc && (sy[b].a > pc || sy[i].a > sy[b].a)) b = i; fprintf(stderr, "in %s+%x\n", sy[b].n, pc - sy[b].a); exit(3); }
static char *gs(uint32_t a) { return (char *)mem + a; }
static FILE *fh[20];
static char *host(const char *g) { static char o[600]; if (strchr(g, '/')) return strcpy(o, g); DIR *d = opendir("."); struct dirent *e; strcpy(o, g); while (d && (e = readdir(d))) if (!strcasecmp(e->d_name, g)) strcpy(o, e->d_name); if (d) closedir(d); return o; }
void trap_hook(int n) {
    uint32_t sp = R[15]; int f = rd(sp, 2); uint32_t r = 0;
#define A2(o) rd(sp + o, 2)
#define A4(o) rd(sp + o, 4)
    if (n == 1) switch (f) {
        case 0: running = 0; break; case 0x4c: running = 0; retcode = A2(2); break;
        case 2: putchar(A2(2)); break; case 9: fputs(gs(A4(2)), stdout); break; case 0x4a: break;
        case 0x44: case 0x48: { uint32_t k = A4(2); if (k == 0xffffffff) { r = memsize - 65536 - brk_; break; } r = brk_; brk_ = (brk_ + k + 15) & ~15u; if (brk_ > memsize - 65536) { brk_ = r; r = 0; } break; }
        case 0x49: break; case 0x3d: case 0x3c: { int h = 6; while (fh[h]) h++; fh[h] = fopen(host(gs(A4(2))), f == 0x3d ? (A2(6) ? "r+b" : "rb") : "wb"); r = fh[h] ? h : -33; break; }
        case 0x3e: if (A2(2) > 5) { fclose(fh[A2(2)]); fh[A2(2)] = 0; } break; case 0x3f: r = fread(gs(A4(8)), 1, A4(4), fh[A2(2)]); break;
        case 0x40: r = fwrite(gs(A4(8)), 1, A4(4), A2(2) < 6 ? stdout : fh[A2(2)]); break; case 0x42: fseek(fh[A2(6)], (int32_t)A4(2), A2(8)); r = ftell(fh[A2(6)]); break;
        default: r = -32;
    } else if (n == 14 && f == 38 && getenv("PLAIN")) { R[15] -= 4; wr(R[15], pc, 4); pc = rd(sp + 2, 4); return; } else r = 0;
    R[0] = r;
}
/* ---- the comparison: the interpreter has memory of its own. The BIOS runs once only: its results are copied */
static uint8_t *rr; static X86 z; static uint32_t s_ram, s_cpu, s_ctx, s_planar; static long n_ref, cyc0; static int full, trapped, synced;
static struct { uint32_t a; int v; } qi[65536]; static unsigned ih, it;
static uint32_t C(int o) { return s_ctx + o; }
static int planar(void) { return mem[s_planar]; }
static void bad(const char *w);
/* the reference has a display of its own: planes and the registers that matter for them */
static uint8_t vp[262144], vg[16], vs[8], vl[4], vgi, vsi; static uint32_t s_vp, s_gc, s_sq, s_la, s_gi, s_si;
static void v_sync(void) { memcpy(vg, mem + s_gc, 16); memcpy(vs, mem + s_sq, 8); memcpy(vl, mem + s_la, 4); vgi = mem[s_gi]; vsi = mem[s_si]; if (planar()) memcpy(vp, mem + rd(s_vp, 4), 262144); }
static void v_same(const char *w) { if (!planar()) return; uint8_t *p = mem + rd(s_vp, 4); if (memcmp(p, vp, 262144)) for (int i = 0; i < 262144; i++) if (p[i] != vp[i]) { printf("plane %d, %04x: %02x, want %02x  gc %02x %02x %02x %02x %02x %02x .. %02x seq %02x\n", i & 3, i >> 2, p[i], vp[i], vg[0], vg[1], vg[2], vg[3], vg[4], vg[5], vg[8], vs[2]); bad(w); } if (memcmp(mem + s_la, vl, 4)) bad("the latches"); }
static int z_rd(uint32_t a) { if (!planar() || (a & 0xf0000) != 0xa0000) return rr[a]; uint8_t *p = vp + (a & 0xffff) * 4; memcpy(vl, p, 4); if (!(vg[5] & 8)) return p[vg[4] & 3]; int v = 0; for (int b = 0; b < 8; b++) { int ok = 1; for (int i = 0; i < 4; i++) if (vg[7] >> i & 1 && (p[i] >> b & 1) != (vg[2] >> i & 1)) ok = 0; v |= ok << b; } return v; }
static void z_wr(uint32_t a, int v) {
    if (!planar() || (a & 0xf0000) != 0xa0000) { rr[a] = v; return; } uint8_t *p = vp + (a & 0xffff) * 4; int w = vg[5] & 3, rot = vg[3] & 7, f = vg[3] >> 3 & 3, x = (v >> rot | v << (8 - rot)) & 255;
    for (int i = 0; i < 4; i++) if (vs[2] >> i & 1) for (int b = 0; b < 8; b++) { int l = vl[i] >> b & 1, n, m = vg[8] >> b & 1, sr = vg[0] >> i & 1; if (w == 1) n = l; else { if (w == 0) n = vg[1] >> i & 1 ? sr : x >> b & 1; else if (w == 2) n = v >> i & 1; else { n = sr; m &= x >> b & 1; } if (w != 3) n = f == 1 ? n & l : f == 2 ? n | l : f == 3 ? n ^ l : n; if (!m) n = l; } p[i] = (p[i] & ~(1 << b)) | n << b; } }
static void z_out(int p, int v) { if (p == 0x3ce) vgi = v; else if (p == 0x3c4) vsi = v; else if (p == 0x3cf) vg[vgi & 15] = v; else if (p == 0x3c5) vs[vsi & 7] = v; }
static int z_in(int p) { if (it == ih) bad("the reference reads a port more often"); return qi[it++ & 65535].v; } static void z_trap(int n) { trapped = 1; }
static uint32_t hist[64]; static int nh; static int q_sp, q_bp, q_fl; static uint16_t q[8], qs[4]; static int q_ip;
static int flags(int o) {       /* from the CTX, as getfl does it */
    int f = mem[C(1)], r = mem[C(29)], a = rd(C(24), 2) ^ rd(C(26), 2) ^ rd(C(28), 2), p = r; p ^= p >> 4; p ^= p >> 2; p ^= p >> 1; return (f & 1) | (f & 2 ? 2048 : 0) | (f & 4 ? 64 : 0) | (f & 8 ? 128 : 0) | (p & 1 ? 0 : 4) | (a & 16) | rd(C(30), 2) | rd(C(32), 2) | 2; }
static void regs_live(void) { uint32_t ssb = rd(C(8), 4); q[0] = R[2]; q[1] = R[3]; q[2] = R[4]; q[3] = R[5]; q[4] = R[12] - ssb; q[5] = R[13] - ssb; q[6] = R[6]; q[7] = R[7]; for (int i = 0; i < 4; i++) qs[i] = rd(C(16) + 2 * i, 2); q_ip = R[0] & 0xffff; q_fl = flags(0); }
static void regs_cpu(void) { for (int i = 0; i < 8; i++) q[i] = rd(s_cpu + 4 * i, 4); for (int i = 0; i < 4; i++) qs[i] = rd(s_cpu + 32 + 2 * i, 2); q_ip = rd(s_cpu + 40, 2); q_fl = rd(s_cpu + 42, 2); }
static int log_; static void line(const char *w, uint16_t *r, uint16_t *s, int ip, int fl) { fprintf(log_ ? stderr : stdout, "  %s cs:ip %04x:%04x ax %04x cx %04x dx %04x bx %04x sp %04x bp %04x si %04x di %04x es %04x ss %04x ds %04x fl %04x\n", w, s[1], ip, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], s[0], s[2], s[3], fl); }
static void bad(const char *w) { printf("%s: slice %d, instruction %ld\n", w, frame, n_ref); line("want", z.r, z.s, z.ip, z.fl); line("got ", q, qs, q_ip, q_fl); printf("  undefined %04x  the last ones:", z.undef); for (int i = 44; i < 64; i++) { uint32_t h = hist[(nh + i) & 63]; printf(" %04x:%04x", h >> 16, h & 0xffff); } uint32_t h = hist[(nh - 1) & 63]; printf("\n  the last code:"); for (int i = 0; i < 12; i++) printf(" %02x", rr[(h >> 16) * 16 + (h & 0xffff) + i]); printf("\n"); exit(1); }
static void zstep(void) { hist[nh++ & 63] = (uint32_t)z.s[1] << 16 | z.ip; x_step(); n_ref++; }
static void same(const char *w) {
    if (!full) for (int i = 0; i < 8; i++) if (!((q[i] ^ z.r[i]) & ~0x814)) z.r[i] = q[i];     /* PF, AF, OF of a PUSHF */

    int u = z.undef | (full ? 0 : 0x14), m = (full ? 0xfd5 : 0x600) & ~u; if (!(((q_fl ^ z.fl) & m))) z.fl = (z.fl & ~u) | (q_fl & u), z.undef = 0; if (memcmp(q, z.r, 16) || memcmp(qs, z.s, 8) || q_ip != z.ip || ((q_fl ^ z.fl) & m)) bad(w); }
static void memory(const char *w) {      /* flags that were pushed may differ where they mean nothing */
    v_same(w); uint8_t *p = mem + rd(s_ram, 4); if (!memcmp(p, rr, 0x100000)) return; uint32_t ss = z.s[2] * 16;
    for (int i = 0; i < 0x100000; i++) if (p[i] != rr[i]) { int d = p[i] ^ rr[i]; if (full ? i - ss < 0x10000 && !(d & 0x22) : i > 0 && (!(d & ~0x14) || d == 8)) { rr[i] = p[i]; continue; } printf("%05x: %02x, want %02x\n", i, p[i], rr[i]); bad(w); } }
static void sync_(void) { regs_cpu(); memcpy(z.r, q, 16); memcpy(z.s, qs, 8); z.ip = q_ip; z.fl = q_fl; z.undef = 0; z.halt = 0; memcpy(rr, mem + rd(s_ram, 4), 0x110000); v_sync(); }
static void upto(long t) { while (n_ref < t) { trapped = 0; zstep(); if (trapped) bad("a BIOS call that the compiled code has not made"); } }
/* ---- input and pictures, from a script: run N, type TEXT, key SCAN, mouse DX DY B, shot FILE, text ---- */
static FILE *sc; static int waitn; static char tq[300], *tp; static int rel; static uint32_t s_ev, s_nev;
static void ev(int a, int b, int c, int d) { uint32_t p = s_ev + rd(s_nev, 4) * 8; wr(p, a, 2); wr(p + 2, b, 2); wr(p + 4, c, 2); wr(p + 6, d, 2); wr(s_nev, rd(s_nev, 4) + 1, 4); }
static void shotx(const char *f) {
    int m = mem[S("_vmode")], w = m == 0x13 || m == 13 || m < 2 || m == 4 || m == 5 ? 320 : 640, h = m < 4 || m == 7 ? 400 : m == 16 || m == 15 ? 350 : m == 17 || m == 18 ? 480 : 200; uint8_t *rm = mem + rd(s_ram, 4), *vp = mem + rd(S("_vplane"), 4), *pal = mem + S("_vga_pal"), *dac = mem + S("_dac"), *fo = mem + S("_font16"); int st = rd(S("_vstart"), 2); FILE *o = fopen(f, "wb"); fprintf(o, "P6 %d %d 255\n", w, h);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int c = 0; if (m < 4 || m == 7) { uint32_t a = 0xb8000 + (st + (y >> 4) * (w >> 3) + (x >> 3)) * 2; c = fo[rm[a] * 16 + (y & 15)] >> (7 - (x & 7)) & 1 ? rm[a + 1] & 15 : rm[a + 1] >> 4 & 7; } else if (planar()) { uint8_t *p = vp + (((st + y * (w >> 3) + (x >> 3)) & 0xffff) << 2); for (int i = 0; i < 4; i++) c |= (p[i] >> (7 - (x & 7)) & 1) << i; } else if (m == 0x11) c = rm[0xa0000 + st + y * 80 + (x >> 3)] >> (7 - (x & 7)) & 1; int d = m == 0x13 ? rm[0xa0000 + y * 320 + x] : pal[c]; for (int i = 0; i < 3; i++) fputc(dac[d * 3 + i] * 255 / 63, o); }
    fclose(o); }
static void script(void) {
    if (tp && *tp) { static const char m[] = "\0\0331234567890-=\010\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 "; int k = 0; for (int i = 0; i < 58; i++) if (m[i] == tolower(*tp)) k = i; if (!k) k = 0x35; if (!rel) { ev(2, k, *tp, 0); rel = 1; } else { ev(1, k | 128, 0, 0); rel = 0; tp++; } return; }
    if (waitn > 0) { waitn--; return; }
    char l[300]; while (sc && fgets(l, 300, sc)) { l[strcspn(l, "\n")] = 0; char *p = strchr(l, ' '); p = p ? p + 1 : l; int a, b, c;
        if (!strncmp(l, "run", 3)) { waitn = atoi(p); return; } if (!strncmp(l, "type", 4)) { snprintf(tq, 300, "%s\r", p); tp = tq; rel = 0; return; } if (!strncmp(l, "key", 3)) { a = strtol(p, 0, 16); ev(1, a, 0, 0); ev(1, a | 128, 0, 0); return; }
        if (!strncmp(l, "kd", 2) || !strncmp(l, "ku", 2)) { ev(1, strtol(p, 0, 16) | (l[1] == 'u' ? 128 : 0), 0, 0); waitn = 2; return; }
        if (!strncmp(l, "mouse", 5)) { sscanf(p, "%d %d %d", &a, &b, &c); ev(3, a, b, c); return; } if (!strncmp(l, "shot", 4)) shotx(p);
        if (!strcmp(l, "text")) { uint8_t *rm = mem + rd(s_ram, 4) + 0xb8000; for (int y = 0; y < 25; y++) { char t[82]; int n = 0; for (int i = 0; i < 80; i++) { c = rm[(y * 80 + i) * 2]; t[i] = c >= 32 && c < 127 ? c : ' '; if (t[i] != ' ') n = i + 1; } t[n] = 0; if (n) puts(t); } } }
}
#include <signal.h>
#include <unistd.h>
static void late(int s) { fault(0, "time is up"); }
int main(int argc, char **argv) {
    if (getenv("ALARM")) { signal(SIGALRM, late); alarm(atoi(getenv("ALARM"))); }
    int a = 1; bool pr = false; memsize = getenv("RAMMB") ? (uint32_t)atoi(getenv("RAMMB")) << 20 : 0x400000; mem = calloc(1, memsize);
    while (a < argc && argv[a][0] == '-' && argv[a][1]) { if (!strcmp(argv[a], "-c")) check = atoi(argv[++a]); else if (!strcmp(argv[a], "-shot")) { shot = atoi(argv[++a]); shotname = argv[++a]; } else if (!strcmp(argv[a], "-prof")) pr = true; a++; }
    FILE *f = fopen(argv[a], "rb"); uint8_t h[28]; if (!f || fread(h, 1, 28, f) != 28) return 2;
#define H(o) (h[o] << 24 | h[o+1] << 16 | h[o+2] << 8 | h[o+3])
    uint32_t t = H(2), d = H(6), b = H(10), s = H(14); base = 0x20100; fread(mem + base, 1, t + d, f); uint8_t *sb = malloc(s); fread(sb, 1, s, f);
    for (uint32_t i = 0; i + 14 <= s; i += 14) { char *n = sy[nsy].n; memcpy(n, sb + i, 8); int ty = sb[i+8] << 8 | sb[i+9]; uint32_t v = sb[i+10] << 24 | sb[i+11] << 16 | sb[i+12] << 8 | sb[i+13]; if ((ty & 0xff) == 0x48 && i + 28 <= s) { memcpy(n + 8, sb + i + 14, 14); i += 14; } if (!(ty & 0x0700)) continue; sy[nsy++].a = base + v; }
    { uint32_t o = 0; for (int i = 0; i < 4; i++) o = o << 8 | fgetc(f); if (o) { uint32_t p = base + o; wr(p, rd(p, 4) + base, 4); int c; while ((c = fgetc(f)) > 0) { if (c == 1) { p += 254; continue; } p += c; wr(p, rd(p, 4) + base, 4); } } }
    uint32_t bp = base - 256; char tail[200] = ""; for (int i = a + 1; i < argc; i++) { strcat(tail, " "); strcat(tail, argv[i]); } full = argc > a + 3 && strchr(argv[a + 3], (int)115) != 0;
    wr(bp, bp, 4); wr(bp + 4, memsize - 65536, 4); wr(bp + 8, base, 4); wr(bp + 12, t, 4); wr(bp + 16, base + t, 4); wr(bp + 20, d, 4); wr(bp + 24, base + t + d, 4); wr(bp + 28, b, 4); mem[bp + 128] = strlen(tail); strcpy((char *)mem + bp + 129, tail);
    brk_ = (base + t + d + b + 40000) & ~15u; set_sr(0); R[15] = memsize - 65536 - 8; wr(R[15] + 4, bp, 4); pc = base;
    { const char *c = getenv("EMU_CPU"); extern int cpu_model; if (c) cpu_model = atoi(c) % 100; } 
    if (getenv("PLAIN")) { uint32_t a7 = R[15]; set_sr(0x2000); R[15] = a7; if (cpu_model) { wr(0x5a0, 0x600, 4); wr(0x600, 0x5f435055, 4); wr(0x604, cpu_model, 4); wr(0x608, 0, 4); } while (running) step(); return retcode; }        /* any program */
    s_ram = S("_ram"); s_cpu = S("_cpu"); s_ctx = S("_ctx"); s_planar = S("_vplanar"); s_vp = S("_vplane"); s_gc = S("_vga_gc"); s_sq = S("_vga_seq"); s_la = S("_v_latch"); s_gi = S("_vga_gi"); s_si = S("_vga_si"); s_ev = S("_t_ev"); s_nev = S("_t_nev"); full = argc > a + 3 && (strchr(argv[a + 3], 101) || strchr(argv[a + 3], 115)); if (getenv("SCRIPT")) sc = fopen(getenv("SCRIPT"), "r");
    uint32_t p_begin = S("_t_begin"), p_slice = S("_t_slice"), p_run = S("_run_cpu"), p_disp = S("_t_disp"), p_exit = S("_t_exit"), p_in = S("_pc_in"), p_trap = S("_pc_trap"), r_in = 0, r_trap = 0; uint64_t c0 = 0, all = 0; int go = 0; long tot = 0;
    rr = calloc(1, 0x120000); z.rd = z_rd; z.wr = z_wr; z.in = z_in; z.out = z_out; z.trap = z_trap; x_use(&z); int from = getenv("FROM") ? atoi(getenv("FROM")) : 0; if (pr) prof = calloc(4, 0x1000000);
    int log = log_ = getenv("LOG") != 0; static long o3[512], fp3[512], n3; uint32_t S3 = S("_step386"); static uint64_t pf[100000]; static long opn[512], trn[256], nin; uint32_t p_interp = S("_interp");
    while (running) {
        if (pc == p_begin) { go = 1; c0 = cycles; if (prof) memset(prof, 0, 0x4000000); }
        else if (pc == p_slice) { if (frame < 100000) pf[frame] = cycles - c0; c0 = cycles; frame++; if (prof && frame == from) memset(prof, 0, 0x4000000); script(); }
        else if (pc == p_run) { cyc0 = (int16_t)rd(C(2), 2); if (check && go && frame >= from) { sync_(); n_ref = 0; ih = it = 0; synced = 1; } }
        else if (pc == p_exit) { tot += cyc0 - (int16_t)rd(C(2), 2); if (check && synced) { regs_live(); upto(cyc0 - (int16_t)rd(C(2), 2)); same("registers at the end"); memory("memory"); } }
        else if (pc == p_disp && check > 1 && synced) { if (log) fprintf(stderr, "%04x:%04x %d\n", R[0] >> 16, R[0] & 0xffff, (int16_t)rd(C(2), 2)); regs_live(); qs[1] = R[0] >> 16; upto(cyc0 - (int16_t)rd(C(2), 2)); same("registers"); if (check > 2) memory("memory"); }
        else if (pc == p_in && !r_in) { r_in = rd(R[15], 4); } else if (r_in && pc == r_in) { qi[ih++ & 65535].v = R[0] & 255; r_in = 0; }
        if (0) ;
        else if (pc == p_trap && !r_trap) { r_trap = rd(R[15], 4); if (check && synced) { long lim = n_ref + (check > 1 ? 60 : 40000); trapped = 0; while (!trapped && n_ref < lim) zstep(); regs_cpu(); if (!trapped) bad("a BIOS call that the reference does not make"); same("registers at a BIOS call"); memory("memory at a BIOS call"); } }
        else if (r_trap && pc == r_trap) { r_trap = 0; if (check && synced) { sync_(); ih = it = 0; } }
        if (prof && pc == S3 && frame >= from) { static uint32_t s_c3; if (!s_c3) s_c3 = S("_c3"); uint32_t l = rd(s_c3 + 44, 4) + rd(s_c3 + 32, 4); if (l > 0x4000000) l = 0; uint8_t *q_ = mem + rd(s_ram, 4) + l; int i = 0; while (q_[i] == 0x66 || (q_[i] & 0xe7) == 0x26 || q_[i] == 0xf3 || q_[i] == 0xf2) i++; if (q_[i] == 15) o3[256 + q_[i+1]]++; else if (q_[i] >= 0xd8 && q_[i] < 0xe0) fp3[(q_[i] - 0xd8) * 64 + (q_[i+1] >> 6 == 3 ? 32 + (q_[i+1] >> 3 & 7) : q_[i+1] >> 3 & 7)]++; else o3[q_[i]]++; n3++; }
        if (prof && pc == p_interp && frame >= from) { uint8_t *q_ = mem + rd(s_ram, 4) + rd(s_cpu + 34, 2) * 16 + rd(s_cpu + 40, 2); int i = 0; while ((q_[i] & 0xe7) == 0x26 || q_[i] == 0xf3 || q_[i] == 0xf2) i++; opn[(i && (q_[i-1] & 0xfe) == 0xf2 ? 256 : 0) + q_[i]]++; if (q_[i] == 15 && q_[i + 1] == 255) trn[q_[i + 2]]++; nin++; }
        if (log && pc == S("_interp")) { regs_cpu(); fprintf(stderr, " interp "); line("", q, qs, q_ip, q_fl); int l=qs[1]*16+q_ip; for(int i=0;i<8;i++) fprintf(stderr," %02x", mem[rd(s_ram,4)+l+i]); fprintf(stderr,"\n"); }
        if (getenv("KILLS") && pc == S("_kill")) { uint32_t b = rd(R[15] + 4, 4); printf("kill %05x %d at %04x:%04x\n", rd(b + 4, 4), rd(b + 8, 2), rd(C(18), 2), rd(s_cpu + 40, 2)); }
        step();
    }
    if (frame) { int l = frame / 3; uint64_t qq = 0; for (int i = frame - l; i < frame; i++) qq += pf[i]; for (int i = 0; i < frame; i++) all += pf[i]; printf("%d slices, %ld instructions, %.1f cycles each; the last third %.0f cycles a slice\n", frame, tot, (double)all / tot, (double)qq / (l ? l : 1)); }
    if (prof) { printf("%ld in protected mode:", n3); for (int k = 0; k < 24; k++) { int m = 0; for (int i = 0; i < 512; i++) if (o3[i] > o3[m]) m = i; if (!o3[m]) break; printf(" %x %ld", m, o3[m]); o3[m] = 0; } printf("\n387:"); for (int k = 0; k < 24; k++) { int m = 0; for (int i = 0; i < 512; i++) if (fp3[i] > fp3[m]) m = i; if (!fp3[m]) break; printf(" %x.%s%d %ld", 0xd8 + m / 64, m & 32 ? "r" : "m", m & 7, fp3[m]); fp3[m] = 0; } printf("\n");
        printf("%ld interpreted:", nin); for (int k = 0; k < 16; k++) { int m = 0; for (int i = 0; i < 512; i++) if (opn[i] > opn[m]) m = i; if (!opn[m]) break; printf(" %s%02x %ld", m > 255 ? "rep " : "", m & 255, opn[m]); opn[m] = 0; } printf("\nBIOS:"); for (int i = 0; i < 256; i++) if (trn[i]) printf(" %02x %ld", i, trn[i]); puts("");
        static uint64_t sm[4000]; uint64_t all = 0; uint32_t jb = rd(S("_jit_buf"), 4), jb3 = rd(S("_jit3_buf"), 4); if (!jb3) jb3 = 0xfffffff;
        for (uint32_t i = 0; i < 0x1000000; i++) if (prof[i]) { uint32_t ad = i * 2; int b2 = 3998; if (ad >= jb && ad < jb + 600000) b2 = 3999; else if (ad >= jb3 && ad < jb3 + 1000000) b2 = 3997; else for (int j = 0; j < nsy; j++) if (sy[j].a <= ad && ad < jb && (b2 == 3998 || sy[j].a > sy[b2].a)) b2 = j; sm[b2] += prof[i]; all += prof[i]; }
        for (int k = 0; k < 26; k++) { int m = 0; for (int i = 0; i < 4000; i++) if (sm[i] > sm[m]) m = i; if (!sm[m]) break; printf("%5.1f%% %s\n", 100.0 * sm[m] / all, m == 3999 ? "compiled code" : m == 3997 ? "compiled code, 32 bits" : m == 3998 ? "?" : sy[m].n); sm[m] = 0; }
        uint32_t hd = S("_heads"); static struct { uint32_t e; uint64_t c; } bl[20000]; int nb = 0; uint8_t *rm = mem + rd(s_ram, 4);
        for (int i = 0; i < 4352; i++) for (uint32_t b2 = rd(hd + 4 * i, 4); b2 && nb < 20000; b2 = rd(b2, 4)) bl[nb++].e = b2 + 16;
        for (int i = 0; i < nb; i++) { uint32_t end = jb + 600000; for (int j = 0; j < nb; j++) if (bl[j].e > bl[i].e && bl[j].e < end) end = bl[j].e; for (uint32_t a2 = bl[i].e; a2 < end; a2 += 2) bl[i].c += prof[a2 >> 1]; }
        for (int k = 0; k < 6; k++) { int m = 0; for (int i = 0; i < nb; i++) if (bl[i].c > bl[m].c) m = i; if (!bl[m].c) break; uint32_t cs = rd(bl[m].e - 4, 4), ln = rd(bl[m].e - 8, 2), li = rd(bl[m].e - 12, 4); printf("%5.1f%% block %04x:%04x:", 100.0 * bl[m].c / all, cs >> 16, cs & 0xffff); for (int i = 0; i < ln && i < 40; i++) printf(" %02x", rm[li + i]); printf("\n"); bl[m].c = 0; }
        if (jb3 != 0xfffffff) { uint32_t h3 = rd(S("_heads3"), 4), nh3 = (rd(S("_ramsize"), 4) - 0x110000) >> 8; static struct { uint32_t e; uint64_t c; } b3[60000]; nb = 0;
            for (uint32_t i = 0; i <= nh3; i++) for (uint32_t b2 = rd(h3 + 4 * i, 4); b2 && nb < 60000; b2 = rd(b2, 4)) { b3[nb].c = 0; b3[nb++].e = b2 + 16; }
            int cp(const void *x, const void *y) { uint32_t p = *(uint32_t *)x, q = *(uint32_t *)y; return p < q ? -1 : p > q; } qsort(b3, nb, 16, cp);
            for (int i = 0; i < nb; i++) { uint32_t end = i + 1 < nb ? b3[i + 1].e : b3[i].e + 2000; for (uint32_t a2 = b3[i].e; a2 < end; a2 += 2) b3[i].c += prof[a2 >> 1]; }
            for (int k = 0; k < 16; k++) { int m = 0; for (int i = 0; i < nb; i++) if (b3[i].c > b3[m].c) m = i; if (!b3[m].c) break; uint32_t ln = rd(b3[m].e - 8, 2), li = rd(b3[m].e - 12, 4); printf("%5.1f%% block %x, %d bytes:", 100.0 * b3[m].c / all, rd(b3[m].e - 4, 4), ln); for (int i = 0; i < ln && i < 110; i++) printf(" %02x", rm[li + i]); printf("\n"); b3[m].c = 0; } }
    }
    return retcode;
}
