/* SPDX-License-Identifier: MIT
 * usbprobe's decoder test: a synthetic capture of an SD card start-up (CMD0, CMD8/R7, CMD55+ACMD41/R3 until ready,
 * CMD2/R2, CMD3/R6, CMD9/R2, CMD7, ACMD6, then a 25 MHz clock the loop cannot follow), written like the unit
 * writes CAPn.BIN (big endian), sampled at 7 MHz with the clock at 400 kHz (jittered).  synth OUT.BIN */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "../sddec.h"

static uint16_t rec[1 << 20];
static uint32_t n, it, last, edges, lfsr = 0xACE1u;
static double phase;                 /* passes, fractional */

static uint32_t rnd(void) { lfsr = lfsr * 1103515245u + 12345u; return lfsr >> 16; }

static void gaps(void)               /* like the unit: no record's count past its bits */
{
    while (it - last > 0x7000u) { rec[n++] = (uint16_t)(CAP_GAP | 0x7000u); last += 0x7000u; }
}
static void put_edge(uint32_t lines)
{
    uint32_t d;
    gaps();
    d = it - last;
    if (d > CAP_DMAX) { rec[n++] = (uint16_t)(CAP_GAP | d); d = 0; }
    rec[n++] = (uint16_t)(d << 4 | lines);
    last = it;
    edges++;
}
static void clock_bit(uint32_t cmd, double period)
{
    phase += period + (double)(rnd() % 100) / 100.0 - 0.5;
    it = (uint32_t)phase;
    put_edge((cmd ? CAP_CMD : 0) | CAP_D0 | CAP_D1 | CAP_D3);
}
static void idle(int nclk, double period) { while (nclk--) clock_bit(1, period); }
static void marker(void) { it = (uint32_t)phase; gaps(); if (it != last) rec[n++] = (uint16_t)(CAP_GAP | (it - last)); last = it; rec[n++] = CAP_GAP; }

static uint8_t crc7(const uint8_t *b, int nb)
{
    uint8_t c = 0;
    for (int i = 0; i < nb; i++) {
        uint8_t fb = (uint8_t)(((c >> 6) & 1) ^ b[i]);
        c = (uint8_t)((c << 1) & 0x7F);
        if (fb) c ^= 0x09;
    }
    return c;
}
/* a 48-bit frame: dir 1 = command; crc 0xFF = the R3 form (all ones) */
static void frame48(int dir, uint32_t idx, uint32_t arg, int r3, double per)
{
    uint8_t b[48];
    int i;
    b[0] = 0, b[1] = (uint8_t)dir;
    for (i = 0; i < 6; i++) b[2 + i] = (idx >> (5 - i)) & 1;
    for (i = 0; i < 32; i++) b[8 + i] = (arg >> (31 - i)) & 1;
    uint8_t c = r3 ? 0x7F : crc7(b, 40);
    for (i = 0; i < 7; i++) b[40 + i] = (c >> (6 - i)) & 1;
    b[47] = 1;
    for (i = 0; i < 48; i++) clock_bit(b[i], per);
}
static void frame136(const uint32_t w[4], double per)
{
    uint8_t b[136];
    int i;
    b[0] = 0, b[1] = 0;
    for (i = 2; i < 8; i++) b[i] = 1;
    for (i = 0; i < 128; i++) b[8 + i] = (w[i / 32] >> (31 - i % 32)) & 1;
    uint8_t c = crc7(b + 8, 120);
    for (i = 0; i < 7; i++) b[128 + i] = (c >> (6 - i)) & 1;
    b[135] = 1;
    for (i = 0; i < 136; i++) clock_bit(b[i], per);
}
static void cmd_rsp(uint32_t idx, uint32_t arg, uint32_t ridx, uint32_t rarg, int r3, double per)
{
    frame48(1, idx, arg, 0, per);
    idle(2, per);
    frame48(0, ridx, rarg, r3, per);
    idle(8, per);
}

int main(int argc, char **argv)
{
    const double per = 7000.0 / 400.0;   /* 7000 passes/ms, 400 kHz */
    static const uint32_t cid[4] = {0x03534453, 0x55313647, 0x80123456, 0x78013bff};
    static const uint32_t csd[4] = {0x400e0032, 0x5b590000, 0x76b27f80, 0x0a404001};
    cap_hdr_t h;
    int i;
    if (argc != 2) return 2;
    phase = 7000.0 * 100;                /* 100 ms quiet, bit 6 */
    marker();
    phase += 7000.0 * 120;
    marker();                            /* bit 7 */
    phase += 7000.0 * 3;
    idle(80, per);                       /* the 74+ clocks of power up */
    frame48(1, 0, 0, 0, per); idle(8, per);
    cmd_rsp(8, 0x1AA, 8, 0x1AA, 0, per);
    for (i = 0; i < 3; i++) {
        cmd_rsp(55, 0, 55, 0x120, 0, per);
        cmd_rsp(41, 0x40FF8000, 0x3F, i < 2 ? 0x00FF8000 : 0xC0FF8000, 1, per);
    }
    frame48(1, 2, 0, 0, per); idle(2, per); frame136(cid, per); idle(8, per);
    cmd_rsp(3, 0, 3, 0xB3680500, 0, per);
    frame48(1, 9, 0xB3680000, 0, per); idle(2, per); frame136(csd, per); idle(8, per);
    cmd_rsp(7, 0xB3680000, 7, 0x700, 0, per);
    cmd_rsp(55, 0xB3680000, 55, 0x920, 0, per);
    cmd_rsp(6, 2, 6, 0x920, 0, per);
    for (i = 0; i < 20000; i++) {        /* 25 MHz seen at 7 MHz: edges at random */
        phase += 1 + rnd() % 4;
        it = (uint32_t)phase;
        put_edge(rnd() & 15);
    }
    memset(&h, 0, sizeof h);
    h.magic = CAP_MAGIC, h.n = n, h.edges = edges, h.iters = (uint32_t)phase + 100;
    h.ticks = (uint32_t)((double)h.iters * 8750.0 / 7000.0);
    {
        FILE *f = fopen(argv[1], "wb");
        uint32_t *w = (uint32_t *)&h;
        for (i = 0; i < (int)(sizeof h / 4); i++) {
            uint8_t b[4] = {(uint8_t)(w[i] >> 24), (uint8_t)(w[i] >> 16), (uint8_t)(w[i] >> 8), (uint8_t)w[i]};
            fwrite(b, 1, 4, f);
        }
        for (i = 0; i < (int)n; i++) {
            uint8_t b[2] = {(uint8_t)(rec[i] >> 8), (uint8_t)rec[i]};
            fwrite(b, 1, 2, f);
        }
        fclose(f);
    }
    return 0;
}
