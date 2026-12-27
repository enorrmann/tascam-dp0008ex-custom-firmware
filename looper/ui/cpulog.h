/* SPDX-License-Identifier: MIT
 * LOOPER: the CPU log (LOG=1 builds): /CPU.LOG in the card's root, a line a second (cpulog.c). */
#ifndef CPULOG_H
#define CPULOG_H
#include <stdint.h>

void cpulog_init(void);                  /* before audio_start: calibrates the free-time counter */
void cpulog_context(const char *c);      /* what plays, one line: logged when it changes */
void cpulog_event(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   /* one line now (a key, a take, an error) */
void cpulog_poll(uint32_t app_us, uint32_t mean, uint32_t worst);   /* UI loop: a line a second, to the card every 10 s */
void cpulog_flush(void);                 /* the rest to the card (power off) */

/* (LOG=1) the first 30 s of each power-on, on the card's root: SND01.WAV, SND02.WAV ... (spy.c) */
void spy_start(void);                    /* before the input starts */
void spy_poll(void);                     /* UI loop: what came in, to the card */
void spy_stop(void);                     /* the file's end */
#endif
