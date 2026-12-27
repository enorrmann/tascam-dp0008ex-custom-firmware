/* PADLOOP: where the engine's code and data go (OPTIMIZATIONS.md 2: hot code and data in SRAM; the PC: plain). */
#ifndef PLSEC_H
#define PLSEC_H

#if defined(__mcoldfire__)
#ifndef KSEC                          /* (k2.1) a section per object: --gc-sections drops the unused (board.h) */
#define KSEC_S2(x) #x
#define KSEC_S(x)  KSEC_S2(x)
#define KSEC(s)    s ".c" KSEC_S(__COUNTER__)
#endif
#define PL_HOT   __attribute__((section(".sram.text"), noinline, optimize("O2")))
#define PL_HOT1  __attribute__((section(".sram1.text"), noinline, optimize("O2")))
/* the SDRAM, through the I-cache (34.5 cycles a line missed, PORTING.md 18-19): what runs at an event (a command, a
 * step's motion), and the effects, whose loops go over a whole block */
#define PL_COOL  __attribute__((noinline, optimize("O2")))
#define PL_FAST  __attribute__((section(KSEC(".sram.data")), aligned(4)))
#define PL_S1    __attribute__((section(KSEC(".sram1.bss")), aligned(16)))      /* NOLOAD: pl_init clears */
#define PL_S1H   __attribute__((section(KSEC(".sram1hi.bss")), aligned(16)))
#else
#define PL_HOT   __attribute__((noinline))
#define PL_HOT1  __attribute__((noinline))
#define PL_COOL  __attribute__((noinline))
#define PL_FAST
#define PL_S1    __attribute__((aligned(16)))
#define PL_S1H   __attribute__((aligned(16)))
#endif
#define INL static inline __attribute__((always_inline))

#endif
