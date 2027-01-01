/* Doze on the host: each core is a process, made with fork(), and the PC's memory is shared
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later */
#include <sys/mman.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
static pid_t core_pid[CORES], core_first;
static void *common(size_t n)
{
    void *p = mmap(0, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
void core_fence(void) { __sync_synchronize(); }
static int *core_slow;                          /* a lock for what the processor cannot do at once: a long across two lines */
int core_cas(u8 *at, u32 was, u32 v, int z)
{
    if (((uintptr_t)at & 15) + (1u << z) > 16)
    {
        u32 now = 0;
        int same;
        while (__sync_lock_test_and_set(core_slow, 1)) { }
        __sync_synchronize();
        memcpy(&now, at, (size_t)1 << z);
        same = now == (z == 2 ? was : was & 0xffff);
        if (same)
        {
            memcpy(at, &v, (size_t)1 << z);
        }
        __sync_synchronize();
        __sync_lock_release(core_slow);
        return same;
    }
    return z == 2 ? __sync_bool_compare_and_swap((u32 *)at, was, v) : z ? __sync_bool_compare_and_swap((u16 *)at, (u16)was, (u16)v)
        : __sync_bool_compare_and_swap(at, (u8)was, (u8)v);
}
int core_alone(void) { return core_me && getppid() != core_first; }
static int core_ear[CORES][2];
static int core_news(int n)
{
    return cores->poke[n] || cores->init[n] || cores->start[n] || cores->quit;
}
void core_wake(int n)
{
    if (cores && cores->rest[n])
    {
        cores->rest[n] = 0;
        if (write(core_ear[n][1], "!", 1) < 0) { }
    }
}
void core_sleep(int ms)
{
    struct pollfd p;
    char b[64];
    int i, n = core_me;
    for (i = 0; i < 2000; i++)                  /* most answers come at once */
    {
        if (core_news(n))
        {
            return;
        }
    }
    cores->rest[n] = 1;
    core_fence();
    p.fd = core_ear[n][0];
    p.events = POLLIN;
    if (!core_news(n) && poll(&p, 1, ms) > 0 && read(p.fd, b, sizeof b) < 0) { }
    cores->rest[n] = 0;
}
static void cores_end(void)
{
    int i;
    if (core_me) return;
    cores->quit = 1;
    core_fence();
    for (i = 1; i < cores_n; i++) core_wake(i);
    for (i = 1; i < cores_n; i++) if (core_pid[i] > 0) waitpid(core_pid[i], 0, 0);
}
static void cores_make(int n)                   /* ram is there already */
{
    int i;
    cores = common(sizeof *cores);
    core_slow = common(sizeof *core_slow);
    cores->ram = ram;
    cores->map = codemap;
    cores->ramsize = ramsize;
    cores->frame = vesa_frame;
    cores->state[0] = C_RUNS;
    core_poke = &cores->poke[0];
    cores_n = (u8)(n > CORES ? CORES : n);
    core_first = getpid();
    fflush(stdout);
    for (i = 0; i < CORES; i++) if (pipe(core_ear[i])) cores_n = 1;
    for (i = 0; i < CORES; i++) fcntl(core_ear[i][0], F_SETFL, O_NONBLOCK), fcntl(core_ear[i][1], F_SETFL, O_NONBLOCK);
    for (i = 1; i < cores_n; i++)
    {
        core_pid[i] = fork();
        if (!core_pid[i])
        {
            core_main(i);
            _exit(0);
        }
    }
    atexit(cores_end);
}
