/* The Mac version without a Mac: runs an image for some seconds, in real time, and writes the picture as a .ppm. For tests on any Unix:
   stub IMAGE SECONDS OUT.PPM CORES [FOLDER [TEXT]]    (TEXT is typed after the fifth second, and Return)
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see ../LICENSE */
#include "pcrun.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/resource.h>
int main(int argc, char **argv)
{
    static const char keys[] = "\0\0331234567890-=\010\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
    static uint32_t p[PCRUN_MOST];
    static int16_t sound[735 * 2];
    int w = 0, h = 0, i, n = argc > 2 ? atoi(argv[2]) : 10, heard = 0;
    struct rusage u;
    FILE *f;
    if (argc < 5 || !pcrun_make(64, atoi(argv[4])) || !pcrun_start(argv[1], argc > 5 ? argv[5] : NULL))
    {
        return 1;
    }
    for (i = 0; i < n * 60; i++)
    {
        usleep(16667);
        pcrun_picture(p, &w, &h, 0);
        heard += pcrun_sound(sound, 735, 44100) > 0;
        if (argc > 6 && i == 300)
        {
            const char *s;
            for (s = argv[6]; *s; s++)
            {
                const char *k = memchr(keys + 1, *s, sizeof keys - 2);
                pcrun_key(k ? (int)(k - keys) : 0x39, 0);
                pcrun_key(k ? (int)(k - keys) : 0x39, 1);
                usleep(30000);
            }
            pcrun_key(0x1c, 0);
            pcrun_key(0x1c, 1);
        }
        if (i % 300 == 299)
        {
            printf("%d s: %d x %d, %.1f MIPS, %d cores%s\n", i / 60 + 1, w, h, pcrun_mips(), pcrun_cores(), pcrun_off() ? ", off" : "");
            fflush(stdout);
        }
    }
    pcrun_picture(p, &w, &h, 1);
    f = fopen(argv[3], "wb");
    fprintf(f, "P6 %d %d 255\n", w, h);
    for (i = 0; i < w * h; i++)
    {
        fputc(p[i] >> 16, f);
        fputc(p[i] >> 8, f);
        fputc(p[i], f);
    }
    fclose(f);
    pcrun_end();
    getrusage(RUSAGE_SELF, &u);
    printf("sound in %d pictures; %.1f s of the processor for the first core\n", heard, u.ru_utime.tv_sec + u.ru_utime.tv_usec / 1e6);
    return 0;
}
