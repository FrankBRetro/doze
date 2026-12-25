/* The PC on the host, with the plain interpreter: to see whether the machine is right before there is compiled code.
   hostpc image script      script: "run N" (ticks of 18.2 Hz), "type TEXT", "key SCAN", "mouse DX DY B", "shot FILE", "text", "regs"
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later */
#include "../src/doze.h"
#include "emu/x86.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static FILE *dk; static u32 dn; static long per = 20000; static int trace;
u32 dsk_size(int d) { return d == 0x80 ? dn : 0; }
int dsk_io(int d, int w, u32 l, int n, u8 *p) { fseek(dk, (long)l * 512, 0); return w ? fwrite(p, 512, n, dk) != n : fread(p, 512, n, dk) != n; }
void clock_now(int *t) { t[0] = 2026; t[1] = 12; t[2] = 25; t[3] = 20; t[4] = 15; t[5] = 30; }
void ram_changed(u32 a, u32 n) { }
void pc_type(int scan, int ascii);
static int rd(uint32_t a) { if (vplanar && (a & 0xf0000) == 0xa0000) return vga_rd(a); return ram[a]; }
static void wr(uint32_t a, int v) { if (vplanar && (a & 0xf0000) == 0xa0000) { vga_wr(a, v); return; } if (a < 0xc0000 || a >= 0x100000) ram[a] = v; }
static void in(void) { for (int i = 0; i < 8; i++) cpu.r[i] = x->r[i]; for (int i = 0; i < 4; i++) cpu.s[i] = x->s[i]; cpu.ip = x->ip; cpu.fl = x->fl; }
static void out(void) { for (int i = 0; i < 8; i++) x->r[i] = cpu.r[i]; for (int i = 0; i < 4; i++) x->s[i] = cpu.s[i]; x->ip = cpu.ip; x->fl = cpu.fl; }
static long cnt[256], cnt2[256]; static void trap(int n) { in(); cnt[n]++; if (trace) fprintf(stderr, "int %02x ax %04x bx %04x cx %04x dx %04x es %04x ds %04x\n", n, rAX, rBX, rCX, rDX, sES, sDS); pc_trap(n); out(); }
static uint64_t steps;
static void ticks(int n) { while (n--) { for (long i = 0; i < per; i++) { if (halted || !(i & 63)) { if (x->fl & 512) { in(); int k = pc_int(); if (k >= 0) { int_to(k); halted = 0; x->halt = 0; } out(); } } if (halted || x->halt) { halted = 1; x->halt = 0; break; } x_step(); steps++; } pc_tick(); } }
static void shot(const char *f) {
    int w, h, p; vsize(&w, &h, &p); FILE *o = fopen(f, "wb"); fprintf(o, "P6 %d %d 255\n", w, h);
    for (int y = 0; y < h; y++) for (int xx = 0; xx < w; xx++) { int c = 0; u8 rgb[3];
        if (vmode < 4 || vmode == 7) { int cw = vmode < 2 ? 40 : 80; u32 a = (vmode == 7 ? 0xb0000 : 0xb8000) + (vstart + (y >> 4) * cw + (xx >> 3)) * 2; c = font16[ram[a]][y & 15] >> (7 - (xx & 7)) & 1 ? ram[a + 1] & 15 : ram[a + 1] >> 4 & 7; }
        else if (vplanar) { u8 *q = vplane + (((vstart + y * (w >> 3) + (xx >> 3)) & 0xffff) << 2); for (int i = 0; i < 4; i++) c |= (q[i] >> (7 - (xx & 7)) & 1) << i; }
        else if (vmode == 0x11) c = ram[0xa0000 + vstart + y * 80 + (xx >> 3)] >> (7 - (xx & 7)) & 1; else if (vmode == 6) c = ram[0xb8000 + (y & 1) * 0x2000 + (y >> 1) * 80 + (xx >> 3)] >> (7 - (xx & 7)) & 1;
        int d = vmode == 0x13 ? ram[0xa0000 + y * 320 + xx] : vga_pal[c]; for (int i = 0; i < 3; i++) rgb[i] = dac[d][i] * 255 / 63; fwrite(rgb, 1, 3, o); }
    fclose(o);
}
static void text(void) { for (int y = 0; y < 25; y++) { char b[82]; int n = 0; for (int i = 0; i < 80; i++) { int c = ram[0xb8000 + vstart * 2 + (y * 80 + i) * 2]; b[i] = c >= 32 && c < 127 ? c : c ? '#' : ' '; if (b[i] != ' ') n = i + 1; } b[n] = 0; if (n) puts(b); } }
int main(int argc, char **argv) {
    dk = fopen(argv[1], "r+b"); fseek(dk, 0, 2); dn = ftell(dk) / 512; ram = calloc(1, RAMSIZE + 65536); vplane = calloc(1, 262144); if (getenv("PER")) per = atol(getenv("PER")); trace = getenv("TRACE") != 0;
    x->rd = rd; x->wr = wr; x->in = pc_in; x->out = pc_out; x->trap = trap; pc_init(); pc_boot(); out();
    FILE *s = argc > 2 ? fopen(argv[2], "r") : stdin; char l[300]; while (s && fgets(l, 300, s)) { l[strcspn(l, "\n")] = 0; int a, b, c; char *q = strchr(l, ' '); q = q ? q + 1 : l;
        if (!strncmp(l, "run", 3)) ticks(atoi(q)); else if (!strncmp(l, "shot", 4)) shot(q); else if (!strcmp(l, "text")) text(); else if (!strncmp(l, "key", 3)) { int k = strtol(q, 0, 16); pc_key(k); ticks(1); pc_key(k | 128); ticks(1); }
        else if (!strncmp(l, "type", 4)) { static const char *m = "\0\0331234567890-=\010\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 "; for (; *q; q++) { int k = 0; int ch = *q; for (int i = 0; i < 58; i++) if (m[i] == tolower(ch)) k = i; pc_type(k ? k : 0x35, ch); ticks(1); pc_key((k ? k : 0x35) | 128); ticks(1); } pc_key(0x1c); ticks(1); pc_key(0x9c); ticks(1); }
        else if (!strncmp(l, "dump", 4)) { int sg, of; sscanf(q, "%x:%x %d", &sg, &of, &c); FILE *f = fopen("dump.bin", "wb"); fwrite(ram + sg * 16 + of, 1, c, f); fclose(f); }
        else if (!strncmp(l, "mouse", 5)) { sscanf(q, "%d %d %d", &a, &b, &c); pc_mouse(a, b, c); ticks(1); } else if (!strncmp(l, "trace", 5)) trace = atoi(q);
        else if (!strcmp(l, "regs")) printf("cs:ip %04x:%04x ss:sp %04x:%04x ds %04x es %04x ax %04x bx %04x cx %04x dx %04x fl %04x halted %d mode %x steps %lu\n", x->s[1], x->ip, x->s[2], x->r[4], x->s[3], x->s[0], x->r[0], x->r[3], x->r[1], x->r[2], x->fl, halted, vmode, steps); }
    fflush(stdout); return 0;
}
