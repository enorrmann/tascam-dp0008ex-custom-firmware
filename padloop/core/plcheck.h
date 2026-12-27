/* PADLOOP: the EMAC loops against their C models (plcheck.c): the voices (reverse too), the import's dot product */
#ifndef PLCHECK_H
#define PLCHECK_H
#include <stdint.h>
#include "mixspan.h"

uint32_t pl_span_check(mix_span_fn mono, mix_span_fn stereo, uint32_t cases, uint32_t seed);   /* mismatches */
uint32_t pl_rsdot_check(uint32_t cases, uint32_t seed);   /* the import's dot product (rsdot.h): mismatches */

#endif
