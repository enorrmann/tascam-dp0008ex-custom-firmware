/* SPDX-License-Identifier: MIT
 * dsplib/cfint.h in qemu (cfv4e): the 64-bit products against plain 64-bit C (the m68k gcc's own, through
 * __muldi3: lib64 below), and the EMAC intrinsics (on tools/emacsim, the manual's EMAC) against their C models,
 * with cf_check as the unit runs it.  ./check.sh */
#include "cfint.h"
void bench_puts(const char *s);
extern unsigned emac_sim_unsupported;

/* the 64-bit product gcc calls (the distribution's libgcc is 68020 code): a slow, plain one, the reference */
uint64_t __muldi3(uint64_t a, uint64_t b);
__attribute__((optimize("O0"))) uint64_t __muldi3(uint64_t a, uint64_t b)   /* (O0: else gcc sees a product
                                                                                     * in the loop and calls itself) */
{
    uint64_t r = 0;
    while (b) {
        if (b & 1u)
            r += a;
        a <<= 1, b >>= 1;
    }
    return r;
}

static uint32_t st = 12345;
static uint32_t rnd(void) { st ^= st << 13; st ^= st >> 17; st ^= st << 5; return st; }
static void put_u(const char *pre, uint32_t v)
{
    char b[16];
    int i = 15;
    b[i] = 0;
    do b[--i] = (char)('0' + v % 10u), v /= 10u; while (v);
    bench_puts(pre);
    bench_puts(b + i);
}

int main(void)
{
    uint32_t t, bad = 0, n = 20000, e;
    for (t = 0; t < n; t++) {
        uint32_t a = rnd(), b = rnd(), s = rnd() % 64u, hi, lo;
        int32_t c = (int32_t)rnd(), d = (int32_t)rnd(), sh;
        uint64_t u;
        if (t & 1) a >>= rnd() % 32u;
        if (t & 2) b >>= rnd() % 32u;
        if (t & 4) c = (int32_t)a, d = (int32_t)b + (int32_t)(rnd() % 3u) - 1;
        u = (uint64_t)a * b;
        cf_umul64(a, b, &hi, &lo);
        bad += hi != (uint32_t)(u >> 32) || lo != (uint32_t)u;
        bad += cf_umulh(a, b) != (uint32_t)(u >> 32);
        bad += cf_smulh((int32_t)a, (int32_t)b) != (int32_t)(((int64_t)(int32_t)a * (int32_t)b) >> 32);
        bad += cf_umulsh(a, b, s) != (uint32_t)(u >> s);
        bad += cf_smulsh((int32_t)a, (int32_t)b, s) != (int32_t)(((int64_t)(int32_t)a * (int32_t)b) >> s);
        bad += cf_usmulsh(a, (int32_t)b, s) != (int32_t)(((int64_t)(uint64_t)a * (int32_t)b) >> s);
        {                                             /* cf_smulshz: towards zero, s 1..32 */
            int64_t p = (int64_t)(int32_t)a * (int32_t)b;
            unsigned sz = 1u + s % 32u;
            int32_t z = (int32_t)(p < 0 ? -((-p) >> sz) : p >> sz);
            bad += cf_smulshz((int32_t)a, (int32_t)b, sz) != z || cf_smulshz((int32_t)a, (int32_t)b, 16) !=
                   (int32_t)(p < 0 ? -((-p) >> 16) : p >> 16);
        }
        bad += cf_sge((int32_t)a, (int32_t)b, c, d) != ((int64_t)(int32_t)a * (int32_t)b >= (int64_t)c * d);
        {                                             /* cf_smac64, cf_add64, cf_sh64: a sum of 3 + a constant */
            int32_t h = 0, k = (int32_t)rnd() >> (rnd() % 32u);
            uint32_t l = 0, sv = 1u + rnd() % 31u;
            int64_t r = (int64_t)(int32_t)a * (int32_t)b + (int64_t)c * d + (int64_t)(int32_t)b * c + k;
            cf_smac64((int32_t)a, (int32_t)b, &h, &l);
            cf_smac64(c, d, &h, &l);
            cf_smac64((int32_t)b, c, &h, &l);
            cf_add64(k, &h, &l);
            bad += cf_sh64(h, l, sv) != (int32_t)(r >> sv);
        }
        {                                             /* cf_udiv64: (hi:lo) / d, hi < d */
            uint32_t d = b | 1u, hi = a % d, r, q, rq = 0, rr = hi, k;
            for (k = 0; k < 32u; k++) {               /* the reference: restoring division, bit by bit (the
                                                       * distribution's __udivdi3 is 68020 code) */
                uint32_t top = rr >> 31;
                rr = (rr << 1) | (((uint32_t)c >> (31u - k)) & 1u);
                rq <<= 1;
                if (top || rr >= d)
                    rr -= d, rq |= 1u;
            }
            q = cf_udiv64(hi, (uint32_t)c, d, &r);
            bad += q != rq || r != rr;
        }
        sh = (int32_t)(rnd() % 65537u) - 32768;
        bad += cf_mulq15((int32_t)a, sh) != (int32_t)(((int64_t)(int32_t)a * sh) >> 15);
    }
    put_u("cfint.h 64-bit products and sums, cf_smulshz, cf_udiv64, cf_mulq15 = 64-bit C, ", n);
    put_u(" runs: differ ", bad);
    bench_puts("\n");
    {                                                 /* cf_lines: 0..8 lines between 16-aligned buffers */
        static uint8_t src[160] __attribute__((aligned(16))), dst[160] __attribute__((aligned(16)));
        uint32_t k, nl, lb = 0;
        for (nl = 0; nl <= 8u; nl++) {
            for (k = 0; k < 160u; k++)
                src[k] = (uint8_t)rnd(), dst[k] = 0x5a;
            cf_lines(dst, src, nl);
            for (k = 0; k < 160u; k++)
                lb += dst[k] != (k < 16u * nl ? src[k] : 0x5a);
        }
        put_u("cfint.h cf_lines = byte copy: differ ", lb);
        bench_puts("\n");
        bad += lb;
    }
    {                                                 /* (k2.1) cf_pack_dac = the old pack: round, saturate, join */
        static const int32_t edge[] = { 0, 1, -1, 0x7f, 0x80, -0x80, -0x81, 0x7fff7f, 0x7fff80, 0x7fffff, 0x800000,
                                        -0x800000, -0x800001, -0x800080, -0x800081, 0x7fffff7f, -0x7fffffff - 1 };
        uint32_t k, pb = 0, ne = sizeof edge / sizeof edge[0];
        for (k = 0; k < 200000u + ne * ne; k++) {
            int32_t l, r, rl, rr;
            if (k < ne * ne) l = edge[k / ne], r = edge[k % ne];
            else l = (int32_t)rnd() >> (rnd() & 15), r = (int32_t)rnd() >> (rnd() & 15);
            rl = cf_sat16((int32_t)((uint32_t)l + 0x80u) >> 8);   /* (the old pack, its wrap at the top kept) */
            rr = cf_sat16((int32_t)((uint32_t)r + 0x80u) >> 8);
            pb += cf_pack_dac(l, r) != (((uint32_t)rl << 16) | ((uint32_t)rr & 0xffffu));
            pb += cf_pack16(rl, rl) != (((uint32_t)rl << 16) | ((uint32_t)rl & 0xffffu));   /* (one value twice) */
        }
        put_u("cfint.h cf_pack_dac = round, cf_sat16, join: differ ", pb);
        bench_puts("\n");
        bad += pb;
    }
    e = cf_check(20000);
    put_u("cfint.h EMAC (cf_q31, cf_q31p, cf_q31x2, cf_q15, cf_q30, cf_esmul64, cf_esmulsh, cf_esmulshz, cf_esmac64, cf_esdot2/3, cf_imac2x2, cf_imac2s, cf_imul2, cf_imulx2/3) = C models, cf_check(20000): differ ", e);
    put_u(", unsupported ", emac_sim_unsupported);
    bench_puts("\n");
    return bad || e || emac_sim_unsupported;
}
