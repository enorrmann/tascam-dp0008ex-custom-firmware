/* SPDX-License-Identifier: MIT
 * usbprobe: the emulator's calibration (bench.c). sdram: a buffer of at least 256 KB in SDRAM. */
#ifndef BENCH_H
#define BENCH_H
#include <stdint.h>
typedef void (*bench_out_fn)(const char *line);
void bench_run(void *sdram, uint32_t boot_ms, bench_out_fn out);
#endif
