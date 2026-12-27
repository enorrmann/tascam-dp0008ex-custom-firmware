/* SPDX-License-Identifier: MIT
 * LOOPER: where the engine's code and data go (OPTIMIZATIONS.md 2: hot code and data in SRAM; the PC: plain). */
#ifndef LPSEC_H
#define LPSEC_H

#if defined(__mcoldfire__)
#ifndef KSEC                          /* a section per object: --gc-sections drops the unused (board.h) */
#define KSEC_S2(x) #x
#define KSEC_S(x)  KSEC_S2(x)
#define KSEC(s)    s ".c" KSEC_S(__COUNTER__)
#endif
#define LP_HOT   __attribute__((section(".sram.text"), noinline, optimize("O2")))
#define LP_COOL  __attribute__((noinline, optimize("O2")))                 /* at an event only: the SDRAM, I-cache */
#define LP_HOT1  __attribute__((section(".sram1.text"), noinline, optimize("O2")))     /* SRAM1's top: as fast, SRAM0 is short */
#define LP_FAST  __attribute__((section(KSEC(".sram.data")), aligned(4)))
#define LP_S1X   __attribute__((section(KSEC(".sram1.data")), aligned(16)))            /* SRAM1's top, loaded (zeros) */
#define LP_S1    __attribute__((section(KSEC(".sram1.bss")), aligned(16)))   /* NOLOAD: lp_init clears */
#define LP_S1H   __attribute__((section(KSEC(".sram1hi.bss")), aligned(16)))
#else
#define LP_HOT   __attribute__((noinline))
#define LP_HOT1  __attribute__((noinline))
#define LP_S1X   __attribute__((aligned(16)))
#define LP_COOL  __attribute__((noinline))
#define LP_FAST
#define LP_S1    __attribute__((aligned(16)))
#define LP_S1H   __attribute__((aligned(16)))
#endif
#define INL static inline __attribute__((always_inline))

#endif
