/* host tests: shared helpers (WAV out, the factory sounds' ADPCM in) */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

static void wav_write(const char *path, const int16_t *lr, uint32_t frames)
{
    FILE *f = fopen(path, "wb");
    uint32_t n = frames * 4, v;
    if (!f) { perror(path); exit(1); }
    fwrite("RIFF", 1, 4, f); v = 36 + n; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
    { uint16_t a[2] = {1, 2}; fwrite(a, 2, 2, f); }
    v = 44100; fwrite(&v, 4, 1, f); v = 44100 * 4; fwrite(&v, 4, 1, f);
    { uint16_t a[2] = {4, 16}; fwrite(a, 2, 2, f); }
    fwrite("data", 1, 4, f); fwrite(&n, 4, 1, f);
    fwrite(lr, 4, frames, f);
    fclose(f);
}

static uint8_t *file_read(const char *path, uint32_t *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b;
    long l;
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END); l = ftell(f); fseek(f, 0, SEEK_SET);
    b = malloc((size_t)l);
    if (fread(b, 1, (size_t)l, f) != (size_t)l) exit(1);
    fclose(f);
    *n = (uint32_t)l;
    return b;
}

static int16_t clip16(int32_t x) { return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x); }
