/* SPDX-License-Identifier: MIT
 * LOOPER tools/bench: one scene of the engine (core/engine.c, core/store.c) with everything that multiplies in it: input
 * gains, DC filter, formats, takes, their seams, a loop read by blocks, levels and pans moving, sends, the insert, the
 * monitor, the click, the master, the tempo moving (loops at any rate, a take across it), a loop taking another's place, the
 * tracks' inserts.  engine_check.sh builds it twice, for the PC (the C models of cfint.h and mixspan.h)
 * and for the ColdFire (the EMAC; emu/out/cfrun), and compares what they print: a hash of every word a part. */
#include <string.h>
#include "lp.h"
#include "mfx.h"
#ifdef __mcoldfire__
#include "mixspan.h"
mix_span_fn mix_span_stereo_u = mix_span_stereo_u_emac;      /* (kernel src/mixspan_sel.c) */
mix_span_fn mix_span_stereo = mix_span_stereo_emac;
/* (mfx.c's: its names are looked up, its texts not made here) */
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *(const uint8_t *)a - *(const uint8_t *)b; }
int snprintf(char *b, unsigned long n, const char *f, ...) { (void)f; if (n) *b = 0; return 0; }
#endif

void bench_puts(const char *s);
void bench_putu(uint32_t v);
void bench_exit(int c);

#define MEM   LP_MINMEM
#define FB    18u                                            /* blocks of a file */
static int16_t mem[MEM * LP_BFR * 2 + 8] __attribute__((aligned(16)));
static int16_t pre[LP_PREBYTES / 2u + 8] __attribute__((aligned(16)));
static int16_t file_[2][FB * LP_BFR * 2] __attribute__((aligned(16)));      /* tracks 0 and 1 */
static uint32_t now_, in_, h_;

static void mixh(uint32_t v) { h_ = (h_ ^ v) * 16777619u; h_ ^= h_ >> 13; }
static int32_t noise(uint32_t i) { uint32_t x = i * 2654435761u; x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; return (int32_t)x >> 9; }   /* 24 bits */

static int f_rd(int t, const lp_ply_t *p, uint32_t b, int16_t *d, uint32_t n) { (void)p; if (b >= FB) b = FB - 1; memcpy(d, file_[t & 1] + b * LP_BFR * 2, n * 4); return 0; }
static int f_wr(int t, uint32_t b, const int16_t *s, uint32_t n) { if (b < FB) memcpy(file_[t & 1] + b * LP_BFR * 2, s, n * 4); return 0; }
static int f_ok(int t) { (void)t; return 1; }
static const lp_io_t IO = { f_rd, f_wr, f_ok, 0 };

static void run(uint32_t blocks)
{
    static int32_t lr[2 * LP_BLK], send[2 * LP_BLK], ib[2 * LP_BLK];
    static uint32_t w[LP_BLK];
    uint32_t i, k;
    int s;
    while (blocks--) {
        for (k = 0; k < 2; k++) {                            /* (512 frames behind the render, 64 at a time) */
            for (i = 0; i < 64; i++) ib[2 * i] = noise(2 * (in_ + i)) >> 1, ib[2 * i + 1] = (noise(2 * (in_ + i) + 1) >> 1) + 300000;
            in_ += 64;
            lp_input(ib, 64, 512u + 128u - 64u * (k + 1u));
        }
        s = lp_render(lr, send, LP_BLK);
        mixh((uint32_t)s);
        if (s == 1) for (i = 0; i < 2 * LP_BLK; i++) mixh((uint32_t)send[i]);
        if (s) for (i = 0; i < 2 * LP_BLK; i++) mixh((uint32_t)lr[i]);
        s = lp_post(lr, w, LP_BLK, s);
        mixh((uint32_t)s);
        if (s) for (i = 0; i < LP_BLK; i++) mixh(w[i]);
        now_ += LP_BLK;
        for (i = 0; i < 4 && lp_disk_step(&IO); i++) ;
        for (i = 0; i < LP_TR; i++) lp_take_saved((int)i);
    }
}
static void say(const char *what)
{
    uint32_t i, m = h_;
    for (i = 0; i < FB * LP_BFR * 2; i += 7) mixh((uint16_t)file_[0][i]), mixh((uint16_t)file_[1][i]);
    bench_puts(what);
    bench_puts(": ");
    bench_putu(m);
    bench_puts(" files ");
    bench_putu(h_);
    bench_puts("\n");
}

int main(int argc, char **argv)
{
    int i;
    (void)argc, (void)argv;
    h_ = 2166136261u;
    lp_init(mem, MEM, pre);
    lp_tempo(3000, 4);                                       /* a bar: 35280 frames, 276 blocks */
    lp_e.in_gain[0] = 300476065;                             /* +7 dB */
    lp_e.in_gain[1] = 168970108;
    lp_e.master = 23170;
    lp_e.click_g = 21000;
    lp_e.mon_send = 12345 << 16;
    lp_e.mon_g = 20011 << 16;
    for (i = 0; i < LP_TR; i++) lp_gains(i, 127 - 9 * i, 10 + 15 * i, i % 3 ? 100 - 11 * i : 0);
    run(200);
    lp_e.rec_bars = 4;                                       /* 17.2 blocks: from the card */
    lp_cmd(OP_ARM, 0);
    lp_cmd(OP_PLAY, 0);
    run(600);
    say("count-in, a take, the monitor");
    run(900);
    say("its loop from the card");
    lp_e.fmt = FMT_AB;
    lp_e.rec_bars = 1;
    lp_cmd(OP_ARM, 1);
    run(1500);
    say("a second take, mono");
    for (i = 0; i < 60; i++) {
        lp_gains(0, (i * 37) & 127, (i * 53) & 127, (i * 29) & 127);
        lp_gains(1, (i * 41) & 127, (i * 11) & 127, (i * 71) & 127);
        lp_e.master = (i * 7919) & 32767;
        run(5);
    }
    say("levels, pans, sends moving");
    lp_e.fx_insert = 1;
    run(100);
    lp_e.fx_insert = 0;
    lp_e.monitor = MON_ON;
    run(150);
    lp_cmd(OP_STOP, 0);
    run(20);
    lp_cmd(OP_PLAY, 0);
    run(300);
    say("insert, monitor, STOP, PLAY");
    lp_e.monitor = MON_OFF;
    lp_tempo(2713, 4);                                       /* the loops as tapes, faster; over their ends, the blocks' */
    run(700);
    say("faster");
    lp_tempo(2000, 4);
    lp_swap(1, 5, 35280, 1);
    lp_e.rec_bars = 1;
    lp_cmd(OP_ARM, 2);
    for (i = 0; i < 40; i++) lp_tempo((uint32_t)(2000 + 23 * i), 4), run(40);
    say("a take across tempos, a loop in another's place");
    {
        static const uint8_t FX[4] = { MFX_FILTDRV, MFX_SYNCDLY, MFX_REVERB, MFX_LOFI };
        static uint32_t im[4][65536 + 64] __attribute__((aligned(16)));
        int16_t v[6];
        int k;
        for (i = 0; i < 4; i++) {
            for (k = 0; k < 6; k++) v[k] = (int16_t)mfx_def(FX[i], k);
            lp_insert(i & 1, FX[i], 1, v);
            run(2);
            lp_ins_mem(i & 1, 0, 0);
            lp_ins_mem(i & 1, im[i], sizeof im[i]);
            run(130);
        }
        lp_cmd(OP_STOP, 0);
        run(60);
    }
    say("inserts");
    bench_puts("under ");
    bench_putu(lp_e.under);
    bench_puts(" takes ");
    bench_putu(lp_e.takes);
    bench_puts(" bars ");
    bench_putu(lp_e.cyc_bars);
    bench_puts("\n");
    bench_exit(0);
    return 0;
}
