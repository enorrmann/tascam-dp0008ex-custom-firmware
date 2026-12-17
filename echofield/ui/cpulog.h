/* SPDX-License-Identifier: MIT
 * ECHOFIELD on the DP-008EX: the CPU and effects log (ui/cpulog.c; on with `make image LOG=1`, else empty) */
#ifndef CPULOG_H
#define CPULOG_H
#include <stdint.h>
#include "ef.h"

struct cpulog_app {
    uint32_t app_us;                     /* render + post, running total (us) */
    uint32_t ld_mean, ld_worst;          /* the guard's figures, % */
    uint8_t grains, max_grains, shed, in_on;
    int16_t fxp[FXP_N];                  /* the DSP effect's values as sent */
    ef_in_stats_t inx;                   /* the input into the chain (ef_in_mix) */
};
void cpulog_init(void);                  /* before audio_start: calibrates the free-time counter */
void cpulog_context(const char *c);      /* what plays, one line: logged when it changes */
void cpulog_poll(const struct cpulog_app *s);   /* UI loop: a line a second, to the card every 10 s */
void cpulog_flush(void);                 /* the rest to the card (power off) */

#endif
