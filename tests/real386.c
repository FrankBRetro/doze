/* Compares src/cpu386.c with the processor of this PC: random instructions for 32 bits, on Linux x86.
   cc -m32 ... see tests/run386.sh. No library.   Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later */
#include "../src/doze.h"
#include "../src/pm.h"
u8 *ram, *codemap, vplanar, halted; CPU cpu;
int vga_rd(u32 a) { return 0; } void vga_wr(u32 a, int v) { } void code_write(u32 a) { } void ram_changed(u32 a, u32 n) { }
int pc_in(int p) { return 0; } void pc_out(int p, int v) { } int rdw(u32 a) { return 0; }
int dpmi_seg(int s, u32 *b, u16 *g) { *b = 0; *g = 1; return 1; } u32 dpmi_limit(int s) { return 0; } int dpmi_rights(int s) { return 0; }
static int faulted; void dpmi_int(int n) { faulted = 1; } void dpmi_fault(int n, u32 e) { faulted = 1; } void dpmi_trap(int n) { }
#ifndef FPU
int fpu_op(int o, int m, u32 a) { return 0; }
#endif
void *memcpy(void *d, const void *s, unsigned n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, unsigned n) { u8 *a = d; const u8 *b = s; if (a < b) while (n--) *a++ = *b++; else while (n--) a[n] = b[n]; return d; }
void *memset(void *d, int c, unsigned n) { u8 *a = d; while (n--) *a++ = c; return d; }
static int sys(int n, int a, int b, int c, int d, int e) { int r; __asm__ volatile("push %%ebx; mov %2,%%ebx; int $0x80; pop %%ebx" : "=a"(r) : "0"(n), "S"(a), "c"(b), "d"(c), "D"(d) : "memory"); return r; }
static void out(const char *s) { int n = 0; while (s[n]) n++; int r; __asm__ volatile("int $0x80" : "=a"(r) : "0"(4), "b"(1), "c"(s), "d"(n) : "memory"); }
static void hex(u32 v, int n) { char b[10]; b[n] = 0; while (n--) { b[n] = "0123456789abcdef"[v & 15]; v >>= 4; } out(b); }
u32 n_r[8], n_fl, n_save, n_code;
void native(void);
__asm__("native: pushal; mov %esp,n_save; pushl n_fl; popfl; mov n_r,%eax; mov n_r+4,%ecx; mov n_r+8,%edx; mov n_r+12,%ebx; mov n_r+16,%esp; mov n_r+20,%ebp; mov n_r+24,%esi; mov n_r+28,%edi; jmp *n_code\n"
        "back: mov %eax,n_r; mov %ecx,n_r+4; mov %edx,n_r+8; mov %ebx,n_r+12; mov %esp,n_r+16; mov %ebp,n_r+20; mov %esi,n_r+24; mov %edi,n_r+28; mov n_save,%esp; pushfl; popl n_fl; cld; popal; ret");
extern void back(void);
static u32 seed = 12345; static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static u32 val(void) { static const u32 t[] = { 0, 1, 2, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff, 0xfffffffe }; u32 r = rnd(); return r & 1 ? rnd() : r & 2 ? t[(r >> 8) % 15] : rnd() >> (r >> 8 & 31); }
#define BUF 0x200000
#define BL 4096
/* opcode, kind: 1 modrm, 2 imm8, 4 imm z, 8 moves memory by itself; flags that mean nothing */
static const struct { u8 n, o[3], k; short g; u16 un; } T[] = {
#define A6(b) {1,{b},1,-1,0},{1,{b+1},1,-1,0},{1,{b+2},1,-1,0},{1,{b+3},1,-1,0},{1,{b+4},2,-1,0},{1,{b+5},4,-1,0}
    A6(0), A6(8), A6(16), A6(24), A6(32), A6(40), A6(48), A6(56), {1,{0x27},0,-1,0x800},{1,{0x2f},0,-1,0x800},{1,{0x37},0,-1,0x8c4},{1,{0x3f},0,-1,0x8c4},
    {1,{0x40},0,8,0},{1,{0x48},0,8,0},{1,{0x50},0,8,0},{1,{0x58},0,9,0},{1,{0x68},4,-1,0},{1,{0x6a},2,-1,0},{1,{0x60},0,-1,0},{1,{0x61},0,-1,0},{1,{0x69},5,-1,0xd4},{1,{0x6b},3,-1,0xd4},
    {1,{0x80},3,-1,0},{1,{0x81},5,-1,0},{1,{0x83},3,-1,0},{1,{0x84},1,-1,0},{1,{0x85},1,-1,0},{1,{0x86},1,-1,0},{1,{0x87},1,-1,0},{1,{0x88},1,-1,0},{1,{0x89},1,-1,0},{1,{0x8a},1,-1,0},{1,{0x8b},1,-1,0},{1,{0x8d},65,-1,0},{1,{0x8f},1,0,0},
    {1,{0x90},0,8,0},{1,{0x98},0,-1,0},{1,{0x99},0,-1,0},{1,{0x9e},0,-1,0},{1,{0x9f},0,-1,0},{1,{0xa8},2,-1,0},{1,{0xa9},4,-1,0},{1,{0xb0},2,8,0},{1,{0xb8},4,8,0},
    {1,{0xc0},3,-1,0x10},{1,{0xc1},3,-1,0x10},{1,{0xd0},1,-1,0x10},{1,{0xd1},1,-1,0x10},{1,{0xd2},1,-1,0x10},{1,{0xd3},1,-1,0x10},{1,{0xc6},3,0,0},{1,{0xc7},5,0,0},{1,{0xc9},16,-1,0},{1,{0xd4},2,-1,0x811},{1,{0xd5},2,-1,0x811},{1,{0xd7},32,-1,0},
    {1,{0xf5},0,-1,0},{1,{0xf8},0,-1,0},{1,{0xf9},0,-1,0},{1,{0xfe},1,1,0},{1,{0xfe},1,0,0},{1,{0xff},1,0,0},{1,{0xff},1,1,0},{1,{0xff},1,6,0},
    {1,{0xf6},3,0,0},{1,{0xf7},5,0,0},{1,{0xf6},1,2,0},{1,{0xf7},1,2,0},{1,{0xf6},1,3,0},{1,{0xf7},1,3,0},{1,{0xf6},1,4,0xd4},{1,{0xf7},1,4,0xd4},{1,{0xf6},1,5,0xd4},{1,{0xf7},1,5,0xd4},{1,{0xf6},1,6,0x8d5},{1,{0xf7},1,6,0x8d5},{1,{0xf6},1,7,0x8d5},{1,{0xf7},1,7,0x8d5},
    {1,{0xa4},32,-1,0},{1,{0xa5},32,-1,0},{1,{0xa6},32,-1,0},{1,{0xa7},32,-1,0},{1,{0xaa},32,-1,0},{1,{0xab},32,-1,0},{1,{0xac},32,-1,0},{1,{0xad},32,-1,0},{1,{0xae},32,-1,0},{1,{0xaf},32,-1,0},
    {2,{0xf3,0xa4},32,-1,0},{2,{0xf3,0xa5},32,-1,0},{2,{0xf3,0xa6},32,-1,0},{2,{0xf2,0xa6},32,-1,0},{2,{0xf3,0xaa},32,-1,0},{2,{0xf3,0xab},32,-1,0},{2,{0xf2,0xae},32,-1,0},{2,{0xf3,0xaf},32,-1,0},
    {2,{0x0f,0x90},1,16,0},{2,{0x0f,0xa3},1,-1,0x894},{2,{0x0f,0xab},1,-1,0x894},{2,{0x0f,0xb3},1,-1,0x894},{2,{0x0f,0xbb},1,-1,0x894},{2,{0x0f,0xba},3,17,0x894},{2,{0x0f,0xa4},3,-1,0x10},{2,{0x0f,0xac},3,-1,0x10},{2,{0x0f,0xa5},1,-1,0x10},{2,{0x0f,0xad},1,-1,0x10},
    {2,{0x0f,0xaf},1,-1,0xd4},{2,{0x0f,0xb0},1,-1,0},{2,{0x0f,0xb1},1,-1,0},{2,{0x0f,0xc0},1,-1,0},{2,{0x0f,0xc1},1,-1,0},{2,{0x0f,0xb6},1,-1,0},{2,{0x0f,0xb7},1,-1,0},{2,{0x0f,0xbe},1,-1,0},{2,{0x0f,0xbf},1,-1,0},{2,{0x0f,0xbc},1,-1,0x895},{2,{0x0f,0xbd},1,-1,0x895},{2,{0x0f,0xc8},0,8,0} };
void _start(void) {
    u32 args[6] = { 0x100000, 0x400000, 7, 0x32, -1, 0 }; int r; __asm__ volatile("int $0x80" : "=a"(r) : "0"(90), "b"(args) : "memory");
    static u8 map[0x500000 / 8]; codemap = map; ram = 0; ramsize = 0xffffff00; c3.big = c3.sbig = 1; u8 *b = (u8 *)BUF, *code = (u8 *)0x180000, *back0 = (u8 *)0x190000; long done = 0, bad = 0;
    for (long k = 0; k < 6000000 && bad < 12; k++) {
        int t = rnd() % (sizeof T / sizeof T[0]), n = 0, kk = T[t].k, op16 = !(rnd() & 7), mem = 0, br = -1; u32 in[8], fl, tg = BUF + 1024 + (rnd() & 1023); for (int i = 0; i < 8; i++) in[i] = val(); in[4] = BUF + 2048 + (rnd() & 1020);
        if (op16) code[n++] = 0x66; for (int i = 0; i < T[t].n; i++) code[n++] = T[t].o[i]; int g = T[t].g; if (g == 8 || g == 9) code[n - 1] += rnd() & 7; if (g == 16) code[n - 1] += rnd() & 15; if (g == 9 && (code[n-1] & 7) == 4) continue;
        if (kk & 1) { int mod = kk & 64 ? rnd() % 3 : rnd() & 1 ? 3 : rnd() % 3, reg = g >= 0 && g < 8 ? g : g == 17 ? 4 + (rnd() & 3) : rnd() & 7, rm = rnd() & 7; if (T[t].o[0] == 0x8f) rm = rnd() & 3; if (mod == 3 && rm == 4) rm = 1; if (reg == 4 && g < 0 && T[t].o[0] != 0x80 && T[t].o[0] != 0x81 && T[t].o[0] != 0x83 && (T[t].o[0] & 0xec) != 0xc0) reg = 2; if ((T[t].o[0] & 0xfc) == 0xd0 || (T[t].o[0] & 0xfe) == 0xc0) if (reg == 6) reg = 4;
            code[n++] = mod << 6 | reg << 3 | rm; if (mod != 3) { int s = -1; u32 idx = 0; mem = 1; if (rm == 4) { s = rnd() & 255; if ((s & 7) == 4) s ^= 1; code[n++] = s; if ((s >> 3 & 7) != 4) idx = in[s >> 3 & 7] << (s >> 6); br = s & 7; if ((s >> 3 & 7) == br && mod != 2 && !(br == 5 && !mod)) continue; } else br = rm;
                if (T[t].o[0] == 0x0f && (T[t].o[1] & 0xe7) == 0xa3) { u32 v = in[reg]; int sf = op16 ? (int)((short)v) >> 4 << 1 : (int)v >> 5 << 2; if (sf > 900 || sf < -900) in[reg] = v & 1023, sf = (v & 1023) >> (op16 ? 4 : 5) << (op16 ? 1 : 2); if (reg == br || (s >= 0 && (s >> 3 & 7) == reg)) continue; }
                if (br == 5 && !mod) { *(u32 *)(code + n) = tg - idx; n += 4; } else if (mod == 2) { *(u32 *)(code + n) = tg - idx - in[br]; n += 4; } else if (mod == 1) { int d = (s8)rnd(); code[n++] = d; in[br] = tg - idx - d; } else in[br] = tg - idx; } }
        if (kk & 2) code[n++] = rnd() & 7 ? rnd() : 1; if (kk & 4) { u32 v = val(); *(u32 *)(code + n) = v; n += op16 ? 2 : 4; }
        if (kk & 32) { in[6] = tg; in[7] = BUF + 1024 + (rnd() & 1023); in[1] = rnd() & 63; if (T[t].o[0] == 0xd7) in[3] = tg; } if (kk & 16) in[5] = tg;
        fl = (rnd() & 0x8d5) | 0x202 | (kk & 32 && rnd() & 1 ? 0x400 : 0); for (int i = 0; i < BL / 4; i++) ((u32 *)b)[i] = rnd(); if (T[t].o[0] == 0xa6 || T[t].o[1] == 0xa6) for (int i = 0; i < 64; i++) b[in[7] - BUF + i] = b[in[6] - BUF + i];
        code[n] = 0xe9; *(u32 *)(code + n + 1) = (u32)back - (u32)(code + n + 5); memcpy(back0, b, BL);
        for (int i = 0; i < 8; i++) c3.r[i] = in[i]; c3.ip = (u32)code; c3.fl = fl; faulted = 0; step386(); if (faulted) continue;
        static u8 mine[BL]; memcpy(mine, b, BL); memcpy(b, back0, BL); for (int i = 0; i < 8; i++) n_r[i] = in[i]; n_fl = fl; n_code = (u32)code; native(); done++;
        u32 un = T[t].un; if ((kk & 3) && T[t].un == 0x10) { u8 q = T[t].o[0]; int cnt = q == 0x0f ? (T[t].k & 2 ? code[n - 1] : in[1]) : q < 0xd0 ? code[n - 1] : q < 0xd2 ? 1 : in[1]; cnt &= 31; int w8 = q != 0x0f && !(q & 1); int bits = w8 ? 8 : op16 ? 16 : 32; if (cnt != 1) un |= 0x800; if (cnt >= bits) un |= 1; if (q == 0x0f && cnt > bits) un = 0xfff; if (q == 0x0f && cnt > bits) continue; }
        if (T[t].o[0] >= 0x20 && T[t].o[0] < 0x28) un |= 16; { u8 q = T[t].o[0]; if ((q & 0xf8) == 8 || (q & 0xf8) == 0x20 || (q & 0xf8) == 0x30 || q == 0x84 || q == 0x85 || q == 0xa8 || q == 0xa9 || (q >= 0x80 && q < 0x84) || q == 0xf6 || q == 0xf7) if (q != 0x2f) un |= 16; }
        if (T[t].o[0] == 0x0f && (T[t].o[1] | 1) == 0xbd && op16) { }
        int w = 0; for (int i = 0; i < 8; i++) if (n_r[i] != c3.r[i]) w = 1; if ((n_fl ^ c3.fl) & 0xcd5 & ~un) w = 2; for (int i = 0; i < BL; i++) if (b[i] != mine[i]) w = 3;
        if (w) { bad++; out("differs: "); hex(w, 1); out(" code"); for (int i = 0; i < n; i++) { out(" "); hex(code[i], 2); } out("\n in  "); for (int i = 0; i < 8; i++) { hex(in[i], 8); out(" "); } hex(fl, 4); out("\n cpu "); for (int i = 0; i < 8; i++) { hex(n_r[i], 8); out(" "); } hex(n_fl, 4); out("\n me  "); for (int i = 0; i < 8; i++) { hex(c3.r[i], 8); out(" "); } hex(c3.fl, 4); out("\n"); }
    }
    hex(done, 8); out(" compared, "); hex(bad, 2); out(" differ\n"); __asm__ volatile("int $0x80" :: "a"(1), "b"(bad != 0));
}
