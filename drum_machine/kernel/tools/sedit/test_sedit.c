/* SPDX-License-Identifier: MIT
 * dsplib/sedit.c on the PC and, the same file, on the emulated chip (check.sh): every check, and a hash of what it
 * gives, that must be the same on both.  Prints through bench_puts / bench_putu (jt4000/tools/bench/rt.c). */
#include <stdint.h>
#include "sedit.h"
#include "cfint.h"

void bench_puts(const char *s);
void bench_putu(uint32_t v);
void bench_exit(int c);

#define SR 44100u
#define MAXF (SR * 12u)
static uint32_t X[MAXF + 4], fails, hash = 2166136261u, seed = 1;
static se_blk_t blk[SE_BLKS];
static uint32_t work[SE_WORK / 4u];
static se_t e;
static se_src_t src;
static void put(uint32_t v) { hash = (hash ^ v) * 16777619u; }
static void puti(int32_t v) { if (v < 0) bench_puts("-"); bench_putu((uint32_t)(v < 0 ? -v : v)); }
#define OK(c, what, v) do { if (!(c)) { fails++; bench_puts("FAIL " what " "); puti((int32_t)(v)); bench_puts("\n"); } } while (0)
static uint32_t rnd(void) { return seed = seed * 1664525u + 1013904223u; }
static int32_t noise(int32_t a) { return (int32_t)((rnd() >> 16) * (uint32_t)(2 * a + 1) >> 16) - a; }
static uint32_t pk(int32_t l, int32_t r) { return (uint32_t)l << 16 | ((uint32_t)r & 0xffffu); }
static int32_t L(uint32_t v) { return (int32_t)v >> 16; }
static uint32_t biggest;
static int get(void *c, uint32_t p, uint32_t n, uint32_t *d)
{
    uint32_t i;
    (void)c;
    if (p + n > src.frames) { OK(0, "read past its end", p + n); return -1; }
    if (n > biggest) biggest = n;
    for (i = 0; i < n; i++) d[i] = X[p + i];
    return 0;
}
static void open_(uint32_t n)
{
    src.get = get, src.ctx = 0, src.frames = n, src.rate = SR;
    se_open(&e, &src, blk, SE_BLKS);
    while (se_scan(&e, 8192) > 0) ;
}

static void t_read(void)
{
    static uint32_t a[4000], b[4000];
    se_par_t p;
    uint32_t i, x = 5u * SR / 1000u, bad = 0;
    for (i = 0; i < 20000; i++) X[i] = pk(noise(12000), noise(12000));
    open_(20000);
    se_defaults(&p, 20000, 1);
    se_read(&src, &p, 100, 1000, a);
    for (i = 0; i < 1000; i++) bad += a[i] != X[100 + i];
    OK(!bad, "the whole of it is itself", bad);
    OK(!se_joined(&src, &p), "nothing to join", 1);
    p.a = 3000, p.b = 7000;                /* something before it: the end goes into it */
    se_read(&src, &p, 0, 4000, a);
    for (i = bad = 0; i < 4000 - x; i++) bad += a[i] != X[3000 + i];
    OK(!bad, "the loop up to its seam", bad);
    OK(cf_abs(L(a[3999]) - L(X[2999])) < 200, "its last frame is the one before its first", L(a[3999]) - L(X[2999]));
    for (i = bad = 0; i < 4000; i += 37) { se_read(&src, &p, i, 4000 - i < 37 ? 4000 - i : 37, b); while (bad < i + 37 && bad < 4000 && b[bad - i] == a[bad]) bad++; }
    OK(bad == 4000, "the same by pieces", bad);
    for (i = 0; i < 4000; i++) put(a[i]);
    p.a = 0, p.b = 4000;                   /* nothing before it: what follows dies away over the start */
    for (i = 0; i < 20000; i++) X[i] = pk(noise(6000), noise(6000));
    se_read(&src, &p, 0, 4000, a);
    OK(cf_abs(L(a[0]) - L(X[0]) - L(X[4000])) < 40, "the first frame has the one after the end in it", L(a[0]));
    for (i = x, bad = 0; i < 4000; i++) bad += a[i] != X[i];
    OK(!bad, "and the rest is itself", bad);
    for (i = 0; i < 4000; i++) put(a[i]);
    p.a = -500, p.b = 20500;               /* silence round it */
    se_read(&src, &p, 0, 1000, a);
    for (i = bad = 0; i < 1000; i++) bad += a[i] != (i < 500 ? 0 : X[i - 500]);
    se_read(&src, &p, 20000, 1000, a);
    for (i = 0; i < 1000; i++) bad += a[i] != (i < 500 ? X[19500 + i] : 0);
    OK(!bad, "silence before and after", bad);
    p.gain = SE_AUTO;
    OK(cf_abs((int32_t)(se_peak(&e, 0, 20000)) * se_gain_q12(&p, se_peak(&e, 0, 20000)) / 4096 - 29205) < 12, "auto: -1 dB", se_gain_q12(&p, se_peak(&e, 0, 20000)));
}

static void t_view(void)
{
    static int16_t lo[128], hi[128];
    uint32_t c, i, z, bad = 0;
    for (i = 0; i < 60000; i++) X[i] = pk(noise(200 + (int32_t)(i >> 2)), noise(200 + (int32_t)(i >> 3)));
    open_(60000);
    for (z = 0; z < 9; z++) {
        uint32_t len = 60000u >> z, from = len < 128u ? 777 : 60000u - len;
        if (len < 128u) len = 128;
        se_view(&e, 0, (int32_t)from, len, lo, hi, 128);
        for (c = 0; c < 128; c++) {        /* nothing that is there is not shown */
            uint32_t x = from + len * c / 128u, y = from + len * (c + 1u) / 128u;
            int32_t l = 0, h = 0;
            for (; x < y && x < 60000u; x++) l = cf_min(l, cf_min(L(X[x]), (int16_t)X[x])), h = cf_max(h, cf_max(L(X[x]), (int16_t)X[x]));
            if (len < 60000u / 64u * 64u && len / 128u < 64u) bad += (l < 0 && lo[c] > l) || (h > 0 && hi[c] < h);
            else bad += cf_max(-l, h) > hi[c] + 1;
            put((uint32_t)(uint16_t)lo[c] << 16 | (uint16_t)hi[c]);
        }
    }
    OK(!bad, "the outline has every peak", bad);
}

static void t_tempo(void)
{
    static const struct { const char *n; uint32_t v; } N[] = {
        { "EQ-A01 01 Full Loop 125.wav", 1250 }, { "95BPM_break.wav", 950 }, { "Loop 12 - 140 BPM D# Min.wav", 1400 }, { "kick.wav", 0 },
        { "100_120 thing.wav", 0 }, { "a 100 b 88bpm.wav", 880 }, { "1250.wav", 0 }, { "T4_125_x125.wav", 1250 } };
    uint32_t b, k, i;
    for (b = SE_BPM_MIN; b <= SE_BPM_MAX; b += 7)
        for (k = 1; k <= 64; k <<= 2) { uint32_t v = se_bpm10(SR, 4, k, se_len(SR, b, 4, k)); OK(v == b, "a tempo there and back", v); }
    OK(se_len(SR, 1250, 4, 2) == 169344u, "2 bars at 125", se_len(SR, 1250, 4, 2));
    for (i = 0; i < sizeof N / sizeof *N; i++) OK(se_name_bpm10(N[i].n) == N[i].v, "a name's tempo", se_name_bpm10(N[i].n));
}

static uint32_t sixteenth(uint32_t k, uint32_t bpm10)
{
    uint32_t h, l;
    cf_umul64(k * 150u, SR, &h, &l);
    return cf_udiv64(h, l, bpm10, 0);
}
/* hits on the sixteenths of a tempo, bars of them, lead frames of (almost) nothing first, more after them.  (Never 1 s more than 2 bars
 * at 120: that is 2 bars at 96, to the frame, and AUTO takes it.) */
static uint32_t beat(uint32_t bpm10, uint32_t bars, uint32_t lead, int32_t more)
{
    static const uint8_t P[16] = { 3, 0, 1, 0, 2, 0, 1, 1, 3, 0, 1, 3, 2, 0, 1, 0 };
    uint32_t n = lead + (uint32_t)((int32_t)se_len(SR, bpm10, 4, bars) + more), i, k;
    if (n > MAXF) n = MAXF;
    for (i = 0; i < n; i++) X[i] = pk(noise(3), noise(3));
    for (k = 0;; k++) {
        uint32_t at = lead + sixteenth(k, bpm10), t = P[k & 15];
        int32_t a = t == 3 ? 18000 << 8 : t == 2 ? 12000 << 8 : 5000 << 8, d = t == 3 ? 11 : t == 2 ? 10 : 8;
        if (at >= n) break;
        if (!t) continue;
        for (i = 0; i < 9000u && at + i < n && a > 256; i++, a -= a >> d) {
            int32_t v = t == 3 ? ((i / 200u & 1u) ? -(a >> 8) : a >> 8) * (int32_t)(i % 200u < 100u ? i % 100u : 100u - i % 100u) / 100 : noise(a >> 8);
            X[at + i] = pk(cf_sat16(L(X[at + i]) + v), cf_sat16((int16_t)X[at + i] + v));
        }
    }
    return n;
}
static void t_auto(void)
{
    static const struct { uint16_t bpm, bars; uint32_t lead; int32_t more; } T[] = {
        { 1200, 2, 0, 0 }, { 1250, 4, 0, 0 }, { 930, 2, 0, 1 }, { 1250, 2, 6000, 20000 }, { 1200, 2, 0, 44000 }, { 1400, 4, 3000, 9000 },
        { 950, 2, 12345, 700 }, { 1740, 4, 0, 30000 }, { 1280, 2, 900, -9000 }, { 1100, 4, 0, -15000 }, { 870, 2, 20000, 40000 }, { 1330, 4, 5000, -3000 } };
    uint32_t i;
    for (i = 0; i < sizeof T / sizeof *T; i++) {
        uint32_t n = beat(T[i].bpm, T[i].bars, T[i].lead, T[i].more), len = se_len(SR, T[i].bpm, 4, T[i].bars);
        se_par_t p;
        int r;
        open_(n);
        se_defaults(&p, n, 1);
        r = se_auto(&e, &p, 1200, 0, 4, work);
        OK(r, "a beat found in case", i);
        OK(cf_abs(p.b - p.a - (int32_t)len) <= (int32_t)len / 4000, "its length: off by, of case", (p.b - p.a - (int32_t)len) * 100 + (int32_t)i);
        OK(cf_abs(p.a - (int32_t)T[i].lead) <= 80, "its start: off by, of case", (p.a - (int32_t)T[i].lead) * 100 + (int32_t)i);
        put((uint32_t)p.a), put((uint32_t)p.b), put(p.bars), put(e.conf);
    }
    {                                      /* no beat: what is silent at both ends goes; nothing at all: all of it */
        se_par_t p;
        for (i = 0; i < 90000; i++) X[i] = i < 10000 || i > 70000 ? 0 : pk(noise(9000), noise(9000));
        open_(90000);
        se_defaults(&p, 90000, 1);
        OK(!se_auto(&e, &p, 1200, 0, 4, work), "noise has no beat", p.a);
        OK(cf_abs(p.a - 10000) < 80 && cf_abs(p.b - 70000) < 80, "the silence off it", p.a);
        put((uint32_t)p.a), put((uint32_t)p.b);
        for (i = 0; i < 5000; i++) X[i] = 0;
        open_(5000);
        se_defaults(&p, 5000, 1);
        OK(!se_auto(&e, &p, 1200, 0, 4, work) && p.a == 0 && p.b == 5000, "silence as it was", p.b);
        for (i = 64; i < 3000; i = i * 3 / 2) { X[0] = 0x40004000u; open_(i); se_defaults(&p, i, 1); se_auto(&e, &p, 1200, 1250, 4, work); OK(p.b > p.a, "a very short one", i); }
    }
}

int main(void)
{
    t_read();
    t_view();
    t_tempo();
    t_auto();
    OK(biggest <= SE_TMP * 4u, "a read at a time, at most", biggest);
    bench_puts("sedit: hash "), bench_putu(hash), bench_puts(fails ? ", FAILED\n" : ", every check ok\n");
    bench_exit(fails != 0);
    return 0;
}
