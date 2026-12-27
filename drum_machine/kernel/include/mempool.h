/*
 * Sample memory pool: the SDRAM the kernel does not use for itself
 * (0x00010000-0x005F0000, ~5.9 MB: the stock firmware's code and buffers,
 * which are dead once the kernel runs), and (2.1) the SDRAM above the
 * kernel's image, .bss and reset stack (_end) up to the boot words at
 * 0x007FFFF0 (cpu.c): ~650 KB in PADLOOP, ~245 KB in the drum machine, unused
 * before.  One list over both: a permanent used block at the first region's
 * end spans the kernel up to _end.
 *
 * First-fit allocator with boundary headers and coalescing.  Allocation and
 * freeing are for the UI / loader tasks only (never from the audio path);
 * the audio path only reads the memory it was handed.
 */
#ifndef MEMPOOL_H
#define MEMPOOL_H

#include <stdint.h>
#include <stddef.h>

#define POOL_BASE   0x00010000UL
#define POOL_END    0x005F0000UL           /* the first region's end */
#define POOL_TOP    0x007FFFF0UL           /* (2.1) the second's: [_end, POOL_TOP) */

void     pool_init(void);
void    *pool_alloc(uint32_t bytes);           /* 16-byte aligned, NULL if full */
void     pool_free(void *p);
uint32_t pool_free_bytes(void);                /* total free */
uint32_t pool_largest(void);                   /* largest free block */
uint32_t pool_size(void);

#endif
