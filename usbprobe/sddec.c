/* SPDX-License-Identifier: MIT
 * usbprobe: the SD bus capture decoded (sddec.h). The CMD line is read one bit at each rising clock edge (both the
 * host and the card change it after a falling edge): a frame starts with a 0, then the direction (1 host -> card:
 * a command, 48 bits; 0 card -> host: a response, 48 bits, or 136 for R2 after CMD2 / CMD9 / CMD10). Each frame's
 * CRC7 is checked (R3, the ACMD41 response, has none). Integers only (the unit has no FPU, the kernel no 64-bit
 * division): times in microseconds from the loop's passes a millisecond. */
#include <stdio.h>
#include <string.h>
#include "sddec.h"

#ifndef NFRAME_SHOW
#define NFRAME_SHOW 400u             /* frames listed (the rest counted); the PC tool lists them all */
#endif
#define BAD_STOP 24u                 /* consecutive bad frames: the clock is past what the loop samples, stop listing */

typedef struct {
    sddec_out_fn out;
    void *ctx;
    uint32_t ipm;                    /* loop passes a millisecond */
} dec_t;

static void line(dec_t *d, const char *s) { d->out(d->ctx, s); }

static uint32_t us_of(const dec_t *d, uint32_t it)    /* loop passes -> us, no 32-bit overflow */
{
    return d->ipm ? it / d->ipm * 1000u + (it % d->ipm) * 1000u / d->ipm : 0;
}
static uint32_t khz_of(const dec_t *d, uint32_t passes) { return passes ? d->ipm / passes : 0; }

static uint8_t crc7(const uint8_t *bits, uint32_t n)
{
    uint8_t c = 0;
    uint32_t i;
    for (i = 0; i < n; i++) {
        uint8_t fb = (uint8_t)(((c >> 6) & 1u) ^ bits[i]);
        c = (uint8_t)((c << 1) & 0x7Fu);
        if (fb)
            c ^= 0x09u;
    }
    return c;
}
static uint32_t field(const uint8_t *bits, uint32_t at, uint32_t n)
{
    uint32_t v = 0, i;
    for (i = 0; i < n; i++)
        v = v << 1 | bits[at + i];
    return v;
}

static int is_acmd(uint32_t idx)
{
    return idx == 6u || idx == 13u || idx == 22u || idx == 23u || idx == 41u || idx == 42u || idx == 51u;
}

static const char *cmd_name(uint32_t idx, int app)
{
    if (app)
        switch (idx) {
        case 6: return "SET_BUS_WIDTH";
        case 13: return "SD_STATUS";
        case 22: return "SEND_NUM_WR_BLOCKS";
        case 23: return "SET_WR_BLK_ERASE_COUNT";
        case 41: return "SD_SEND_OP_COND";
        case 42: return "SET_CLR_CARD_DETECT";
        case 51: return "SEND_SCR";
        default: return "?";
        }
    switch (idx) {
    case 0: return "GO_IDLE_STATE";
    case 1: return "SEND_OP_COND (MMC)";
    case 2: return "ALL_SEND_CID";
    case 3: return "SEND_RELATIVE_ADDR";
    case 5: return "IO_SEND_OP_COND (SDIO)";
    case 6: return "SWITCH_FUNC";
    case 7: return "SELECT_CARD";
    case 8: return "SEND_IF_COND";
    case 9: return "SEND_CSD";
    case 10: return "SEND_CID";
    case 11: return "VOLTAGE_SWITCH";
    case 12: return "STOP_TRANSMISSION";
    case 13: return "SEND_STATUS";
    case 15: return "GO_INACTIVE_STATE";
    case 16: return "SET_BLOCKLEN";
    case 17: return "READ_SINGLE_BLOCK";
    case 18: return "READ_MULTIPLE_BLOCK";
    case 23: return "SET_BLOCK_COUNT";
    case 24: return "WRITE_BLOCK";
    case 25: return "WRITE_MULTIPLE_BLOCK";
    case 55: return "APP_CMD";
    case 58: return "READ_OCR (SPI)";
    case 59: return "CRC_ON_OFF (SPI)";
    default: return "?";
    }
}

uint32_t sddec_run(const cap_hdr_t *h, const uint16_t *rec, sddec_out_fn out, void *ctx)
{
    dec_t D = {out, ctx, 0};
    char s[200];
    uint8_t bits[136];
    uint32_t i, it = 0, nb = 0, want = 0, fstart = 0, fpass = 0, fedges = 0, last_cmd = 0xFFu, app = 0, good = 0;
    uint32_t bad = 0, badrun = 0, wait_rsp = 0, stray = 0, shown = 0, listing = 1, dat_low = 0, first_dat = 0xFFFFFFFFu, frames = 0;
    uint32_t hist[8] = {0}, prev_lines = 0x0Fu, marker_it = 0xFFFFFFFFu, first_edge = 0xFFFFFFFFu, nmark = 0, pre_edges = 0;
    static const char *const HN[8] = {"< 100 kHz", "100-200 kHz", "200-300 kHz", "300-450 kHz", "450 kHz-1 MHz",
                                      "1-2 MHz", "2-4 MHz", ">= 4 MHz (past the sampling: aliased)"};
    char seq[400];
    uint32_t seqn = 0;
    seq[0] = 0;
    if (h->ticks >= 8750u)
        D.ipm = h->iters / (h->ticks / 8750u);
    snprintf(s, sizeof s, "capture: %u records, %u clock edges seen, %u loop passes, %u ms, %u passes/ms (one sample "
             "every %u ns)", (unsigned)h->n, (unsigned)h->edges, (unsigned)h->iters, (unsigned)(h->ticks / 8750u),
             (unsigned)D.ipm, (unsigned)(D.ipm ? 1000000u / D.ipm : 0));
    line(&D, s);
    for (i = 0; i < h->n; i++) {
        uint32_t r = rec[i];
        if (r & CAP_GAP) {
            if (!(r & 0x7FFFu)) {
                if (nmark++)
                    marker_it = it;
                snprintf(s, sizeof s, "%8u us  -- %s", (unsigned)us_of(&D, it), nmark == 1 ?
                         "GPIO1 bit 6 = 1 (stock USB ON, first step)" : "GPIO1 bit 7 = 0 (the card handed to the USB chip)");
                line(&D, s);
            }
            it += r & 0x7FFFu;
            continue;
        }
        {
            uint32_t dpass = (r >> 4) & CAP_DMAX, lines = r & 0x0Fu, cmd = lines & CAP_CMD, k;
            it += dpass;
            if (first_edge == 0xFFFFFFFFu)
                first_edge = it;
            if (marker_it == 0xFFFFFFFFu)
                pre_edges++;
            if (dpass) {                                 /* the clock period at this edge */
                uint32_t f = khz_of(&D, dpass);
                k = f < 100 ? 0 : f < 200 ? 1 : f < 300 ? 2 : f < 450 ? 3 : f < 1000 ? 4 : f < 2000 ? 5 : f < 4000 ? 6 : 7;
                hist[k]++;
            }
            if ((lines & CAP_D0) == 0 && (prev_lines & CAP_D0)) {
                dat_low++;
                if (first_dat == 0xFFFFFFFFu)
                    first_dat = it;
            }
            prev_lines = lines;
            if (!nb) {
                if (cmd)
                    continue;                            /* idle (high) */
                fstart = it, fpass = 0, fedges = 0;
            }
            bits[nb++] = (uint8_t)cmd;
            fpass += dpass, fedges++;
            if (nb == 2)
                want = cmd ? 48u : (last_cmd == 2u || last_cmd == 9u || last_cmd == 10u) ? 136u : 48u;
            if (nb < want || nb < 2)
                continue;
            /* a whole frame */
            {
                uint32_t is_cmd = bits[1], idx = field(bits, 2, 6), ok, khz = fedges > 1 ? khz_of(&D, fpass / (fedges - 1u)) : 0;
                frames++;
                if (want == 136u) {
                    ok = bits[135] == 1u && crc7(bits + 8, 120) == field(bits, 128, 7);
                    if (ok && !wait_rsp)
                        ok = 0, stray++;                 /* a good CRC by chance: no command waits for it */
                    wait_rsp = 0;
                    if (ok && listing && shown < NFRAME_SHOW) {
                        snprintf(s, sizeof s, "%8u us  %4u kHz      <- R2 %08x %08x %08x %08x%s", (unsigned)us_of(&D, fstart),
                                 (unsigned)khz, (unsigned)field(bits, 8, 32), (unsigned)field(bits, 40, 32),
                                 (unsigned)field(bits, 72, 32), (unsigned)field(bits, 104, 32),
                                 last_cmd == 9u ? " (CSD)" : " (CID: manufacturer, OEM, name, rev, serial, date)");
                        line(&D, s);
                        shown++;
                    }
                } else {
                    uint32_t arg = field(bits, 8, 32), crc = field(bits, 40, 7);
                    int r3 = !is_cmd && idx == 0x3Fu && crc == 0x7Fu;   /* R3 (OCR), no CRC */
                    ok = bits[47] == 1u && (r3 || crc7(bits, 40) == crc);
                    if (ok && !is_cmd) {                 /* a response only right after its command, of its kind */
                        if (!wait_rsp || (r3 != (last_cmd == 141u)))
                            ok = 0, stray++;
                        wait_rsp = 0;
                    }
                    if (ok && is_cmd) {
                        int a = app;
                        if (a && !is_acmd(idx)) {            /* no such ACMD: the ACMD frame was lost, this is a CMD */
                            a = 0;
                            if (listing && shown < NFRAME_SHOW) {
                                snprintf(s, sizeof s, "%8u us            (an ACMD after CMD55 lost to the sampling)", (unsigned)us_of(&D, fstart));
                                line(&D, s);
                                shown++;
                            }
                            if (listing && seqn + 12u < sizeof seq) {
                                int m = snprintf(seq + seqn, sizeof seq - seqn, " A?");
                                if (m > 0) seqn += (uint32_t)m;
                            }
                        }
                        app = idx == 55u;
                        last_cmd = a ? 100u + idx : idx;
                        wait_rsp = idx != 0u;
                        if (listing && shown < NFRAME_SHOW) {
                            snprintf(s, sizeof s, "%8u us  %4u kHz  -> %sCMD%-2u arg %08x  %s", (unsigned)us_of(&D, fstart),
                                     (unsigned)khz, a ? "A" : " ", (unsigned)idx, (unsigned)arg, cmd_name(idx, a));
                            line(&D, s);
                            shown++;
                        }
                        if (listing && seqn + 12u < sizeof seq) {
                            int m = snprintf(seq + seqn, sizeof seq - seqn, "%s%s%u", seqn ? " " : "", a ? "A" : "", (unsigned)idx);
                            if (m > 0) seqn += (uint32_t)m;
                        }
                    } else if (ok && listing && shown < NFRAME_SHOW) {
                        snprintf(s, sizeof s, "%8u us  %4u kHz      <- %s %08x", (unsigned)us_of(&D, fstart), (unsigned)khz,
                                 r3 ? "R3 OCR" : idx == 8u && last_cmd == 8u ? "R7" : last_cmd == 3u ? "R6" : "R1", (unsigned)arg);
                        line(&D, s);
                        shown++;
                    }
                }
                if (ok) {
                    good++;
                    badrun = 0;
                } else {
                    bad++;
                    if (++badrun == BAD_STOP && listing) {
                        snprintf(s, sizeof s, "%8u us  -- %u frames in a row with a bad CRC: the clock is past the sampling, "
                                 "listing stops (counted on)", (unsigned)us_of(&D, fstart), (unsigned)BAD_STOP);
                        line(&D, s);
                        listing = 0;
                    }
                }
            }
            nb = 0;
        }
    }
    snprintf(s, sizeof s, "frames: %u good, %u bad CRC, %u stray (a good CRC no command waited for: noise) (%u total)",
             (unsigned)good, (unsigned)(bad - stray), (unsigned)stray, (unsigned)frames);
    line(&D, s);
    snprintf(s, sizeof s, "commands in order: %s", seqn ? seq : "(none)");
    line(&D, s);
    if (first_edge != 0xFFFFFFFFu) {
        snprintf(s, sizeof s, "first clock edge at %u us; %u edges before the card was handed, %u after",
                 (unsigned)us_of(&D, first_edge), (unsigned)pre_edges, (unsigned)(h->edges - pre_edges));
        line(&D, s);
    } else
        line(&D, "no clock edge at all: the CPU does not see the bus the USB chip drives (a switch between them), or "
                 "the chip did not start the card");
    for (i = 0; i < 8; i++)
        if (hist[i]) {
            snprintf(s, sizeof s, "clock periods %-40s %u", HN[i], (unsigned)hist[i]);
            line(&D, s);
        }
    snprintf(s, sizeof s, "DAT0 start bits (high -> low at an edge): %u, the first at %u us", (unsigned)dat_low,
             (unsigned)(first_dat != 0xFFFFFFFFu ? us_of(&D, first_dat) : 0));
    line(&D, s);
    return good;
}
