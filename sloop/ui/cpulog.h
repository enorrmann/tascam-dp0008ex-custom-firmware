/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: the CPU log (ui/cpulog.c; on with `make image LOG=1`, else empty) */
#ifndef CPULOG_H
#define CPULOG_H
#include <stdint.h>
void cpulog_init(void);                              /* before audio_start: calibrates the free-time counter */
void cpulog_ui(uint32_t us);                         /* time spent redrawing */
void cpulog_poll(uint32_t app_us, const char *page); /* UI loop: a line a second, to the card every 10 s */
void cpulog_guard(uint32_t worst_pct, uint32_t cap);   /* the CPU guard: the worst block (%), the voices' cycles */
void cpulog_flush(void);                             /* what is pending, to the card */
void cpulog_ctl(int ctl, int v, int id);             /* control ctl at v set parameter id (or -1: a level / master) */
#endif
