/* The input into the chain (engine.c ef_in_mix / in_mix) under the kernel's timing: the audio task's pass every
 * 2 ms drains the codec's input (ef_rec_input, before the render: kernel 1.59 audio.c) and renders blocks of 64
 * frames (two ef_render calls of 32) while fewer than QBLK (4) wait for the DMA; the DMA starts a block every 64
 * frames, or plays silence when none waits (an underrun: what comes after plays later).  Each frame handed to
 * ef_rec_input is kept (its value through the same DC blocker, and the input's time it was sampled at): every
 * output frame at full gain must be, word for word, the one the ring index it was read from holds, and its lag
 * (the output's time - the input's) must stay put but where an event moves it.
 *   intest [secs=6] [jit=0] [stall=0] [loss=0] [pre=0] [toggle=0] [ch=3] [seed=1]
 *     jit     a pass up to jit frames late (random; the passes stay 2 ms apart on average)
 *     stall   at 2 s, no pass for stall frames (the task held: the output under-runs, the lag grows)
 *     loss    at 3 s, the input loses loss frames (kernel audio_input_lost)
 *     pre     the ring fed and measured, silent (ef_in_mix(ch, 0): "resamp+in" waiting), on at 1 s
 *     toggle  off at 4 s, on again at 4.5 s
 *     ch      1 A, 2 B, 3 A + B (each channel its own noise)
 * Prints the lag (frames and ms: the ring's part, add the codec's and the half-band filters'), the frames out of
 * step after the fade-in, the engine's stats (worst slack, cuts, moves) and when it sounds.  Exit 1 if a frame
 * that sounds at full gain does not match. */
#include "../core/engine.c"
#include "params.h"
#include <stdio.h>
#include <stdlib.h>

const char *__asan_default_options(void) { return "detect_leaks=0"; }

#define BLKF 64u                          /* a DMA block at the engine's rate (128 at 44.1 kHz) */
#define QBLK 4u
#define PASS 44.1                         /* 2 ms */

static uint32_t rs = 1;
static uint32_t rnd(void) { rs = rs * 1664525u + 1013904223u; return rs >> 8; }

int main(int argc, char **argv)
{
    double secs = 6, t_pass = 0;
    uint32_t jit = 0, stall = 0, loss = 0, pre = 0, toggle = 0, ch = EF_IN_AB;
    uint32_t total, i, k, in_n = 0, in_idx = 0, b_play = 0, q_head = 0, q_tail = 0, lost_done = 0, stall_done = 0;
    int32_t *xl, *xr, *dv, *dt, *out, lr[2 * 32], x1 = 0, y = 0;   /* dv dt: each frame handed on, value and time */
    int16_t (*q)[BLKF];                   /* rendered blocks waiting */
    int32_t (*q_src)[BLKF];               /* their frames' ring index at full gain, -1 */
    int32_t *src_of;                      /* per output frame: the input frame it should be, -1 none */
    uint8_t *full;                        /* the input at full gain in that frame */
    int32_t lag = -1, first = -1;         /* the lag: as it ends */
    uint32_t bad = 0, checked = 0, lags = 0, underruns = 0;
    for (k = 1; k < (uint32_t)argc; k++) {
        char *e = strchr(argv[k], '=');
        if (!e) continue;
        *e++ = 0;
        if (!strcmp(argv[k], "secs")) secs = atof(e);
        else if (!strcmp(argv[k], "jit")) jit = (uint32_t)atoi(e);
        else if (!strcmp(argv[k], "stall")) stall = (uint32_t)atoi(e);
        else if (!strcmp(argv[k], "loss")) loss = (uint32_t)atoi(e);
        else if (!strcmp(argv[k], "pre")) pre = (uint32_t)atoi(e);
        else if (!strcmp(argv[k], "toggle")) toggle = (uint32_t)atoi(e);
        else if (!strcmp(argv[k], "ch")) ch = (uint32_t)atoi(e);
        else if (!strcmp(argv[k], "seed")) rs = (uint32_t)atoi(e);
        else { fprintf(stderr, "? %s\n", argv[k]); return 2; }
    }
    pdefaults((int32_t *)ctl.p);
    ctl.dbg_bypass = 1u | 2u;             /* tape and filter off: the bus after the chain is the input itself */
    ef_init();
    total = (uint32_t)(secs * EF_SR);
    xl = calloc(total + 64, sizeof *xl);
    xr = calloc(total + 64, sizeof *xr);
    dv = calloc(total + 64, sizeof *dv);
    dt = calloc(total + 64, sizeof *dt);
    out = calloc(total + 4 * BLKF, sizeof *out);
    src_of = malloc((total + 4 * BLKF) * sizeof *src_of);
    full = calloc(total + 4 * BLKF, 1);
    q = calloc(256, sizeof *q);
    q_src = calloc(256, sizeof *q_src);
    for (i = 0; i < total + 4 * BLKF; i++) src_of[i] = -1;
    for (i = 0; i < total + 64; i++) {    /* the input, 16-bit as ef_rec_input sees it */
        xl[i] = (int32_t)(rnd() % 40000u) - 20000;
        xr[i] = (int32_t)(rnd() % 40000u) - 20000;
    }
    ef_in_mix((int)ch, !pre);
    for (;;) {
        double t_next = t_pass + PASS;
        uint32_t t;
        /* the DMA: every block boundary up to this pass takes the next block, or plays silence */
        t = (uint32_t)t_pass;
        while ((b_play + 1u) * BLKF <= t) {
            b_play++;
            if (q_head != q_tail) {
                uint32_t p = b_play * BLKF;
                for (i = 0; i < BLKF && p + i < total; i++) {
                    out[p + i] = q[q_tail & 255u][i];
                    src_of[p + i] = q_src[q_tail & 255u][i];
                    full[p + i] = src_of[p + i] >= 0;
                }
                q_tail++;
            } else if (b_play * BLKF < total)
                underruns++;
        }
        if (t >= total) break;
        if (stall && !stall_done && t >= 2u * EF_SR) {     /* the task held */
            stall_done = 1;
            t_pass += stall;
            continue;
        }
        if (pre && t >= EF_SR) ef_in_mix((int)ch, 1);
        if (toggle && t >= 4u * EF_SR && t < 9u * EF_SR / 2u) ef_in_mix(EF_IN_OFF, 0);
        else if (toggle && t >= 9u * EF_SR / 2u) ef_in_mix((int)ch, 1);
        /* the drain, before the render: the input up to now (minus the ISR's 3 frames at 44.1 kHz, the decimator) */
        {
            uint32_t upto = t > 2u ? t - 2u : 0u;
            if (loss && !lost_done && upto >= 3u * EF_SR) {
                lost_done = 1;
                in_idx += loss;           /* frames that never reach the ring */
            }
            while (in_idx < upto) {
                int32_t buf[2 * 64];
                uint32_t n = upto - in_idx < 64u ? upto - in_idx : 64u;
                uint32_t w0 = in_w;
                for (i = 0; i < n; i++) {
                    buf[2 * i] = xl[in_idx + i] << 8;
                    buf[2 * i + 1] = xr[in_idx + i] << 8;
                }
                ef_rec_input(buf, n);
                if (in_w != w0)           /* the ring fed (on, or fading out): its frames, as its DC blocker makes them */
                    for (i = 0; i < n; i++) {
                        int32_t xx = ch == EF_IN_A ? xl[in_idx + i] : ch == EF_IN_B ? xr[in_idx + i]
                                     : (xl[in_idx + i] + xr[in_idx + i]) >> 1;
                        y += ((xx - x1) << 8) - (y >> 8);
                        x1 = xx;
                        dv[w0 + i] = clampi(y >> 8, -32767, 32767);
                        dt[w0 + i] = (int32_t)(in_idx + i);
                    }
                in_idx += n;
                in_n = in_w;
            }
        }
        /* the render: blocks while fewer than QBLK wait */
        while (q_head - q_tail < QBLK) {
            for (k = 0; k < 2; k++) {
                uint32_t r0 = in.r, st = in.st;
                int32_t g0 = in.g;
                ef_render(lr, 0, 32);
                for (i = 0; i < 32; i++)
                    q[q_head & 255u][32 * k + i] = (int16_t)clampi(busL[i], -32768, 32767);
                for (i = 0; i < 32; i++)
                    q_src[q_head & 255u][32 * k + i] = st != IN_OFF && in.r == r0 + 32u && g0 == 32768 && in.g == 32768
                                                       && in_on ? (int32_t)(r0 + i) : -1;
            }
            q_head++;
        }
        t_pass = t_next + (jit ? (double)(rnd() % (jit + 1u)) - jit / 2.0 : 0.0);
        if (t_pass < t_next - PASS / 2) t_pass = t_next;
    }
    printf("intest secs %.1f jit %u stall %u loss %u pre %u toggle %u ch %u\n", secs, (unsigned)jit, (unsigned)stall,
           (unsigned)loss, (unsigned)pre, (unsigned)toggle, (unsigned)ch);
    /* every frame at full gain: the ring's frame it was read from, word for word; its lag */
    for (i = 0; i < total; i++) {
        int32_t r = src_of[i], l;
        if (!full[i] || r < 0) continue;
        if (first < 0) first = (int32_t)i;
        if ((uint32_t)r >= in_n || out[i] != dv[r]) {
            if (bad < 8) printf("  frame %u (%.3f s): not the ring's frame %d\n", (unsigned)i, (double)i / EF_SR, (int)r);
            bad++;
            continue;
        }
        checked++;
        l = (int32_t)i - dt[r];
        if (l != lag) {
            if (lag >= 0) {
                printf("  frame %u (%.3f s): lag %d -> %d\n", (unsigned)i, (double)i / EF_SR, (int)lag, (int)l);
                lags++;
            }
            lag = l;
        }
    }
    printf("  sounds from %.3f s, lag %d frames (%.2f ms; the ring's part: + the codec's and the half-band filters')\n",
           first >= 0 ? (double)first / EF_SR : -1.0, (int)lag, lag * 1000.0 / EF_SR);
    printf("  %u frames at full gain matched, %u not, %u lag changes; output under-runs %u\n", (unsigned)checked,
           (unsigned)bad, (unsigned)lags, (unsigned)underruns);
    printf("  engine: worst slack %d, lag in ring %d, cuts %u, moves %u\n", (int)in_last, (int)in_lag, (unsigned)in_cuts,
           (unsigned)in_moves);
    return bad ? 1 : 0;
}
