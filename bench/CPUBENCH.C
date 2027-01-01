/*
 * CPUBENCH.C - how fast is this PC, or this emulator, compared with the real ones?
 * Copyright (c) 2027 Francis C Bullen. GNU GPL v2 or later, as all of Doze.
 *
 * Five small loops (LOOPS.S) are each run for a second. What they take on a real processor is not measured but counted: the sum of the
 * clocks that Intel's manuals give for their instructions, as in the tables that programmers used. So the real ones are at their
 * best here: no waiting for slow memory, and everything in the cache of those that have one. A real 286 or 386 of its time was
 * often 10 to 40 % slower, one without a cache more than that.
 */
#include <stdio.h>
#include <math.h>
void loop_regs(int n), loop_mem(int n), loop_mul(int n), loop_call(int n), loop_copy(int n);
int processor(void);
long ticks(void);

#define FAMILIES 5
static const char *const family[FAMILIES] = { "8086", "286", "386DX", "486DX", "Pentium" };
static const struct
{
    const char *name;
    void (*loop)(int);
    unsigned short clocks[FAMILIES];    /* of one pass */
} test[] =
{
    /* 4 times add, xor, mov, inc, add, shl; dec, jnz. The Pentium does two at once where it can: 4 clocks for each six */
    { "Registers", loop_regs, { 83, 59, 63, 36, 18 } },
    /* 4 times mov ax,[si]; add ax,[bx]; mov [di],ax; then dec, jnz */
    { "Memory", loop_mem, { 183, 71, 59, 20, 14 } },
    /* twice mov, mul, div; dec, jnz. (The 8086 takes 118 to 133 and 144 to 162 clocks: the middle) */
    { "Multiply, divide", loop_mul, { 580, 101, 103, 106, 75 } },
    /* 4 times push, call, ret, pop; dec, jnz */
    { "Calls", loop_call, { 235, 122, 110, 44, 17 } },
    /* rep movsw with 2000 words, and what is around it */
    { "Copying", loop_copy, { 34040, 8021, 8023, 6019, 2017 } }
};
#define TESTS 5

static const struct { short family, mhz100; } pc[] =        /* a hundredth of a MHz */
{
    { 0, 477 }, { 0, 800 }, { 1, 800 }, { 1, 1200 }, { 2, 1600 }, { 1, 2000 }, { 2, 2500 }, { 2, 4000 }, { 3, 2500 }, { 3, 3300 }, { 3, 6600 }, { 3, 10000 },
    { 4, 6000 }, { 4, 10000 }, { 4, 13300 }, { 4, 20000 }
};
#define PCS (int)(sizeof pc / sizeof pc[0])

static double speed(int t)                      /* passes in a second */
{
    long at, now;
    long done = 0;
    unsigned n = 8;
    void (*loop)(int) = test[t].loop;
    for (;;)                                    /* how many take about a tenth of a tick? */
    {
        long k = 0;
        for (at = ticks(); (now = ticks()) == at; )
        {
        }
        while (ticks() == now)
        {
            loop((int)n);
            k++;
        }
        if (k < 20 || n >= 32000)
        {
            break;
        }
        n = k / 10 > 32000 / n ? 32000 : n * (unsigned)(k / 10);
    }
    for (at = ticks(); (now = ticks()) == at; )
    {
    }
    while ((at = ticks() - now) < 18)
    {
        loop((int)n);
        done++;                                 /* (nothing slow in here: no floating point) */
    }
    return (double)done * n * 1193182.0 / 65536.0 / at;
}
static void number(double v)
{
    printf(v < 9.95 ? "%9.1f" : "%9.0f", v);
}
/* a PC's speed in all tests together, the 8086 with 4.77 MHz being 1: the geometric mean, so that no test counts more than another */
static double index_of(int f, double mhz)
{
    double s = 0;
    int t;
    for (t = 0; t < TESTS; t++)
    {
        s += log(mhz / 4.77 * test[t].clocks[0] / test[t].clocks[f]);
    }
    return exp(s / TESTS);
}
static void bar(const char *name, double v)
{
    int k = (int)(log(v) * 6.5 + 1.5);
    printf("%-19s", name);
    printf(v < 99.5 ? "%7.1f " : "%7.0f ", v);
    for (k = k < 1 ? 1 : k > 52 ? 52 : k; k > 0; k--)
    {
        putchar('=');
    }
    putchar('\n');
}
int main(void)
{
    double per[TESTS], all = 0;
    int t, f, i, shown = 0, c = processor();
    char b[40];
    printf("CPUBENCH 1.0. The processor says that it is %s", c == 86 ? "an 8086" : c < 10 ? "of family " : "a ");
    if (c != 86)
    {
        printf("%d", c);
    }
    printf(".\nAs fast as one of these with so many MHz:\n%-19s", "");
    for (f = 0; f < FAMILIES; f++)
    {
        printf("%9s", family[f]);
    }
    printf("\n");
    for (t = 0; t < TESTS; t++)
    {
        per[t] = speed(t);
        printf("%-19s", test[t].name);
        for (f = 0; f < FAMILIES; f++)
        {
            number(per[t] * test[t].clocks[f] / 1e6);
        }
        printf("\n");
        all += log(per[t] * test[t].clocks[0] / 4.77e6);
    }
    all = exp(all / TESTS);
    printf("\nAll together; an 8086 with 4.77 MHz is 1:\n");
    for (i = 0; i <= PCS; i++)
    {
        double v = i < PCS ? index_of(pc[i].family, pc[i].mhz100 / 100.0) : 1e30;
        if (!shown && all < v)
        {
            bar("* THIS PC", all);
            shown = 1;
        }
        if (i < PCS)
        {
            sprintf(b, pc[i].mhz100 % 100 ? "%s, %.2f MHz" : "%s, %.0f MHz", family[pc[i].family], pc[i].mhz100 / 100.0);
            bar(b, v);
        }
    }
    return 0;
}
