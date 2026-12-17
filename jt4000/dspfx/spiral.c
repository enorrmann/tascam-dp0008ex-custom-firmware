/*
 * DSP effect module "spiral": the frequency-shifter feedback delay of
 * ZAPBOX (Style zapbox) and OVERRIDE (Style override), as their render
 * ran it at 16 kHz (eng/zapbox.c spiral_next, eng/override.c
 * hilbert_step_16k), here at any rate (delay, shift and filters scaled;
 * the Hilbert all-pass pairs are wide-band, the same at every rate).
 *
 * The send link carries (FXH_SEND_A | FXH_SEND_B, eng/xhost.c "keyed"):
 *   L = the engine's output (x master / 2),
 *   R = the engine's control word, through each block:
 *       |R| < 128   the spiral is off: no output, its state kept;
 *       |R| < 1024  on, as the parameters say;
 *       else        on, shift = R / 128 Hz, feedback 0.82, mix 0.85
 *                   (OVERRIDE's spiral pads).
 * Output: the spiral x Mix, both channels.
 */
#include "jtfx.h"

enum { P_STYLE, P_TIME, P_SHIFT, P_FB, P_MIX, NP };
enum { ST_ZAP, ST_OVR };

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];
static const char styles[] = "zapbox|override";

__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "spiral", FX_ADDR(_image_end), FX_ADDR(_bss_end), NP, FXH_SEND_A | FXH_SEND_B | FXH_BLOCK, 1,
    {
        { "Style", 0, 1, 0, FXU_LIST, 0, styles },
        { "Time", 5, 300, 105, FXU_MS, 0, 0 },
        { "Shift", -200, 200, 66, FXU_HZ, 0, 0 },
        { "Fback", 0, 999, 600, FXU_NONE, 0, 0 },          /* the feedback gain x 1000 */
        { "Mix", 0, 999, 500, FXU_NONE, 0, 0 },            /* the wet gain x 1000 */
    },
    init, set_param, process,
};

/* the 16 kHz filters at the four rates: high-pass pole, low-pass coefficient */
static const int16_t ZAP_HP[4] = { 32505, 32243, 31984, 31727 }, ZAP_LP[4] = { 11095, 18434, 23287, 26498 };
static const int16_t OVR_HP[4] = { 32589, 32411, 32233, 32057 }, OVR_LP[4] = { 8848, 15307, 20022, 23464 };
static const int32_t ZAP_CA[4] = { C30(0.4794009), C30(0.8762185), C30(0.9765976), C30(0.9974993) };
static const int32_t ZAP_CB[4] = { C30(0.1617585), C30(0.7330289), C30(0.9453497), C30(0.9905992) };
static const int32_t OVR_A[4] = { C30(0.6923878), C30(0.9360654), C30(0.9882295), C30(0.9987488) };
static const int32_t OVR_B[4] = { C30(0.4021921), C30(0.8561711), C30(0.9722910), C30(0.9952885) };

static int16_t *buf;
static uint32_t mask, w, dv, dly;
static int32_t par[NP], style, inc, fbq, mixq, hpc, lpc;
static uint32_t ph;
static void (*io)(void);
static int32_t s1a[4], s2a[4], s1b[4], s2b[4], az1, hp_x, hp_y, lp_y;          /* ZAPBOX */
static int32_t ax1[4], ax2[4], ay1[4], ay2[4], bx1[4], bx2[4], by1[4], by2[4], bd;   /* OVERRIDE */

static void update(void)
{
    style = par[P_STYLE];
    dly = ms_samples((uint32_t)par[P_TIME], dv);
    if (dly < 1) dly = 1;
    if (dly > mask - 1) dly = mask - 1;
    inc = par[P_SHIFT] * 97392 * (int32_t)dv;                      /* Hz x 2^32 / rate */
    fbq = (par[P_FB] * 33554) >> 10;                               /* / 1000, Q15 */
    /* / 1000 x 0.5 (master / 2 in), x the gain of the soft clips the SDK's
     * wet went through after it (the engine's output, xhost's), measured:
     * ZAPBOX x 3.16, OVERRIDE x 2 */
    mixq = (par[P_MIX] * (par[P_STYLE] == ST_OVR ? 33554 : 53017)) >> 10;
    hpc = style == ST_OVR ? BY_DIV(OVR_HP, dv) : BY_DIV(ZAP_HP, dv);
    lpc = style == ST_OVR ? BY_DIV(OVR_LP, dv) : BY_DIV(ZAP_LP, dv);
}

static int init(const struct fx_host *h)
{
    uint32_t i, need, size = 256;
    dv = h->div;
    io = h->io;
    need = ms_samples(310, dv) + 2;
    while (size < need) size <<= 1;
    buf = (int16_t *)h->alloc(size * 2);
    if (!buf) return -1;
    mask = size - 1;
    for (i = 0; i < NP; i++) par[i] = fx_module.p[i].def;
    update();
    return 0;
}

static void set_param(uint32_t id, int32_t v)
{
    if (id >= NP) return;
    par[id] = v;
    update();
}

static inline int16_t i16(int32_t x) { return (int16_t)(x > 32767 ? 32767 : x < -32767 ? -32767 : x); }

static int32_t zap(int32_t x, int32_t dinc, int32_t fb)
{
    int32_t del = buf[(w - dly) & mask], xa = del, xb = del, hq, sh, hp, f;
    int k;
    for (k = 0; k < 4; k++) {                                      /* path A: the quadrature */
        int32_t v = xa + mul30e(s2a[k], ZAP_CA[k]), y = s2a[k] - mul30e(v, ZAP_CA[k]);
        s2a[k] = s1a[k];
        s1a[k] = v;
        xa = y;
    }
    hq = az1;
    az1 = xa;
    for (k = 0; k < 4; k++) {                                      /* path B: the reference */
        int32_t v = xb + mul30e(s2b[k], ZAP_CB[k]), y = s2b[k] - mul30e(v, ZAP_CB[k]);
        s2b[k] = s1b[k];
        s1b[k] = v;
        xb = y;
    }
    ph += (uint32_t)dinc;
    sh = mulq(xb, sin15(ph + 0x40000000u)) - mulq(hq, sin15(ph));
    hp = mulqe(hp_y + sh - hp_x, hpc);
    hp_x = sh;
    hp_y = hp;
    lp_y += mulqe(hp - lp_y, lpc);
    f = sclip(mulq(lp_y, 37683));                                  /* x 1.15 */
    buf[w] = i16(sclip(mulqe(x + mulqe(f, fb), 27853)));            /* x 0.85 */
    w = (w + 1) & mask;
    return f;
}

static int32_t ovr(int32_t x, int32_t dinc, int32_t fb)
{
    int32_t d = buf[(w - dly) & mask], a = d, b = bd, sh, hp;
    int k;
    for (k = 0; k < 4; k++) {
        int32_t y = mul30e(a - ay2[k], OVR_A[k]) + ax2[k];
        ax2[k] = ax1[k]; ax1[k] = a;
        ay2[k] = ay1[k]; ay1[k] = y;
        a = y;
    }
    bd = d;
    for (k = 0; k < 4; k++) {
        int32_t y = mul30e(b - by2[k], OVR_B[k]) + bx2[k];
        bx2[k] = bx1[k]; bx1[k] = b;
        by2[k] = by1[k]; by1[k] = y;
        b = y;
    }
    ph += (uint32_t)dinc;
    sh = mulq(a, sin15(ph + 0x40000000u)) - mulq(b, sin15(ph));
    hp = sh - hp_x + mulqe(hp_y, hpc);
    hp_x = sh;
    hp_y = hp;
    lp_y += mulqe(hp - lp_y, lpc);
    buf[w] = i16(sclip(mulqe(x, 23593) + mulqe(lp_y, fb)));         /* x 0.72 */
    w = (w + 1) & mask;
    return lp_y;
}

/* a block (FXH_BLOCK): a frame at a time, a look at the link every 4 (a frame up to ~700); the products by the filters' coefficients
 * and the gains under 2^15 on the EMAC (mulqe, mul30e), the sine's and the wet's (up to 2^15 and past) as before */
static void process(const int32_t *in, int32_t *out, uint32_t n)
{
    uint32_t m0 = cf_emac_frac(), k = 0;
    while (n--) {
        int32_t c = in[1], y = 0;
        if (c > 128 || c < -128) {
            int32_t di = inc, fb = fbq, m = mixq, x = in[0] * 2, wet;
            if (c >= 1024 || c <= -1024) {                         /* a spiral pad: shift R / 128 Hz */
                di = c * 761 * (int32_t)dv;
                fb = 26870;                                        /* 0.82 */
                m = 27852;                                         /* 0.85 x 0.5 x 2 (OVERRIDE) */
            }
            wet = style == ST_OVR ? ovr(x, di, fb) : zap(x, di, fb);
            y = mulq(wet, m);
        }
        out[0] = out[1] = y;
        in += 2;
        out += 2;
        if ((++k & 3) == 0) io();
    }
    cf_emac_restore(m0);
}
