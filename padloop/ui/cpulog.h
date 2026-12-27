/* PADLOOP: the CPU log (ui/cpulog.c; on with `make image LOG=1`, else empty) */
#ifndef CPULOG_H
#define CPULOG_H
#include <stdint.h>
#include "pl.h"

struct cpulog_app {
    uint32_t app_us;                     /* render + post, running total (us) */
    uint32_t ld_mean, ld_worst;          /* the guard's figures, % */
    uint8_t voices, max_voices, shed, in_on;
    uint32_t pool_free;
};
void cpulog_init(void);                  /* before audio_start: calibrates the free-time counter */
void cpulog_context(const char *c);      /* what plays, one line: logged when it changes */
void cpulog_event(const char *c);        /* one line now (a take, a load, an error) */
void cpulog_poll(const struct cpulog_app *s);   /* UI loop: a line a second, to the card every 10 s */
void cpulog_flush(void);                 /* the rest to the card (power off) */

#endif
