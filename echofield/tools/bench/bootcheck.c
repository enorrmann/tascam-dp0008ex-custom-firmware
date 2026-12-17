/* SPDX-License-Identifier: MIT
 * core/fxk_check.c (the unit's boot check of the fx / grain loops) under qemu: with the C models it must
 * pass every stage, and with a loop that is wrong anywhere it must fail that stage.  ./bootcheck.sh */
#include <stdint.h>
#include "fxk.h"
void bench_puts(const char *s);
void bench_putu(uint32_t v);

static int sab;                                   /* which fault: 0 none */
static void in_t(struct fxk *p)
{
    uint32_t w0 = p->tw;
    fxk_in_c(p);
    if (sab == 1) p->tb[((w0 >> 2) + 1024u) & 2047u] ^= 1;   /* a stray write, away from what in wrote */
    if (sab == 2) p->tb[(w0 >> 2) + 1] ^= 1;                 /* a wrong word where in wrote */
    if (sab == 3) p->L[p->m - 1] ^= 1;
}
static void tape_t(struct fxk *p) { fxk_tape_c(p); if (sab == 4) p->R[0] ^= 1; }
static void hiss_t(struct fxk *p) { fxk_hiss_c(p); if (sab == 5) p->hz[1] ^= 1; }
static void out_t(struct fxk *p) { fxk_out_c(p, 1); if (sab == 6) p->send[127] ^= 1; }
static void post_t(struct fxkp *p) { fxk_post_c(p); if (sab == 7) p->lr[0] ^= 1; }
static void g0(struct grun *r) { grain_run_c(r, 0); if (sab == 8) r->L[0] ^= 1; }
static void g1(struct grun *r) { grain_run_c(r, 1); if (sab == 8) r->L[0] ^= 1; }
static void g2(struct grun *r) { grain_run_c(r, 2); if (sab == 8) r->L[0] ^= 1; }

int main(void)
{
    static const struct fxk_fns f = { in_t, tape_t, hiss_t, out_t, post_t, { g0, g1, g2 } };
    static const int stage[9] = { -1, 0, 0, 0, 1, 2, 3, 4, 5 };
    static const char *const what[9] = { "C models", "in: stray tape write", "in: tape word", "in: output", "tape",
                                         "hiss: state", "out: send", "post", "grain" };
    int fail = 0;
    for (sab = 0; sab < 9; sab++) {
        uint32_t bad[6], k, ok;
        fxk_check(&f, 300, bad);
        ok = 1;
        for (k = 0; k < 6; k++)
            if ((int)k == stage[sab] ? bad[k] == 0 : bad[k] != 0) ok = 0;
        bench_puts(what[sab]); bench_puts(":");
        for (k = 0; k < 6; k++) { bench_puts(" "); bench_putu(bad[k]); }
        bench_puts(ok ? "  ok\n" : "  WRONG\n");
        fail |= !ok;
    }
    return fail;
}
