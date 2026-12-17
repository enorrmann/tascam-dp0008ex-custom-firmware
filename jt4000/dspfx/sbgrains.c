/*
 * DSP effect module "sbgrains": SOUNDBOX's effects (eng/soundbox.c fx()):
 * "revdly" (rev_core.h, dly_core.h: its reverb and delay, the same
 * parameters, one send each) and the SDK's grain cloud (jt_grains, as
 * eng/xdsp.c xd_grains_next runs it) on the link's third send (FXH_MUX,
 * kernel 1.58: the engine's output x Grain mix, eng/xhost.c xh_fx_aux).
 * The grains ran on the main CPU before (PORTING.md rule 26: send effects
 * on the DSP).
 *
 * The cloud is SOUNDBOX's: four grains of 0.12 s, an octave up (they read
 * the tape backwards at one sample a sample: pitch 2), spread 1500 SDK
 * samples (16 kHz: 93.75 ms), a new one every len / 3 x (1 + 0.4 rand).
 * The arithmetic is the SDK's Q24 (m31 on the EMAC: cf_q31 = its floor),
 * at this rate: at 16 kHz it is xd_grains_next word for word
 * (host/test_sbgrains.c).  Output: the reverb + delay + the grains x 0.6.
 */
#define FX_COLD __attribute__((optimize("Os")))   /* the cores' cold code (fxlib.h): the slot is full */
#include "rev_core.h"
#include "dly_core.h"
#include "cfint.h"

enum { P_ROUTE, P_RV0, P_DL0 = P_RV0 + RV_NP, NP = P_DL0 + DL_NP };

static int init(const struct fx_host *h);
static void set_param(uint32_t id, int32_t v);
static void process(const int32_t *in, int32_t *out, uint32_t n);
extern char _image_end[], _bss_end[];
static const char routes[] = "parallel|serial";

__attribute__((section(".fxhdr"), used))
const struct fx_module fx_module = {
    FX_MAGIC, FX_API, "sbgrains", FX_ADDR(_image_end), FX_ADDR(_bss_end), NP,
    FXH_SEND_A | FXH_SEND_B | FXH_BLOCK | FXH_MUX, 2,
    {
        { "Route", 0, 1, 0, FXU_LIST, 0, routes },
        RV_PARAMS("R.Type", "R.Size", "R.Damp", "R.Width", "R.PreDly", "R.Level", "R.LPF",
                  "R.Shimr", "R.Gate", "R.Mod"),
        DL_PARAMS("D.Type", "D.Time", "D.Fback", "D.Damp", "D.Wow", "D.Level", "D.Pitch", "D.Bits",
                  "D.Decim", "D.Sync", "D.Scale", "D.Tilt", "D.Freeze", "D.Duck", "D.Chorus"),
    },
    init, set_param, process,
};

/* ---- the grains: the SDK's Q24 */
#define X1 (1 << 24)
#define XF(f) ((int32_t)((f) * 16777216.0 + 0.5))
#define NG 4
#define TL 5120u                     /* the tape: 2 + len + spread + 2 at 22.05 kHz is 4717 */
static inline int32_t m31(int32_t a, int32_t b) { return cf_q31(a, b); }
static inline int32_t mx(int32_t a, int32_t b) { return (b < X1 && b > -X1) ? cf_q31(a, b * 128) : cf_q31(a, b) * 128; }
static inline int32_t xabs(int32_t x) { return x < 0 ? -x : x; }
static inline int32_t xsin(uint32_t ph)              /* xd_sin */
{
    int32_t x = (int32_t)(ph ^ 0x80000000u) >> 7, ax = xabs(x), y = mx(x, X1 - ax) * 4, ay = xabs(y);
    y = mx(mx(y, ay) - y, XF(0.225)) + y;
    return -y;
}
static uint32_t seed;
static inline int32_t xrand(void) { return (int32_t)rnd32(&seed) >> 7; }   /* xd_rand */

static int16_t *tape;
static uint32_t tw;
static struct { int32_t delay, age, len; uint32_t ph, inc; } g[NG];
static int32_t glen, glen3, gspread, gwait, ginc;   /* len = max(size, 32), len / 3: no divide here */
static void (*io)(void);                  /* the host's (copied: the host struct is init's argument only) */
static const int32_t *aux;

/* 2^47 / d: the grains' phase step (shift-subtract, at init) */
FX_COLD static uint32_t div47(uint32_t d)
{
    uint32_t q = 0, r = 0;
    int i;
    for (i = 47; i >= 0; i--) {
        r = (r << 1) | (i == 47);
        if (r >= d) { r -= d; if (i < 32) q |= 1u << i; }
    }
    return q;
}

static inline int32_t tape_read(int32_t delay)       /* xd_tape_read: samples back, Q16 */
{
    int32_t max = (int32_t)(TL - 2) << 16, a, b, i;
    uint32_t whole, frac;
    if (delay < 65536) delay = 65536;
    if (delay > max) delay = max;
    whole = (uint32_t)delay >> 16;
    frac = (uint32_t)delay & 0xffff;
    i = (int32_t)tw - (int32_t)whole;
    if (i < 0) i += TL;
    a = tape[i];
    b = tape[i ? i - 1 : (int32_t)TL - 1];
    return a * 512 + (((b - a) * (int32_t)(frac >> 1)) >> 6);
}

__attribute__((noinline)) static int32_t grains_next(void)   /* xd_grains_next, pitch 2 */
{
    int32_t out = 0;
    int i;
    gwait -= 65536;
    if (gwait <= 0) {
        int32_t len = glen;
        int32_t drift = m31(65536 - (2 << 16), len) * 32768;
        int32_t room = (int32_t)(TL - 1 - 4) * 65536 - xabs(drift);
        int32_t start = 2 * 65536 + (drift < 0 ? -drift : 0);
        int32_t jitter = mx(gspread, X1 / 2 + xrand() / 2);
        if (jitter > room) jitter = room > 0 ? room : 0;
        gwait = mx(glen3, X1 + mx(xrand(), XF(0.4)));
        for (i = 0; i < NG; i++) {
            if (g[i].len > 0) continue;
            g[i].len = len;
            g[i].age = 0;
            g[i].delay = start + jitter;
            g[i].ph = 0;
            g[i].inc = (uint32_t)ginc;
            break;
        }
    }
    for (i = 0; i < NG; i++) {
        int32_t s;
        if (g[i].len <= 0) continue;
        s = xsin(g[i].ph);
        g[i].ph += g[i].inc;
        out += mx(mx(s, s), tape_read(g[i].delay));
        g[i].delay -= 65536;
        g[i].age += 65536;
        if (g[i].age >= g[i].len) g[i].len = 0;
    }
    return mx(out, XF(0.6));
}

/* ---- the module */
static int32_t serial;
static int32_t *dwk;                       /* host->work after the reverb's: the delay's block out */

FX_COLD static int init(const struct fx_host *h)
{
    uint32_t i, fs = h->fs;
    io = h->io;
    aux = h->aux;
    serial = 0;
    dwk = h->work + 3 * FX_BLOCK;
    seed = 0x1234ABCDu;
    tw = 0;
    gwait = 0;
    for (i = 0; i < NG; i++) g[i].len = 0;
    glen = (int32_t)(fs * 7864u + udiv(fs * 8u, 25u));   /* size 0.12 s, Q16 (7864.32 = 0.12 x 65536) */
    if (glen < (32 << 16)) glen = 32 << 16;
    glen3 = (int32_t)udiv((uint32_t)glen, NG - 1);
    gspread = (int32_t)(fs * 6144u);                     /* 1500 / 16000 s, Q16 */
    ginc = (int32_t)div47((uint32_t)glen);
    if (rv_init(h, fx_module.p + P_RV0)) return -1;      /* small lines: pool B first */
    tape = (int16_t *)h->alloc(TL * 2);
    if (!tape) return -1;
    for (i = 0; i < TL; i++) tape[i] = 0;
    return dl_init(h, fx_module.p + P_DL0);              /* the rest, one block */
}

static void set_param(uint32_t id, int32_t v)
{
    if (id == P_ROUTE) serial = v;
    else if (id < P_DL0) rv_set(id - P_RV0, v);
    else dl_set(id - P_DL0, v);
}

static void process(const int32_t *in, int32_t *out, uint32_t n)   /* by blocks: the delay, the reverb, the grains */
{
    uint32_t k, m;
    for (k = 0; k < n; k++) {               /* the delay takes the R send (mono), the reverb the L */
        rv_x[k] = in[2 * k];
        dwk[2 * k] = dwk[2 * k + 1] = in[2 * k + 1];
    }
    dl_block(dwk, dwk, n);
    if (serial)
        for (k = 0; k < n; k++) rv_x[k] += (dwk[2 * k] + dwk[2 * k + 1]) >> 1;
    rv_block(out, n);
    m = cf_emac_frac();
    for (k = 0; k < n; k++) {
        int32_t x = aux[k], gr;
        tape[tw] = (int16_t)(x > 32767 ? 32767 : x < -32767 ? -32767 : x);   /* (the tape's write: xd_i16) */
        if (++tw >= TL) tw = 0;
        gr = m31(grains_next(), 32767 << 7);             /* Q24 -> 16 bits, as xd_i16 */
        out[2 * k] += dwk[2 * k] + gr;
        out[2 * k + 1] += dwk[2 * k + 1] + gr;
        if ((k & 3) == 3) io();             /* (a grain frame ~550 cycles) */
    }
    cf_emac_restore(m);
}
