/*
 * The SDK's LPC speech (src/lpc.c) in fixed point: the word format of
 * tools/lpcwords.py (a count byte, then per 20 ms frame a voiced bit + 7-bit
 * gain code and ten reflection coefficients when voiced, six when not), the
 * frame decoder and the lattice filter.  Coefficients Q30, levels Q30, the
 * lattice's signal Q26 (headroom for the synthesis filter's gain).
 */
#ifndef XLPC_H
#define XLPC_H

#include "xdsp.h"

#define XL_ORDER 10
#define XL_ORDER_UNVOICED 6

static inline int xl_frames(const uint8_t *word) { return word[0]; }
int32_t xl_coef(int8_t code);              /* coefficient code -> reflection coefficient, Q30 */
extern const int32_t *const xl_gain_tab;   /* gain code -> level, Q30 */
/* frame index of word: k (Q30), level (Q30), voiced; k kept where the frame has none */
void xl_frame(const uint8_t *word, int index, int32_t k[XL_ORDER], int32_t *level, int *voiced);

struct xl_lattice { int32_t b[XL_ORDER + 1], y1; };    /* Q26 */
int32_t xl_lattice_next(struct xl_lattice *f, const int32_t k[XL_ORDER], int32_t x);   /* Q26 */

/* the SDK's jt_lpc_t: a word spoken at a pitch, mouth size and speed */
struct xl_lpc {
    int32_t hz;                     /* Q16 */
    int32_t ratio, speed;           /* Q24: 0.66 giant .. 1.5 child; 1 as recorded, 2 half speed */
    volatile uint8_t active;
    const uint8_t *volatile pending;
    const uint8_t *p;
    volatile uint8_t cut;
    int frames, frames_left, ticks_left;
    uint8_t voiced, tail;
    int32_t k[XL_ORDER], dk[XL_ORDER], g, dg;          /* Q30 */
    struct xl_lattice lat;
    int32_t phase, inc, amp, carry;                    /* Q31, Q31, Q24, Q24 */
    int32_t cur, prev, acc, step;                      /* Q26, Q26, Q24, Q24 */
};
void xl_lpc_init(struct xl_lpc *l);
static inline void xl_lpc_say(struct xl_lpc *l, const uint8_t *word) { l->pending = word; }
static inline void xl_lpc_stop(struct xl_lpc *l) { l->cut = 1; }
static inline int xl_lpc_busy(const struct xl_lpc *l) { return l->active || l->pending; }
void xl_lpc_block(struct xl_lpc *l);
int32_t xl_lpc_next(struct xl_lpc *l);                 /* Q24, about -0.5..0.5 */

#endif
