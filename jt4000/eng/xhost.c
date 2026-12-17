/* 32 kHz SDK engines on the 44.1 kHz DP-008EX; see xhost.h. */
#include <string.h>
#include "xhost.h"

static const struct xsdk *S;

/* ---- the UI task's commands, drained by the render (one writer) ---- */
#define QN 64
static struct { uint8_t cmd; int16_t a, b; } q[QN];
static volatile uint8_t q_w, q_r;

void xh_post(int cmd, int a, int b)
{
    uint8_t n = (uint8_t)((q_w + 1) % QN);
    if (n == q_r) return;                                    /* full: dropped */
    q[q_w].cmd = (uint8_t)cmd;
    q[q_w].a = (int16_t)a;
    q[q_w].b = (int16_t)b;
    q_w = n;
}

/* ---- the analog filter (xdsp.h xd_ana), at 32 kHz ---- */
static struct xd_ana A XD_DATA;
static int32_t oz[4] XD_DATA;                /* the output's state, Q24 */
#define ANA_SMOOTH C31(0.474412)             /* the SDK's 0.01 a sample: 1 - 0.99^64 a block */
static int32_t master = 32767;               /* Q15 */
static volatile int32_t s_on, s_rev, s_dly, s_mode = 3;   /* the sends: see xh_send */
static volatile int32_t f_rev, f_dly, f_aux;                 /* xh_fx_send, xh_fx_aux, Q15 */
int32_t *volatile xh_auxp;
static volatile uint8_t s_b;                                 /* xh_send_b */
static int32_t bfb[64], bx[3];                               /* send_b: the block, the last three samples, Q24 */
volatile uint8_t xh_own_fx;
volatile int16_t xh_ctl;
#ifdef JT_HOST
volatile uint8_t xh_int_fx = 1;                              /* the host tests: as the SDK */
#else
volatile uint8_t xh_int_fx;
#endif
volatile uint8_t xh_own_filter;
static volatile int16_t f_cut = 1000, f_res;                 /* the faders, as the UI posts them at start */
static volatile uint8_t f_moved;

int xh_fader(int *cut, int *res) { *cut = f_cut; *res = f_res; return f_moved; }

void xd_filter(int cutoff, int resonance)
{
    A.cut = (int16_t)xclamp(cutoff, 0, 1000);
    A.res = (int16_t)xclamp(resonance, 0, 1000);
}

/* xsdk dry: no filter, the samples as they are (in flash: SRAM0 is full) */
__attribute__((noinline)) static void dry_copy(int32_t *o, const int16_t *src)
{
    int i;
    for (i = 0; i < 64; i++) o[i] = src[i] * 512;
}

/* send_src through the same filter (a ladder of its own): the sends as the
 * output's were, without the drums */
static int32_t az[4], afb[64];
__attribute__((noinline)) static void aux_block(const int16_t *src)   /* in flash: SRAM0 is full (once a block) */
{
    int i;
    if (S->dry) { dry_copy(afb, src); return; }
    for (i = 0; i < 64; i++) afb[i] = xd_ana_next(&A, az, src[i] * 512);
}


/* ---- 32 kHz blocks into the 44.1 kHz output: 4-point Hermite ---- */
#define STEP 3116459007u                     /* 32000 / 44100 x 2^32 */
static int16_t blk[64] XD_DATA;
static int32_t h[4] XD_DATA;                 /* the last four 32 kHz samples, Q24 after the filter */
static int32_t hc[4] XD_DATA;                /* their Hermite polynomial (h[1], c1, c2, c3): once an input sample */
static uint32_t frac, at = 64;


__attribute__((noinline)) static void drain(void)   /* once a block: in flash (SRAM0 is full) */
{
    while (q_r != q_w) {
        int c = q[q_r].cmd, a = q[q_r].a, b = q[q_r].b;
        q_r = (uint8_t)((q_r + 1) % QN);
        switch (c) {
        case XC_KEY_ON: S->key(a, b ? b : 100); break;
        case XC_KEY_OFF: S->key(a, 0); break;
        case XC_STOP: S->stop(); break;
        case XC_FILTER:
            if (a != f_cut) f_moved |= 1;
            if (b != f_res) f_moved |= 2;
            f_cut = (int16_t)a;
            f_res = (int16_t)b;
            if (!xh_own_filter) xd_filter(a, b);
            break;
        case XC_MASTER: master = a * 32767 / 127; break;
        case XC_SENDMODE: s_mode = a >= 1 && a <= 4 ? a : 3; break;
        case XC_KSEND: s_rev = a * 258; s_dly = b * 258; s_on = a || b; break;
        default: if (S->control) S->control(c, c == XC_PAD ? a + (b ? 0x100 : 0) : a); break;   /* XC_PAD: pad 0..7, + 0x100 pressed */
        }
    }
}

static int32_t fb[64] XD_DATA;              /* the block through the analog filter, Q24 */
static int32_t ax[3];                       /* send_src: the last three samples, Q24 (ax[0], ax[1] = h[1], h[2]) */

static int32_t next_in(void)                                 /* one 32 kHz sample, filtered */
{
    if (at >= 64) {
        int i;
        drain();
        S->render(blk, 64);
        if (S->dry) dry_copy(fb, blk);
        else {
            xd_ana_set(&A);
            for (i = 0; i < 64; i++) fb[i] = xd_ana_next(&A, oz, blk[i] * 512);
        }
        if (S->send_src && (s_on || f_rev || f_dly)) aux_block(S->send_src);
        if (S->send_b && s_b) dry_copy(bfb, S->send_b);
        at = 0;
    }
    return fb[at++];
}

void xh_send(int on, int rev_q15, int dly_q15) { s_rev = rev_q15; s_dly = dly_q15; s_on = on; }
void xh_send_b(int on) { s_b = (uint8_t)(on != 0); }
void xh_fx_send(int32_t rev_q24, int32_t dly_q24)
{
    f_rev = xclamp(rev_q24, 0, X1) >> 9;
    f_dly = xclamp(dly_q24, 0, X1) >> 9;
}
void xh_fx_aux(int32_t q24) { f_aux = xclamp(q24, 0, X1) >> 9; }

static int mode_keyed(void) { return S->keyed && s_mode == 3; }

/* send A (reverb) and B (delay) from the output (or send_src, which the
 * render left in send[2 i]): 1 A on both, 2 B on both, 3 L = A, R = B,
 * 4 insert (all into the effect, the dry muted); b: send_b, left in
 * send[2 i + 1], goes where B goes (2: both, 3: R) */
__attribute__((noinline)) static void sends(int32_t *lr, int32_t *send, uint32_t frames, int aux, int b)
{
    int own = xh_own_fx, key = own && mode_keyed(), kv = 0;
    int32_t ga = (s_on ? s_rev : 0) + (own ? f_rev : 0), gb = (s_on ? s_dly : 0) + (own ? f_dly : 0), mode = s_mode;
    uint32_t i;
    if (key) {
        kv = (int32_t)xh_ctl << 8;                           /* 24-bit, as the mix */
        if (S->keyed == 2) xh_ctl = 0;
    }
    if (!ga && !gb && !kv && !b) { memset(send, 0, frames * 8); return; }
    if (ga > 32767) ga = 32767;
    if (gb > 32767) gb = 32767;
    if (mode == 1) gb = ga;
    else if (mode == 2) ga = gb;
    else if (mode == 4) { ga = gb = 32767; aux = 0; }
    if (key || mode == 1 || mode == 4) b = 0;
    for (i = 0; i < frames; i++) {
        int32_t y = aux ? send[2 * i] : lr[2 * i], e = b ? send[2 * i + 1] : 0;
        send[2 * i] = dsp_mulq15(y, ga) + (mode == 2 ? e : 0);
        send[2 * i + 1] = key ? kv : dsp_mulq15(y, gb) + e;
        if (mode == 4) lr[2 * i] = lr[2 * i + 1] = 0;
    }
}

XD_CODE void xh_render(int32_t *lr, int32_t *send, uint32_t frames)
{
    uint32_t i, old = xd_macsr_set(0x20);                    /* signed fractional, truncate */
    const int16_t *aux = send && (s_on || f_rev || f_dly) ? S->send_src : 0, *sb = send && s_b ? S->send_b : 0;
    for (i = 0; i < frames; i++) {
        /* Hermite between h[1] and h[2], t = frac */
        int32_t t = (int32_t)(frac >> 8), t31 = t * 128;      /* Q24, Q31 (t < 1) */
        int32_t y = hc[0] + m31(m31(m31(hc[3], t31) + hc[2], t31) + hc[1], t31);
        y = m31(xd_softclip(y), master << 16) / 2;           /* x master; Q24 -> 24-bit (x 0.5) */
        lr[2 * i] = lr[2 * i + 1] = y;
        if (aux) send[2 * i] = m31(ax[0] + m31(ax[1] - ax[0], t31), master << 16) / 2;   /* linear: a send */
        if (sb) send[2 * i + 1] = m31(bx[0] + m31(bx[1] - bx[0], t31), master << 16) / 2;
        frac += STEP;
        if (frac < STEP) {                                   /* past h[2]: one sample in */
            h[0] = h[1]; h[1] = h[2]; h[2] = h[3];
            h[3] = next_in();
            hc[0] = h[1];
            hc[1] = (h[2] - h[0]) / 2;
            hc[2] = h[0] - h[1] * 5 / 2 + h[2] * 2 - h[3] / 2;
            hc[3] = (h[3] - h[0]) / 2 + (h[1] - h[2]) * 3 / 2;
            if (aux) { ax[0] = ax[1]; ax[1] = ax[2]; ax[2] = afb[at - 1]; }
            if (sb) { bx[0] = bx[1]; bx[1] = bx[2]; bx[2] = bfb[at - 1]; }
        }
    }
    xd_macsr_put(old);
    if (xh_auxp) {                                           /* the third send: the output before the sends' modes */
        int32_t g = xh_own_fx ? f_aux : 0, *p = xh_auxp;
        if (g > 32767) g = 32767;
        if (g)
            for (i = 0; i < frames; i++) p[i] = dsp_mulq15(lr[2 * i], g);
        xh_auxp = p + frames;
    }
    if (send) sends(lr, send, frames, aux != 0, sb != 0);
}

void xh_start(const struct xsdk *s)
{
    S = s;
    s_on = 0;
    f_rev = f_dly = f_aux = 0;
    xh_ctl = 0;
    s_mode = 1;
    xh_own_filter = 0;
    f_cut = 1000;
    f_res = 0;
    f_moved = 0;
    q_r = q_w = 0;
    xd_ana_init(&A, XD_RATE, ANA_SMOOTH);
    memset(oz, 0, sizeof oz);
    memset(h, 0, sizeof h);
    memset(hc, 0, sizeof hc);
    memset(ax, 0, sizeof ax);
    memset(bx, 0, sizeof bx);
    s_b = 0;
    memset(az, 0, sizeof az);
    frac = 0;
    at = 64;
    xd_seed = 0x1234ABCD;
    {
        uint32_t old = xd_macsr_set(0x20);
        s->reset();
        xd_ana_set(&A);
        xd_macsr_put(old);
    }
}

/* the UI task's calls: the engine's maths wants the EMAC's mode too */
void xh_preset(int n)
{
    uint32_t old = xd_macsr_set(0x20);
    if (S && S->preset) S->preset(n);
    xd_macsr_put(old);
}

void xh_apply(void)
{
    uint32_t old = xd_macsr_set(0x20);
    if (S && S->apply) S->apply();
    xd_macsr_put(old);
}

#ifndef __mcoldfire__
/* host tests: the engine's own 32 kHz blocks, the queue drained first */
void xh_test_filter(int *cut, int *res) { *cut = A.cut; *res = A.res; }

void xh_test_render32(int16_t *out, int n)
{
    drain();
    S->render(out, n);
}
#endif
