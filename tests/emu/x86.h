/* A plain 8086/80186/80286 (real mode) interpreter. Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later */
#include <stdint.h>
typedef struct { uint16_t r[8], s[4], ip, fl, undef; int halt; int (*rd)(uint32_t); void (*wr)(uint32_t, int); int (*in)(int); void (*out)(int, int); void (*trap)(int); } X86;
extern X86 *x;
int x_step(void); void x_int(int n); void x_use(X86 *);
