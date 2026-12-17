/* SPDX-License-Identifier: MIT */
#ifndef EMU_FW101_H
#define EMU_FW101_H
#include <stdint.h>
typedef struct {
    char magic[8];
    uint32_t version, build, sum32, length, image_n;
    int sum_ok;
} fw101_info_t;
int fw101_load(const char *path, fw101_info_t *inf);   /* the flash image into mem_flash */
int fw101_sections(int verbose);                        /* the flash loader's sections into RAM: how many */
int fw101_kboot(uint32_t lo, uint32_t hi, uint32_t *payload, uint32_t *words);
#endif
