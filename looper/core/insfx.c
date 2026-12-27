/* SPDX-License-Identifier: MIT
 * LOOPER: the tracks' inserts: PADLOOP's effects on the ColdFire (../padloop/core/mfxcf.c, the SP-404MKII's list), one a
 * track (-DMFX_INST=8), with this engine's places in memory: their state and the sine table in SRAM1's top, their code in
 * the SDRAM through the I-cache (as in PADLOOP: a loop goes over the whole block).  engine.c runs them (ins_out). */
#include "lpsec.h"
#define PLSEC_H
#define PL_COOL LP_COOL
#define PL_FAST LP_FAST
#define PL_S1   LP_S1X
#define PL_S1H  LP_S1X
#include "../../padloop/core/mfxcf.c"
