/* The PC on the host, with Doze's own interpreters, for the 386 and DPMI.
   host386 image script      script: "run N" (ticks of 18.2 Hz), "type TEXT", "key SCAN", "mouse DX DY B", "dbl", "shot FILE", "text", "regs"
   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later */
#include "../src/doze.h"
#include "../src/jit.h"
#include "../src/pm.h"
#include "../src/sys.h"
#include "../src/cores.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "hostdir.h"
#include "hostcore.h"
static FILE *dk; static u32 dn; static long per = 20000; static int trace;
u32 dsk_size(int d) { return d == 0x80 ? dn : 0; }
int dsk_io(int d, int w, u32 l, int n, u8 *p) { fseek(dk, (long)l * 512, 0); return w ? fwrite(p, 512, n, dk) != n : fread(p, 512, n, dk) != n; }
void clock_now(int *t) { t[0] = 2026; t[1] = 12; t[2] = 25; t[3] = 20; t[4] = 15; t[5] = 30; }
void ram_changed(u32 a, u32 n) { }
void pc_type(int scan, int ascii);
u32 hist_[256][3]; int hi_;
int fault_log(int n, u32 e, u32 a, u32 cs, u32 ip, int l, int again) { static int k = -1; if (k < 0) k = getenv("FLOG") ? atoi(getenv("FLOG")) : 0; if (k > 0) { k--; if (getenv("HIST") && a == strtoul(getenv("HIST"), 0, 16)) { k = 0; for (int i = hi_; i < hi_ + 256; i++) fprintf(stderr, "H %08x eax %08x esp %08x\n", hist_[i & 255][0], hist_[i & 255][1], hist_[i & 255][2]); } fprintf(stderr, "fault %d (%x) cr2 %08x at %04x:%08x ring %d%s\n", n, e, a, cs, ip, l, again ? " while delivering" : ""); if (getenv("STK") && ip >= 0xc0000000UL && n == 14) { fprintf(stderr, "eax %x ebx %x ecx %x edx %x esi %x edi %x ebp %x\n", c3.r[0], c3.r[3], c3.r[1], c3.r[2], c3.r[6], c3.r[7], c3.r[5]); u32 b = c3.r[5]; for (int i = 0; i < 14 && b > 0xc0000000UL && b < 0xc2f00000UL; i++) { fprintf(stderr, "T %08x\n", *(u32 *)(ram + b - 0xc0000000UL + 4)); b = *(u32 *)(ram + b - 0xc0000000UL); } } } return 0; }
u8 *codemap, code_hit; void code_write(u32 a) { rom_write(a, 1); } static uint64_t steps, steps3; static long hist[256], h2[256];
static FILE *pcm; static long pcm_rate; static void pcm_put(const short *f, int n, long rate) { pcm_rate = rate; fwrite(f, 4, (size_t)n, pcm); fflush(pcm); }        /* CARD= 1: AC'97, 2: HD Audio. PCM=: what it plays */
static void rest_of(long i) { u32 t[CORES]; int k, more; if (cores_n < 2) return; for (k = 1; k < cores_n; k++) t[k] = cores->ran[k]; do { more = 0; for (k = 1; k < cores_n; k++) if (cores->state[k] == C_RUNS && !cores->rest[k] && cores->ran[k] - t[k] < (u32)(per - i)) more = 1; if (more && !cores->poke[0]) usleep(20); } while (more && !cores->poke[0]); }
static FILE *prof; static unsigned prof_n;     /* PROF=file: where the first core is, now and then */
static void full(void) { for (long i = 0; i < per && !halted; ) { if (sys_again) pc_reset(); int was = 40; if (pm) { was = 40 - sys_run(40); steps3 += was; } else { was = 0; do { if (cpu.fl & 512 && !(i & 63)) { int k = pc_int(); if (k >= 0) { int_to(k); halted = 0; } } interp(); was++; } while (!pm && !halted && was < 40 && !quit_pc); } i += was; steps += was; hw_ran(was); if (prof && !(++prof_n & 63)) fprintf(prof, "%x\n", pm ? c3.ip : 1); if (halted && hw_ready() && !pm) { int k = pc_int(); if (cpu.fl & 512) { int_to(k); halted = 0; } } if (halted && pm && hw_ready()) halted = halted; if (halted && pm) { if (hw_ready()) { int l = sys_run(1); (void)l; } } } }
static void fine_tick(void)    /* with several cores the clock has to go in small steps, or one of them has no time to answer */
{
    long was = per;
    int k;
    per /= 16;
    for (k = 0; k < 16; k++)
    {
        if (halted && !pm) { int j = cpu.fl & 512 ? pc_int() : -1; if (j >= 0) { int_to(j); halted = 0; } }
        else if (halted) sys_run(1);
        for (;;)
        {
            full();
            if (!halted || !pm) break;
            rest_of(0);
            if (!cores->poke[0]) break;
            sys_run(1);
        }
        hw_time(4096UL);
    }
    per = was;
    pc_tick();
}
static void ticks(int n) { while (n--) { if (full386 && cores_n > 1) { fine_tick(); continue; } if (full386) { if (halted && !pm) { int k = cpu.fl & 512 ? pc_int() : -1; if (k >= 0) { int_to(k); halted = 0; } } else if (halted) sys_run(1); for (;;) { full(); if (!halted || !pm || cores_n < 2) break; rest_of(0); if (!cores->poke[0]) break; sys_run(1); } { pc_tick(); if (full386) hw_time(65536UL); } continue; } for (long i = 0; i < per; i++) { if (halted || !(i & 63)) if ((pm ? c3.fl : cpu.fl) & 512) { int k = pc_int(); if (k >= 0) { if (!dpmi_irq(k)) int_to(k); halted = 0; } } if (halted) break;
    if (pm) { u8 *p = ram + c3.b[1] + c3.ip; if (trace > 1 && p[0] == 0xcd) fprintf(stderr, "  int %02x eax %08x ebx %08x ecx %08x edx %08x esi %08x edi %08x at %04x:%08x\n", p[1], c3.r[0], c3.r[3], c3.r[1], c3.r[2], c3.r[6], c3.r[7], c3.s[1], c3.ip); if (trace > 1 && p[0] == 0xcd && p[1] == 0x31 && (c3.r[0] & 0xffff) == 0x300) { u32 a = c3.b[0] + c3.r[7], pb = rw_(a + 0x24) * 16 + (rl(a + 20) & 0xffff), t = rw_(pb + 2) * 16 + rw_(pb); fprintf(stderr, "     call %02x ax %x cx %x ds:dx %x contrl", c3.r[3], rl(a + 28), rl(a + 24), pb); for (int i = 0; i < 7; i++) fprintf(stderr, " %x", rw_(t + 2 * i)); fprintf(stderr, "\n"); } if (trace > 2) fprintf(stderr, "%04x:%08x %02x %02x %02x eax %08x ecx %08x edx %08x ebx %08x esp %08x ebp %08x esi %08x edi %08x\n", c3.s[1], c3.ip, p[0], p[1], p[2], c3.r[0], c3.r[1], c3.r[2], c3.r[3], c3.r[4], c3.r[5], c3.r[6], c3.r[7]); step386(); steps3++; } else { if (trace > 1 && ram[sCS * 16 + cpu.ip] == 0xcd) fprintf(stderr, "rm %02x ax %04x bx %04x cx %04x dx %04x at %04x:%04x\n", ram[sCS * 16 + cpu.ip + 1], rAX, rBX, rCX, rDX, sCS, cpu.ip); interp(); } steps++; } { pc_tick(); if (full386) hw_time(65536UL); } } }
static void quarter(void)      /* of a tick, for a double click */
{
    long was = per;
    if (!full386) { ticks(1); return; }
    per /= 4;
    if (halted && pm) sys_run(1);
    full();
    per = was;
    hw_time(16384UL);
}
static void shot(const char *f) {
    int w, h, p; vsize(&w, &h, &p); FILE *o = fopen(f, "wb"); fprintf(o, "P6 %d %d 255\n", w, h);
    for (int y = 0; y < h; y++) for (int xx = 0; xx < w; xx++) { int c = 0; u8 rgb[3];
        if (vmode < 4 || vmode == 7) { int cw = vmode < 2 ? 40 : 80; u32 a = (vmode == 7 ? 0xb0000 : 0xb8000) + (vstart + (y >> 4) * cw + (xx >> 3)) * 2; c = font16[ram[a]][y & 15] >> (7 - (xx & 7)) & 1 ? ram[a + 1] & 15 : ram[a + 1] >> 4 & 7; }
        else if (vplanar) { u8 *q = vplane + (((vstart + y * (w >> 3) + (xx >> 3)) & 0xffff) << 2); for (int i = 0; i < 4; i++) c |= (q[i] >> (7 - (xx & 7)) & 1) << i; }
        else if (vmode == 0x11) c = ram[0xa0000 + vstart + y * 80 + (xx >> 3)] >> (7 - (xx & 7)) & 1; else if (vmode == 6) c = ram[0xb8000 + (y & 1) * 0x2000 + (y >> 1) * 80 + (xx >> 3)] >> (7 - (xx & 7)) & 1;
        static u8 vt[1024]; if (DEEP) { int vb = vesa_bits(), n = vb == 32 ? 4 : 2; const u8 *q = vesa_line(((u32)y * w + xx) * n, n, vt); int v = q[0] | q[1] << 8; if (vb == 15) v = (v & 0x7fe0) << 1 | (v & 31); if (n == 4) { rgb[0] = q[2]; rgb[1] = q[1]; rgb[2] = q[0]; } else { rgb[0] = (v >> 11) * 255 / 31; rgb[1] = (v >> 5 & 63) * 255 / 63; rgb[2] = (v & 31) * 255 / 31; } fwrite(rgb, 1, 3, o); continue; }
        int d = vesa_bits() == 8 ? *vesa_line((u32)y * w + xx, 1, vt) : vmode == 0x13 ? ram[0xa0000 + y * 320 + xx] : vga_pal[c]; for (int i = 0; i < 3; i++) rgb[i] = dac[d][i] * 255 / 63; fwrite(rgb, 1, 3, o); }
    fclose(o);
}
static void text(void) { for (int y = 0; y < 25; y++) { char b[82]; int n = 0; for (int i = 0; i < 80; i++) { int c = ram[0xb8000 + vstart * 2 + (y * 80 + i) * 2]; b[i] = c >= 32 && c < 127 ? c : c ? '#' : ' '; if (b[i] != ' ') n = i + 1; } b[n] = 0; if (n) puts(b); } }
int main(int argc, char **argv) {
    if (getenv("PROF")) prof = fopen(getenv("PROF"), "w"); if (getenv("SHARE")) snprintf(share, sizeof share, "%s/", getenv("SHARE")); dk = fopen(argv[1], "r+b"); fseek(dk, 0, 2); dn = ftell(dk) / 512; { u32 mb = getenv("MB") ? atoi(getenv("MB")) : 16; vesa_frame = getenv("FULL") ? 0x500000 : 0; ramsize = RAMSIZE + (mb << 20) + vesa_frame; } ram = common(ramsize + 65536); codemap = calloc(1, ramsize / 8 + 8192); use386 = getenv("I286") == 0; full386 = getenv("FULL") != 0; vplane = calloc(1, 262144); if (getenv("PER")) per = atol(getenv("PER")); trace = getenv("TRACE") ? atoi(getenv("TRACE")) : 0;
    { extern u8 cpu64; cpu64 = getenv("CPU64") != NULL; }    /* a processor with 64 bits */
    if (getenv("CARD")) snd_kind = (u8)atoi(getenv("CARD")); if (getenv("PCM")) { pcm = fopen(getenv("PCM"), "wb"); snd_put = pcm_put; }
    if (full386) memset(codemap + 0x18000, 1, 0x8000); if (getenv("CORES")) cores_make(atoi(getenv("CORES"))); pc_init(); pc_boot();
    if (getenv("BZ")) {        /* a Linux kernel, without a boot loader */
        FILE *f = fopen(getenv("BZ"), "rb"); static u8 k[8 << 20]; int n = fread(k, 1, sizeof k, f), ss = (k[0x1f1] + 1) * 512; fclose(f); memcpy(ram + 0x90000, k, ss); memcpy(ram + 0x100000, k + ss, n - ss);
        f = fopen(getenv("INITRD"), "rb"); n = fread(ram + 0xa00000, 1, 4 << 20, f); fclose(f); u8 *h = ram + 0x90000; h[0x210] = 0xff; h[0x211] |= 0x80; *(u16 *)(h + 0x224) = 0xde00; *(u32 *)(h + 0x218) = 0xa00000; *(u32 *)(h + 0x21c) = n; *(u32 *)(h + 0x228) = 0x9e000; strcpy(ram + 0x9e000, getenv("CMD") ? getenv("CMD") : "console=tty0 ide_generic.probe_mask=1");
        sCS = 0x9020; cpu.ip = 0; sDS = sES = sSS = 0x9000; rSP = 0xe000; }
    FILE *s = argc > 2 ? fopen(argv[2], "r") : stdin; char l[300]; while (s && fgets(l, 300, s)) { l[strcspn(l, "\n")] = 0; int a, b, c; char *q = strchr(l, ' '); q = q ? q + 1 : l;
        if (!strncmp(l, "run", 3)) ticks(atoi(q)); else if (!strncmp(l, "ctrl", 4)) { int k = strtol(q, 0, 16); pc_key(0x1d); ticks(2); pc_key(k); ticks(2); pc_key(k | 128); ticks(2); pc_key(0x9d); ticks(2); } else if (!strncmp(l, "shot", 4)) shot(q); else if (!strcmp(l, "text")) text(); else if (!strncmp(l, "key", 3)) { int k = strtol(q, 0, 16); pc_key(k); ticks(1); pc_key(k | 128); ticks(1); }
        else if (!strncmp(l, "type", 4)) { static const char *m = "\0\0331234567890-=\010\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 "; for (; *q; q++) { int k = 0; int ch = *q; for (int i = 0; i < 58; i++) if (m[i] == tolower(ch)) k = i; pc_type(k ? k : 0x35, ch); ticks(1); pc_key((k ? k : 0x35) | 128); ticks(1); } pc_key(0x1c); ticks(1); pc_key(0x9c); ticks(1); }
        else if (!strncmp(l, "until", 5)) { char f[300]; int i; c = getenv("UNTIL") ? atoi(getenv("UNTIL")) : 20000; snprintf(f, sizeof f, "%s%s", share, q); for (i = 0; i < c && access(f, 0); i++) ticks(1); if (i == c) printf("TIMEOUT\n"); ticks(2); }
        else if (!strncmp(l, "calt", 4)) { int k = strtol(q, 0, 16); pc_key(0x1d); ticks(2); pc_key(0x38); ticks(2); pc_key(k); ticks(2); pc_key(k | 128); ticks(2); pc_key(0xb8); ticks(2); pc_key(0x9d); }
        else if (!strncmp(l, "per ", 4)) per = atol(q);
        else if (!strncmp(l, "dump", 4)) { int sg, of; sscanf(q, "%x:%x %d", &sg, &of, &c); FILE *f = fopen("dump.bin", "wb"); fwrite(ram + sg * 16 + of, 1, c, f); fclose(f); }
        else if (!strncmp(l, "save", 4)) { FILE *f = fopen(q, "wb"); fwrite(ram, 1, ramsize, f); fclose(f); }
        else if (!strcmp(l, "dbl")) { for (a = 0; a < 4; a++) { pc_mouse(0, 0, !(a & 1)); quarter(); } ticks(1); }
        else if (!strncmp(l, "mouse", 5)) { sscanf(q, "%d %d %d", &a, &b, &c); pc_mouse(a, b, c); ticks(1); } else if (!strncmp(l, "trace", 5)) trace = atoi(q);
        else if (!strcmp(l, "faults")) { for (int i = 0; i < 32; i++) if (sys_faults[i]) printf("exception %d: %ld  ", i, sys_faults[i]); printf("\n"); } else if (!strcmp(l, "stack")) { u32 s = c3.b[2] + c3.r[4]; for (int i = 0; i < 24; i++) printf("%08x ", *(u32 *)(ram + s + i * 4)); printf("\n"); } else if (!strcmp(l, "regs")) { for (int i = 1; i < cores_n; i++) printf("core %d: state %d rest %d, %u instructions\n", i, cores->state[i], cores->rest[i], cores->ran[i]); extern int snd_heard; if (pcm) printf("sound: %ld Hz, %ld frames, way %d\n", pcm_rate, ftell(pcm) / 4, snd_heard); printf("pm %d cs:ip %04x:%04x ss:sp %04x:%04x ax %04x | %04x:%08x eax %08x esp %08x fl %x halted %d mode %x steps %lu, %lu protected\n", pm, sCS, cpu.ip, sSS, rSP, rAX, c3.s[1], c3.ip, c3.r[0], c3.r[4], c3.fl, halted, vmode, steps, steps3); } }
    fflush(stdout); return 0;
}
