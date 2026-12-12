/* grain_cf.S and grain_emac.S (-DCHECK_EMAC, the EMAC model) against
 * their C model (core/engine.c grain_run_c), in qemu:
 * random runs of every kind (none / lp / hp, forward / reversed), the
 * outputs and the end state compared word for word.  ./grain_check.sh */
#include <stdint.h>
void bench_puts(const char *s);
void bench_putu(uint32_t v);
struct grun { const int16_t *c; int32_t *L, *R; uint32_t p; int32_t inc, gl, gr, dgl, dgr; uint32_t m; int32_t z, ta; };
void ef_grain_none(struct grun *r);
void ef_grain_lp(struct grun *r);
void ef_grain_hp(struct grun *r);
void ef_grain_none_e(struct grun *r), ef_grain_lp_e(struct grun *r), ef_grain_hp_e(struct grun *r);
static void model(struct grun *r, int tone)
{
    const int16_t *c = r->c;
    int32_t *L = r->L, *R = r->R, gl = r->gl, gr = r->gr, z = r->z;
    uint32_t p = r->p, m = r->m;
    do {
        uint32_t j = p >> 16;
        int32_t x = c[j] + ((((int32_t)c[j + 1u] - c[j]) * (int32_t)((p >> 8) & 255u)) >> 8);
        if (tone) { z += ((x - z) * r->ta) >> 14; x = tone == 1 ? z : x - z; }
        *L++ += (x * gl) >> 14; *R++ += (x * gr) >> 14;
        gl += r->dgl; gr += r->dgr; p += (uint32_t)r->inc;
    } while (--m);
    r->p = p; r->z = z;
}
static uint32_t s = 12345;
static uint32_t rnd(void) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
int main(void)
{
    static int16_t c[258];
    static int32_t L1[8], R1[8], L2[8], R2[8];
#ifdef CHECK_EMAC
    void (*f[3])(struct grun *) = { ef_grain_none_e, ef_grain_lp_e, ef_grain_hp_e };
    const char *nm = "grain_emac.S";
#else
    void (*f[3])(struct grun *) = { ef_grain_none, ef_grain_lp, ef_grain_hp };
    const char *nm = "grain_cf.S";
#endif
    uint32_t t, k, bad = 0;
    for (t = 0; t < 20000; t++) {
        struct grun a, b;
        int tone = (int)(rnd() % 3u), rev = (int)(rnd() & 1u);
        for (k = 0; k < 258; k++) c[k] = (int16_t)rnd();
        a.m = 1 + rnd() % 8u;
        a.inc = (int32_t)(rnd() % (8u << 16)) + 1;   /* STEP_MAX at 22.05 kHz: 8.0 */
        if (rev) { a.p = (a.m - 1u) * (uint32_t)a.inc + rnd() % ((256u << 16) - (a.m - 1u) * (uint32_t)a.inc); a.inc = -a.inc; }
        else a.p = rnd() % ((256u << 16) - (a.m - 1u) * (uint32_t)a.inc);
        a.gl = (int32_t)(rnd() % 31131u); a.gr = (int32_t)(rnd() % 31131u);
        /* the ramps go from one window point to the next (render_grains): both in 0 .. 31130 */
        a.dgl = ((int32_t)(rnd() % 31131u) - a.gl) / (int32_t)a.m; a.dgr = ((int32_t)(rnd() % 31131u) - a.gr) / (int32_t)a.m;
        a.z = (int32_t)(rnd() % 65536u) - 32768; a.ta = (int32_t)(rnd() % 16385u);
        for (k = 0; k < 8; k++) L1[k] = L2[k] = (int32_t)rnd() >> 12, R1[k] = R2[k] = (int32_t)rnd() >> 12;
        b = a;
        a.c = b.c = c; a.L = L1; a.R = R1; b.L = L2; b.R = R2;
        f[tone](&a);
        model(&b, tone);
        for (k = 0; k < 8; k++) if (L1[k] != L2[k] || R1[k] != R2[k]) bad++;
        if (a.p != b.p || a.z != b.z) bad++;
    }
#ifdef CHECK_EMAC
    { extern uint32_t emac_sim_unsupported; bad += emac_sim_unsupported; }
#endif
    bench_puts(nm);
    bench_puts(bad ? " DIFFERS: " : " = C model, 20000 runs\n");
    if (bad) { bench_putu(bad); bench_puts("\n"); }
    return bad != 0;
}
