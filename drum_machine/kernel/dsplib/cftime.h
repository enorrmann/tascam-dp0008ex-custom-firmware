/* cftime.h: what instructions cost on this chip, measured at boot (kernel 1.56).
 *
 * qemu counts instructions, not cycles: a MAC, a MOVCLR right behind it, a muls.l, a divu.l, an SDRAM load all
 * count 1 there.  This probe times each one on the chip with the profiling clock (kernel.h prof_t, TIMER0 at
 * the bus / 8: 16 core cycles a tick) and gives tenths of a core cycle per operation, for a boot log line:
 *
 *   uint16_t c[CF_T_N];
 *   cf_time_probe(c, sram_word, sdram_word);   names: CF_T_NAMES
 *
 *   add    addq.l: the baseline (1 cycle)
 *   mac    mac.l back to back on one accumulator: the issue rate
 *   mrd    mac.l then movclr.l of that accumulator: a product used at once (cf_q31)
 *   m2rd   two mac.l on ACC0 / ACC2, then both movclr.l (cf_q31p): per pair
 *   mul    muls.l 32 x 32 -> 32
 *   div    divu.l 32 / 32
 *   srd    move.l from SRAM
 *   drd    move.l from SDRAM (no data cache)
 *
 * Each runs 1024 times unrolled 32, three tries, the fastest kept (an interrupt only adds); the loop's own
 * subq / bne is 1 / 32 of the figure.  Call it in fractional or integer mode: the timing is the same.  The EMAC
 * state it leaves: ACC0 and ACC2 cleared.  Not for the host or the bench: the chip only (CF_EMAC). */
#ifndef CFTIME_H
#define CFTIME_H
#include <stdint.h>
#include "cfint.h"
#include "kernel.h"

enum { CF_T_ADD, CF_T_MAC, CF_T_MRD, CF_T_M2RD, CF_T_MUL, CF_T_DIV, CF_T_SRD, CF_T_DRD, CF_T_N };
#define CF_T_NAMES "add", "mac", "mrd", "m2rd", "mul", "div", "srd", "drd"

#if CF_EMAC
#define CF_T_LOOP(body, ...)                                                                                      \
    __asm__ volatile(CF_EMAC_INC "moveq #32,%%d0\n1:\n\t.rept 32\n\t" body "\n\t.endr\n\tsubq.l #1,%%d0\n\tbne.w 1b" \
                     : : __VA_ARGS__ : "d0", "d3", "d4", "cc", "memory")

static inline uint32_t cf_time_one(unsigned k, const volatile uint32_t *sr, const volatile uint32_t *dr)
{
    uint32_t a = 3, b = 0x7FFF;
    switch (k) {
    case CF_T_ADD: CF_T_LOOP("addq.l #1,%%d3", "d"(a)); break;
    case CF_T_MAC: CF_T_LOOP("EM_MAC %0, %1, 0", "d"(a), "d"(b)); break;
    case CF_T_MRD: CF_T_LOOP("EM_MAC %0, %1, 0\n\tEM_MOVCLR 0, %%d3", "d"(a), "d"(b)); break;
    case CF_T_M2RD:
        CF_T_LOOP("EM_MAC %0, %1, 0\n\tEM_MAC %0, %1, 2\n\tEM_MOVCLR 0, %%d3\n\tEM_MOVCLR 2, %%d4", "d"(a), "d"(b));
        break;
    case CF_T_MUL: CF_T_LOOP("move.l %1,%%d3\n\tmuls.l %0,%%d3", "d"(a), "d"(b)); break;
    case CF_T_DIV: CF_T_LOOP("move.l %1,%%d3\n\tdivu.l %0,%%d3", "d"(a), "d"(b)); break;
    case CF_T_SRD: CF_T_LOOP("move.l (%0),%%d3", "a"(sr)); break;
    case CF_T_DRD: CF_T_LOOP("move.l (%0),%%d3", "a"(dr)); break;
    }
    return 0;
}

static inline void cf_time_probe(uint16_t *c, const volatile uint32_t *sram, const volatile uint32_t *sdram)
{
    unsigned k, t;
    for (k = 0; k < CF_T_N; k++) {
        uint32_t best = 0xFFFFu;
        for (t = 0; t < 3; t++) {
            uint16_t t0 = prof_t(), d;
            cf_time_one(k, sram, sdram);
            d = (uint16_t)(prof_t() - t0);
            if (d < best)
                best = d;
        }
        /* ticks x 16 cycles / 1024 ops, x 10; MUL and DIV carry a move.l (1 cycle) each: taken off */
        best = (best * 160u + 512u) >> 10;
        if (k == CF_T_MUL || k == CF_T_DIV)
            best = best > 10u ? best - 10u : 0u;
        c[k] = (uint16_t)best;
    }
}
#undef CF_T_LOOP
#endif
#endif
