/* SPDX-License-Identifier: GPL-3.0-only
 * One core on the DP-008EX: fx.c renders every unit itself (cpu1_on() = 0). */
static int cpu1_run(cpu1_job_t fn, uint32_t arg) { (void)fn; (void)arg; return 0; }
static int cpu1_wait(void) { return 0; }
static int cpu1_on(void) { return 0; }
static uint32_t cpu1_ticks(void) { return 0; }
