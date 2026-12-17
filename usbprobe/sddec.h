/* SPDX-License-Identifier: MIT
 * usbprobe: the SD bus capture and its decoder (sddec.c), shared by the unit (app.c) and the PC test (host/).
 *
 * The capture is a list of 16-bit records, in the order the sampling loop saw them:
 *   bit 15 = 0  a rising edge of the SD clock: bits 0..3 the lines sampled there (CAP_CMD, CAP_D0, CAP_D1, CAP_D3),
 *               bits 4..14 the loop passes since the previous record (0..2047)
 *   bit 15 = 1  no rising edge: bits 0..14 the loop passes since the previous record; 0 = a marker: the first
 *               GPIO1 bit 6 = 1 (the stock USB ON's first step), the second GPIO1 bit 7 = 0 (the card handed to the
 *               USB chip)
 * The loop's speed (passes a millisecond) comes from TIMER0 (8.75 MHz) counted over the whole capture.
 */
#ifndef SDDEC_H
#define SDDEC_H
#include <stdint.h>

#define CAP_CMD 1u
#define CAP_D0  2u
#define CAP_D1  4u
#define CAP_D3  8u
#define CAP_GAP 0x8000u
#define CAP_DMAX 2047u

#define CAP_MAGIC 0x55504331u        /* "UPC1" */
#define CAP_NSNAP 6
typedef struct {
    uint32_t magic;
    uint32_t n;                      /* records stored */
    uint32_t edges;                  /* rising clock edges seen, stored or not (the buffer may fill first) */
    uint32_t iters;                  /* loop passes */
    uint32_t ticks;                  /* TIMER0 ticks over the capture (8 750 000 a second) */
    uint32_t moved[2];               /* GPIO_READ, GPIO1_READ bits that changed during the capture */
    uint32_t snap[CAP_NSNAP][2];     /* GPIO_READ, GPIO1_READ: start, bit 6 set, before / after bit 7, end, remounted */
} cap_hdr_t;

/* decodes the capture, one text line at a time to out (no line ends); returns the frames with a good CRC */
typedef void (*sddec_out_fn)(void *ctx, const char *line);
uint32_t sddec_run(const cap_hdr_t *h, const uint16_t *rec, sddec_out_fn out, void *ctx);

#endif
