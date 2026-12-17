/* SPDX-License-Identifier: MIT
 * usbprobe on the PC: decodes a CAPn.BIN written by the unit (big endian) with the unit's own decoder (../sddec.c),
 * every frame listed.  sddump CAP1.BIN */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "../sddec.h"

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void out(void *ctx, const char *s) { (void)ctx; puts(s); }

int main(int argc, char **argv)
{
    FILE *f;
    long len;
    uint8_t *b;
    cap_hdr_t h;
    uint32_t *w = (uint32_t *)&h, i;
    uint16_t *rec;
    if (argc != 2) {
        fprintf(stderr, "usage: sddump CAPn.BIN\n");
        return 2;
    }
    f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    rewind(f);
    b = malloc((size_t)len + 2);
    if (!b || fread(b, 1, (size_t)len, f) != (size_t)len) { fprintf(stderr, "read error\n"); return 1; }
    fclose(f);
    if ((size_t)len < sizeof h) { fprintf(stderr, "too short\n"); return 1; }
    for (i = 0; i < sizeof h / 4; i++)
        w[i] = be32(b + 4 * i);
    if (h.magic != CAP_MAGIC) { fprintf(stderr, "not a usbprobe capture\n"); return 1; }
    if (sizeof h + 2u * h.n > (size_t)len) { fprintf(stderr, "truncated: %u records in the header\n", h.n); return 1; }
    rec = malloc(2u * h.n + 2);
    for (i = 0; i < h.n; i++)
        rec[i] = (uint16_t)(b[sizeof h + 2 * i] << 8 | b[sizeof h + 2 * i + 1]);
    printf("moved: GPIO_READ %08x GPIO1_READ %08x\n", h.moved[0], h.moved[1]);
    for (i = 0; i < CAP_NSNAP; i++)
        printf("snap %u: GPIO_READ %08x GPIO1_READ %08x\n", i, h.snap[i][0], h.snap[i][1]);
    sddec_run(&h, rec, out, 0);
    return 0;
}
