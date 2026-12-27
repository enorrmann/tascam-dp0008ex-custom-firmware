/* SPDX-License-Identifier: MIT
 * The samplers' voice prefetch (k2.1: in the kernel; was the drum machine's app/ui/prefetch.c and a copy in PADLOOP):
 * DMA3 copies the frames the next voice will read from the SDRAM (no data cache: a load ~25 cycles) into SRAM1 (1)
 * while the CPU mixes the voice before it.  Memory-to-memory, started by software, long words, whole 16-byte lines
 * (the SDRAM's burst), BWC 1 (it yields to the core).  The drum machine measured -6.2 % render, the same output
 * (OPTIMIZATIONS.md 3b, 6c).  The engines take pf_start / pf_poll (or pf_wait) and the two buffers; their own boot
 * check (CHECK=1: the same voices with and without, the same output) stays in each app. */
#ifndef PREFETCH_H
#define PREFETCH_H
#include <stdint.h>

#define PF_BYTES 2032                     /* each of the two buffers (SRAM1's middle 4 KB: the DMA reaches SRAM1) */
#define PF_SLACK 32                       /* the start rounded down to a line, the end up */
#define PF_CAP   (PF_BYTES - PF_SLACK)    /* the most a copy may be asked */

extern int16_t pf_buf[2][PF_BYTES / 2];

/* begins the copy of bytes from src into dst (one of pf_buf): where src[0] lands there (dst + src's offset in its line) */
const void *pf_start(void *dst, const void *src, uint32_t bytes);
int  pf_poll(void);                       /* waits for the copy: 0, -1 never ended (stopped), -2 a bus error */
void pf_wait(void);                       /* pf_poll; a fault stops the app (panic: no fallback) */
/* (CHECK=1 builds) a copy of PF_CAP bytes from src + 1 (an odd 2-byte start; src in the SDRAM, PF_CAP + 4 bytes):
 * the words compared, the time to the log; 0, the words wrong, or pf_poll's error */
int  pf_check_copy(const int16_t *src);
#endif
