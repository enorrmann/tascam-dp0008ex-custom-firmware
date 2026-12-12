/* The SDK's LPC speech in fixed point: see xlpc.h.  Follows src/lpc.c. */
#include "xlpc.h"
#include "xlpc_tab.h"

const int32_t *const xl_gain_tab = XL_GAIN;

int32_t xl_coef(int8_t c) { return c < 0 ? -XL_SIN[-c > 127 ? 127 : -c] : XL_SIN[c]; }

void xl_frame(const uint8_t *word, int index, int32_t k[XL_ORDER], int32_t *level, int *voiced)
{
    const uint8_t *p = word + 1;
    uint8_t head;
    int i, n;
    if (index >= word[0]) index = word[0] - 1;
    if (index < 0) index = 0;
    for (i = 0; i < index; i++) {
        head = *p++;
        if (head & 0x7F) p += head & 0x80 ? XL_ORDER : XL_ORDER_UNVOICED;
    }
    head = *p++;
    *voiced = (head & 0x80) != 0;
    *level = 0;
    if (!(head & 0x7F)) return;
    *level = XL_GAIN[head & 0x7F];
    n = *voiced ? XL_ORDER : XL_ORDER_UNVOICED;
    for (i = 0; i < XL_ORDER; i++) k[i] = xl_coef(i < n ? (int8_t)p[i] : 0);
}

int32_t xl_lattice_next(struct xl_lattice *f, const int32_t k[XL_ORDER], int32_t x)
{
    int i;
    for (i = XL_ORDER - 1; i >= 0; i--) {
        x -= m31(k[i], f->b[i]) * 2;
        f->b[i + 1] = f->b[i] + m31(k[i], x) * 2;
    }
    f->b[0] = x;
    f->y1 = x + m31(f->y1, C31(0.9));
    return f->y1;
}

/* ---- the speaker ---- */
void xl_lpc_init(struct xl_lpc *l)
{
    if (l->hz <= 0) l->hz = 110 << 16;
    if (l->ratio <= 0) l->ratio = X1;
    if (l->speed <= 0) l->speed = X1;
    xl_lpc_block(l);
}

static void next_frame(struct xl_lpc *l)
{
    int32_t tk[XL_ORDER], tg = 0, per;
    int v = l->voiced, i;
    if (l->pending) {
        l->p = l->pending + 1;
        l->frames = l->frames_left = l->pending[0];
        l->pending = 0;
        l->active = 1;
        l->tail = 0;
        l->cut = 0;
    }
    if (l->cut) { l->frames_left = 0; l->cut = 0; }
    l->ticks_left = ((mx(l->speed, l->ratio) >> 8) * 160) >> 16;           /* FRAME x speed x ratio */
    if (l->ticks_left < 16) l->ticks_left = 16;
    for (i = 0; i < XL_ORDER; i++) tk[i] = l->k[i];
    if (!l->active) {
        l->g = l->dg = 0;
        for (i = 0; i < XL_ORDER; i++) l->dk[i] = 0;
        return;
    }
    if (l->frames_left == 0) {
        if (l->tail) { l->active = 0; l->g = l->dg = 0; return; }
        l->tail = 1;
    } else {
        uint8_t head = *l->p++;
        int gain = head & 0x7F;
        v = (head & 0x80) != 0;
        l->frames_left--;
        if (gain) {
            int n = v ? XL_ORDER : XL_ORDER_UNVOICED;
            for (i = 0; i < XL_ORDER; i++) tk[i] = xl_coef(i < n ? (int8_t)*l->p++ : 0);
            tg = XL_GAIN[gain];
        }
    }
    if (v != l->voiced || l->g < 107)                  /* 1e-7: no gliding between a hiss and a vowel */
        for (i = 0; i < XL_ORDER; i++) l->k[i] = tk[i];
    l->voiced = (uint8_t)v;
    per = xd_div(1, l->ticks_left, 30);                /* Q30 */
    for (i = 0; i < XL_ORDER; i++) l->dk[i] = m31((tk[i] >> 1) - (l->k[i] >> 1), per) * 4;   /* halves: the difference fits */
    l->dg = m31(tg - l->g, per) * 2;
}

static int32_t tick(struct xl_lpc *l)
{
    int32_t e, s;
    int i;
    if (--l->ticks_left <= 0) next_frame(l);
    l->g += l->dg;
    for (i = 0; i < XL_ORDER; i++) l->k[i] += l->dk[i];
    e = l->carry;
    l->carry = 0;
    if (l->voiced) {
        uint32_t ph = (uint32_t)l->phase + (uint32_t)l->inc;
        l->phase = (int32_t)(ph & 0x7fffffffu);
        if (ph & 0x80000000u) {                        /* past 1: a glottal pulse between two samples */
            int32_t late;
            late = xd_div(l->phase, l->inc, 24);
            e += mx(l->amp, late);
            l->carry = l->amp - mx(l->amp, late);
        }
    } else e += mx(XF(1.732), xd_rand());
    s = m31(e, l->g) * 8;                              /* Q24 x Q30 -> Q26 */
    return xl_lattice_next(&l->lat, l->k, s);
}

void xl_lpc_block(struct xl_lpc *l)
{
    l->step = l->ratio / 4;                            /* ratio x 8000 / 32000 */
    l->inc = xd_div(l->hz, mx(8000 << 16, l->ratio), 31);   /* hz / (8000 ratio) */
    if (l->inc > C31(0.45)) l->inc = C31(0.45);
    if (l->inc < C31(0.002)) l->inc = C31(0.002);
    l->amp = xd_sqrtq(xd_div(1 << 20, l->inc >> 11, 20), 20) << 4;   /* sqrt(1 / inc), Q24 */
}

int32_t xl_lpc_next(struct xl_lpc *l)
{
    l->acc += l->step;
    if (l->acc >= X1) {
        l->acc -= X1;
        l->prev = l->cur;
        l->cur = tick(l);
    }
    return (l->prev + mx(l->cur - l->prev, l->acc)) >> 2;
}
