/* PADLOOP host tests: the memory pool on malloc (16-aligned, as the unit's) */
#ifndef MEMPOOL_H
#define MEMPOOL_H
#include <stdint.h>
void *pool_alloc(uint32_t bytes);
void pool_free(void *p);
uint32_t pool_largest(void);
uint32_t pool_free_bytes(void);
#endif
