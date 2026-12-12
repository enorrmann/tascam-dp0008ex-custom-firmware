/* 16-bit mono WAV for the tests */
#ifndef WAV_H
#define WAV_H
#include <stdio.h>
#include <stdint.h>
static inline void wav_write(const char *path, const int16_t *s, int n, int rate)
{
    FILE *f = fopen(path, "wb");
    uint32_t d = (uint32_t)n * 2, r = (uint32_t)rate, br = r * 2, sz = 36 + d;
    uint16_t one = 1, two = 2, bits = 16;
    if (!f) return;
    fwrite("RIFF", 1, 4, f); fwrite(&sz, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    sz = 16; fwrite(&sz, 4, 1, f); fwrite(&one, 2, 1, f); fwrite(&one, 2, 1, f);
    fwrite(&r, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&two, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f); fwrite(s, 2, (size_t)n, f); fclose(f);
}
#endif
