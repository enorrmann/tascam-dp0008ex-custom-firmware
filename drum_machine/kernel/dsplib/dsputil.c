/*
 * Kernel DSP library (dsplib.h): pitch, ready-made ladder filter.
 * Portable C, no 64-bit multiplies or divides.
 */
#include "dsplib.h"

/* ---------------------------------------------------------------- */
static uint32_t rate_hz = 44100;
static uint32_t inc_a4 = 42852282u;        /* 440 / 44100 * 2^32 */

/* (hi:lo) / d, shift-subtract (init paths only) */
uint32_t dsp_udiv64(uint32_t hi, uint32_t lo, uint32_t d)
{
    uint32_t q = 0, r = hi % d;
    int i;
    for (i = 31; i >= 0; i--) {
        uint32_t top = r >> 31;
        r = (r << 1) | ((lo >> i) & 1);
        if (top || r >= d) {
            r -= d;
            q |= 1u << i;
        }
    }
    return q;
}

void dsp_pitch_init(uint32_t rate)
{
    if (!rate) rate = 44100;
    rate_hz = rate;
    inc_a4 = dsp_udiv64(440, 0, rate);     /* 440 * 2^32 / rate */
}

uint32_t dsp_rate(void) { return rate_hz; }

uint32_t dsp_ms_to_frames(uint32_t ms)
{
    if (ms > 4000000) ms = 4000000;        /* 4000 s: no overflow below */
    return ms / 1000 * rate_hz + (ms % 1000) * rate_hz / 1000;
}

uint32_t dsp_pitch_inc(int32_t note_q16)
{
    /* octaves from A4 in Q16: (n - 69) / 12 */
    int32_t d = note_q16 - (69 << 16), oi;
    int32_t o = d / 12;
    uint32_t m, inc;
    if (d < 0 && o * 12 != d) o--;         /* floor (o is in Q16 units already) */
    oi = o >> 16;                          /* arithmetic shift = floor */
    m = dsp_exp2_frac((uint32_t)o & 0xffff);   /* 2^frac * 2^31 */
    inc = dsp_umulh(inc_a4, m);            /* inc_a4 * 2^frac / 2 */
    oi += 1;
    if (oi >= 0) {
        if (oi > 6 || inc > (0x7fffffffu >> oi)) return 0x7fffffffu;   /* at / above Nyquist */
        return inc << oi;
    }
    if (oi < -31) return 0;
    return inc >> -oi;
}

/* ---------------------------------------------------------------- */
uint32_t vaflt_g(int32_t c)
{
    if (c < 0) c = 0;
    if (c > 1016) c = 1016;
    return flt_g[c >> 3] + (((flt_g[(c >> 3) + 1] - flt_g[c >> 3]) * (uint32_t)(c & 7)) >> 3);
}

/* Coefficients as the drum machine's ladder_run (engine.c): four TPT
 * one-poles, feedback solved without delay for the linear part, the
 * input soft-clipped:  u = sat(A x - KB S'),  S' = G (G (G s1 + s2) + s3) + s4,
 * B = 1 / (1 + g), G = g B, D = 1 / (1 + k G^4), A = (1 + k cmp) D, KB = k D B.
 * ladder: cmp 1/4, k to 4.5; acid: 18 dB, cmp 0.6, k to 3.9; warm: cmp 1. */
void vaflt_set(struct vaflt *f, int32_t c, int32_t reso, int type)
{
    uint32_t g24 = vaflt_g(c);
    int32_t B = (int32_t)((1u << 30) / ((((uint32_t)1 << 24) + g24) >> 9)), G, G4, k12, m12, D, A, KB, kg;
    if (reso < 0) reso = 0;
    if (reso > 32767) reso = 32767;
    if (B > 32767) B = 32767;
    G = 32768 - B;
    G4 = (G * G) >> 15;
    G4 = (G4 * G4) >> 15;
    k12 = (reso * (type == VAF_ACID ? 15974 : 18432)) >> 15;              /* k Q12: 3.9 / 4.5 */
    m12 = 4096 + (k12 * (type == VAF_WARM ? 4096 : type == VAF_ACID ? 2458 : 1024) >> 12);
    D = (int32_t)((1u << 27) / (uint32_t)(4096 + ((k12 * G4) >> 15)));     /* Q15 */
    if (D > 32767) D = 32767;
    A = (m12 * D) >> 15;                                                   /* Q12 */
    KB = (int32_t)(((k12 * D) >> 15) * B >> 15);                           /* Q12 */
    kg = KB * G;                                                           /* Q27 */
    f->k.g = G << 16;
    f->k.ax = A << 16;                     /* A / 8, Q31 */
    f->k.c4 = -(KB << 12);                 /* KB / 128, Q31 */
    f->k.c3 = -(kg >> 3);
    kg = (kg >> 15) * G;
    f->k.c2 = -(kg >> 3);
    kg = (kg >> 15) * G;
    f->k.c1 = -(kg >> 3);
    f->type = (uint8_t)type;
}

void vaflt_reset(struct vaflt *f)
{
    f->st[0] = f->st[1] = f->st[2] = f->st[3] = 0;
}

void vaflt_run(struct vaflt *f, int32_t *t, uint32_t m, uint32_t *nz)
{
    if (flt_ladder) flt_ladder(t, m, f->st, &f->k, nz, f->type == VAF_ACID);
    else flt_ladder_c(t, m, f->st, &f->k, nz, f->type == VAF_ACID);
}
