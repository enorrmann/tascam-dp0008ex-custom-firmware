/* SPDX-License-Identifier: MIT
 * The drum machine: the import's conversion (app/core/wavconv.c) on the emulated chip (EMAC) and on the PC (the C models):
 * a hash of the file it writes for noise at many rates, and the chip's cycles for it (the files are memory).  conv_check.sh. */
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include "files.h"
#include "dmio.h"
void bench_puts(const char *s);
void bench_putu(uint32_t v);
void bench_exit(int c);

#define IN_MAX (400u * 1024u)
static uint8_t in[IN_MAX], out_h[256];
static uint32_t in_n, out_n, h, sd = 0x1234567u;
struct dmfile { int w; uint32_t at; } fi, fo;
static uint8_t pool[256u * 1024u] __attribute__((aligned(16)));
int bench_nomem;                                       /* no memory for the rows: the kernel's loop */
static uint32_t rnd(void) { sd ^= sd << 13, sd ^= sd >> 17, sd ^= sd << 5; return sd; }

dmfile *dmf_open(const char *p, int m) { dmfile *f = m == DMF_WRITE ? &fo : &fi; (void)p; f->w = m == DMF_WRITE; f->at = 0; return f; }
void dmf_close(dmfile *f) { (void)f; }
int dmf_read(dmfile *f, void *b, uint32_t n) { if (n > in_n - f->at) n = in_n - f->at; memcpy(b, in + f->at, n); f->at += n; return (int)n; }
int dmf_write(dmfile *f, const void *b, uint32_t n)
{
    const uint8_t *p = b;
    uint32_t i;
    (void)f;
    for (i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    out_n += n;
    return (int)n;
}
int dmf_seek(dmfile *f, uint32_t o) { f->at = o; return 0; }
uint32_t dmf_size(dmfile *f) { (void)f; return in_n; }
int dmf_expand(dmfile *f, uint32_t n) { (void)f; (void)n; return 0; }
int dm_stat(const char *p, uint32_t *s, uint32_t *t) { (void)p; *s = in_n; *t = 0; return 0; }
int dm_remove(const char *p) { (void)p; return 0; }
int dm_rename(const char *a, const char *b) { (void)a; (void)b; return 0; }
int dm_fragments(const char *p) { (void)p; return 1; }
int dm_copy_into(const char *a, const char *b, int s, volatile uint32_t *d) { (void)a; (void)b; (void)s; (void)d; return -1; }
void *dm_alloc(uint32_t n) { return bench_nomem || n > sizeof pool ? 0 : pool; }
void dm_free(void *p) { (void)p; }
void dm_lock(int on) { (void)on; }
void dm_progress(const char *w, uint32_t d, uint32_t t) { (void)w; (void)d; (void)t; }
uint32_t dm_us(void) { return 0; }
int snprintf(char *b, size_t n, const char *f, ...) { (void)f; if (n) b[0] = 0; return 0; }     /* (names only) */
#if defined(__mcoldfire__)
char *strrchr(const char *s, int c) { const char *r = 0; for (; *s; s++) if (*s == c) r = s; return (char *)r; }
#endif

static void p4(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }
static void make(uint32_t rate, uint32_t ch, uint32_t bits, uint32_t frames)
{
    uint32_t b = ch * bits / 8, i, n = frames * b;
    memset(in, 0, 44);
    memcpy(in, "RIFF", 4), p4(in + 4, 36 + n), memcpy(in + 8, "WAVEfmt ", 8), p4(in + 16, 16);
    in[20] = 1, in[22] = (uint8_t)ch, p4(in + 24, rate), p4(in + 28, rate * b), in[32] = (uint8_t)b, in[34] = (uint8_t)bits;
    memcpy(in + 36, "data", 4), p4(in + 40, n);
    for (i = 0; i < n; i++) in[44 + i] = i / b % 700u < 40u ? (i / b & 16u ? 0x7f : 0x80) : (uint8_t)rnd();
    in_n = 44 + n;
}
int main(void)
{
    static const uint32_t F[] = { 48000, 32000, 96000, 22050, 47999, 176400, 192000, 8000 };
    uint32_t i, k;
    (void)out_h;
#ifdef TIME                                            /* one conversion, for cfrun's count */
    make(48000, 2, 24, 24000);
    dm_import_16 = 0;
    dm_import_into("/a.wav", "/b.wav", 0, 0);
    bench_puts("0.5 s, 48 kHz, stereo, 24 bits\n");
    bench_exit(0);
#endif
    for (i = 0; i < sizeof F / sizeof F[0]; i++)
        for (k = 0; k < 3; k++) {
            make(F[i], k == 1 ? 1 : 2, k ? 16 : 24, 2000);
            dm_import_16 = (int)k;
            bench_nomem = 0;
            h = 2166136261u, out_n = 0;
            if (dm_import_into("/a.wav", "/b.wav", 0, 0)) bench_puts("FAIL ");
            bench_puts("rate "), bench_putu(F[i]), bench_puts(" mode "), bench_putu(k), bench_puts(": "), bench_putu(out_n), bench_puts(" bytes, "), bench_putu(h), bench_puts("\n");
        }
    bench_exit(0);
    return 0;
}
