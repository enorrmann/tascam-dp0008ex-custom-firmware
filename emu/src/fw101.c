/* SPDX-License-Identifier: MIT
 * emu: the .101 update file (FIRMWARE_FORMAT.md): the 32-byte header, the byte substitution, sum32; the flash image
 * at 0xFFE00000; the flash loader's section table (raw copies and Okumura LZSS) done as the loader does it; and the
 * kboot payload (drum_machine/kernel/kboot: our kernel inside the stock app's extension). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cf.h"
#include "fw101.h"
#include "unscramble.h"

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static uint8_t *img;
static uint32_t img_n;

int fw101_load(const char *path, fw101_info_t *inf)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b;
    long n;
    uint32_t i, sum = 0;
    if (!f) { perror(path); return -1; }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = malloc((size_t)n);
    if (n < 64 || fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return -1; }
    fclose(f);
    memset(inf, 0, sizeof *inf);
    memcpy(inf->magic, b, 8);
    inf->version = (uint32_t)b[8] << 8 | b[9];
    inf->build = (uint32_t)b[10] << 8 | b[11];
    inf->sum32 = be32(b + 16);
    inf->length = be32(b + 20);
    img_n = (uint32_t)n - 32u;
    img = malloc(img_n);
    for (i = 0; i < img_n; i++) img[i] = UNSCRAMBLE[b[32 + i]];
    free(b);
    for (i = 0; i + 4 < img_n; i++) sum += img[i];
    inf->sum_ok = sum == inf->sum32 && be32(img + img_n - 4) == inf->sum32 && inf->length == (uint32_t)n;
    if (img_n > FLASH_SIZE) { fprintf(stderr, "%s: image larger than the flash\n", path); return -1; }
    memset(mem_flash, 0xFF, FLASH_SIZE);
    memcpy(mem_flash, img, img_n);
    inf->image_n = img_n;
    return 0;
}

/* Okumura LZSS (FIRMWARE_FORMAT.md §4): N 4096, r 0xFEE, flags LSB first, 1 = literal */
static uint32_t lzss(const uint8_t *s, uint32_t size, uint32_t dst, uint32_t *consumed)
{
    uint32_t p = 0, r = 0xFEE, flags = 0, out = 0;
    while (p < size) {
        flags >>= 1;
        if (!(flags & 0x100)) flags = s[p++] | 0xFF00u;
        if (p >= size) break;
        if (!(flags & 1)) {
            uint32_t b0 = s[p], b1 = s[p + 1], pos, len, dist, k;
            p += 2;
            pos = b0 | ((b1 & 0xF0u) << 4);
            len = (b1 & 0x0Fu) + 3;
            dist = r > pos ? r - pos : r - pos + 4096u;
            for (k = 0; k < len; k++, out++) {
                int64_t idx = (int64_t)out - dist;
                mem_poke(dst + out, idx >= 0 ? mem_peek(dst + (uint32_t)idx, 1) : 0, 1);
            }
            r = (r + len) & 0xFFFu;
        } else {
            mem_poke(dst + out++, s[p++], 1);
            r = (r + 1) & 0xFFFu;
        }
    }
    *consumed = p;
    return out;
}

/* the longest run of (dst, src, size) triples whose sources are in the image (tascam_decompress.py find_table) */
int fw101_sections(int verbose)
{
    uint32_t i = 0, best = 0, bs = 0, be = 0, j, cnt, reloc, nsec = 0;
    while (i + 12 <= img_n) {
        uint32_t src = be32(img + i + 4), size = be32(img + i + 8);
        if (src - FLASH_BASE < img_n && size <= img_n && src - FLASH_BASE + size <= img_n) {
            for (j = i, cnt = 0; j + 12 <= img_n; j += 12, cnt++) {
                uint32_t s = be32(img + j + 4), z = be32(img + j + 8);
                if (!(s - FLASH_BASE < img_n && z <= img_n && s - FLASH_BASE + z <= img_n)) break;
            }
            if (cnt > best) best = cnt, bs = i, be = j;
            i = j > i ? j : i + 4;
        } else i += 4;
    }
    if (!best) return -1;
    reloc = be32(img + bs + 4) - be32(img + bs);
    for (i = bs; i < be; i += 12) {
        uint32_t dst = be32(img + i), src = be32(img + i + 4), size = be32(img + i + 8), off = src - FLASH_BASE, n, used;
        if (!size) continue;
        if (dst == src - reloc) {
            for (n = 0; n < size; n++) mem_poke(dst + n, img[off + n], 1);
            used = size;
        } else
            n = lzss(img + off, size, dst, &used);
        if (verbose)
            fprintf(stderr, "fw101: %-6s %08x <- image %06x, %u -> %u bytes%s\n", dst == src - reloc ? "copy" : "lzss",
                    (unsigned)dst, (unsigned)off, (unsigned)size, (unsigned)n, used == size ? "" : " (NOT EXACT)");
        nsec++;
    }
    return (int)nsec;
}

/* kboot (drum_machine/kernel/kboot/kboot.S kboot_launch): "lea kernel_payload,%a0; move.l #WORDS,%d0; moveq #0,%d1"
 * then the sum, "cmp.l #SUM,%d1". Found in the decompressed app; the payload is checked as kboot checks it */
int fw101_kboot(uint32_t lo, uint32_t hi, uint32_t *payload, uint32_t *words)
{
    uint32_t a;
    for (a = lo; a + 16 < hi; a += 2) {
        if (mem_peek(a, 2) == 0x41F9 && mem_peek(a + 6, 2) == 0x203C && mem_peek(a + 12, 2) == 0x7200) {
            uint32_t p = mem_peek(a + 2, 4), w = mem_peek(a + 8, 4), sum = 0, k, c;
            for (c = a + 14; c < a + 40; c += 2)
                if (mem_peek(c, 2) == 0xB2BC) break;          /* cmp.l #SUM,%d1 */
            if (c >= a + 40 || !w || w > (4u << 20) / 4) continue;
            for (k = 0; k < w; k++) sum += mem_peek(p + 4 * k, 4);
            if (sum != mem_peek(c + 2, 4)) continue;
            *payload = p, *words = w;
            return 0;
        }
    }
    return -1;
}
