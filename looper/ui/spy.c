/* SPDX-License-Identifier: MIT
 * LOOPER: the sound as the core has it (LOG=1 SPY=1): the first 30 s of each power-on in /SNDnn.WAV, 44.1 kHz, 16 bits, 4
 * channels: the codec's input A and B (its words, before anything touches them), the output's left as it goes to the codec
 * (the DSP's return, the master and all in it), the DSP's return, left.  A noise that is not in 3 is made after the core;
 * one in 4 is the DSP's or its link's.  tools/bench/spy_read.py reads it.
 * The audio task fills a ring of 0.37 s, the UI loop writes it 4096 frames at a time.  The input and the output count from
 * the same moment, but the output is rendered ahead of its sound (up to 4 blocks). */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "audio.h"
#include "FreeRTOS.h"
#include "task.h"
#include "mempool.h"
#include "ff.h"
#include "cpulog.h"

#ifdef AUDIO_SPY
#define RN    16384u                      /* frames of 8 bytes: 128 KB, in what the loops leave of the first region: an import needs 480 KB of the other */
#define PIECE 4096u
#define TOTAL (30u * 44100u / PIECE * PIECE)
static uint32_t (*ring)[2];
static volatile uint32_t wi, wo;
static uint32_t rd, lost;
static FIL f;
static char name[16];
static uint8_t st;                        /* 0 off, 1 no file yet, 2 writing */

static void spy(const uint32_t *in, const uint32_t *out, const uint32_t *ret, uint32_t n)
{
    uint32_t i;
    if (in) {
        for (i = 0; i < n; i++) ring[(wi + i) & (RN - 1u)][0] = in[i];
        wi += n;
        return;
    }
    for (i = 0; i < n; i++) ring[(wo + i) & (RN - 1u)][1] = (out[i] & 0xffff0000u) | (ret ? ret[i] >> 16 : 0);
    wo += n;
}

static void le(uint8_t *p, uint32_t v, int n) { while (n--) *p++ = (uint8_t)v, v >>= 8; }
static int head(uint32_t frames)
{
    static uint8_t h[512];                /* (a sector: the pieces go to the card as they are) */
    UINT w;
    memcpy(h, "RIFF....WAVEfmt ", 16), memcpy(h + 36, "JUNK", 4), memcpy(h + 504, "data", 4);
    le(h + 4, 504u + frames * 8u, 4), le(h + 40, 460, 4), le(h + 16, 16, 4), le(h + 20, 1, 2), le(h + 22, 4, 2), le(h + 24, 44100, 4);
    le(h + 28, 44100u * 8u, 4), le(h + 32, 8, 2), le(h + 34, 16, 2), le(h + 508, frames * 8u, 4);
    return f_lseek(&f, 0) == FR_OK && f_write(&f, h, 512, &w) == FR_OK && w == 512;
}

void spy_start(void)
{
    if (!(ring = pool_alloc(RN * 8u))) { cpulog_event("spy: no memory"); return; }
    memset(ring, 0, RN * 8u);
    st = 1;
    audio_spy = spy;
}
static void end(void)
{
    audio_spy = 0;
    vTaskDelay(pdMS_TO_TICKS(10));        /* (a pass of the audio task) */
    pool_free(ring);
    ring = 0;
    st = 0;
}
void spy_stop(void)
{
    if (!st) return;
    if (st == 2 && fs_mounted()) {
        head(rd);
        f_close(&f);
        cpulog_event("%s: %u frames, %u lost", name, (unsigned)rd, (unsigned)lost);
    }
    end();
}

void spy_poll(void)
{
    uint32_t w, i, a;
    UINT got;
    if (!st) return;
    if (!fs_mounted()) {                  /* (no card, or the USB mode took it: the file stays as it was) */
        if (st == 2 || uptime_ms() > 10000u) end();
        return;
    }
    if (st == 1) {
        FILINFO fi;
        if (f_stat("/NOSPY", &fi) == FR_OK) { end(); return; }   /* (a file of that name on the card: no recorder) */
        for (i = 1; i < 100; i++) {
            snprintf(name, sizeof name, "/SND%02u.WAV", (unsigned)i);
            if (f_open(&f, name, FA_WRITE | FA_CREATE_NEW) == FR_OK) break;
        }
        if (i == 100 || !head(TOTAL)) { cpulog_event("spy: no file"); end(); return; }
        st = 2;
    }
    w = (int32_t)(wi - wo) < 0 ? wi : wo;
    if (w - rd < PIECE) return;
    if ((int32_t)((int32_t)(wi - wo) < 0 ? wo : wi) - (int32_t)rd > (int32_t)RN) lost += PIECE;   /* (this piece is a later one) */
    a = rd & (RN - 1u);
    for (i = a; i < a + PIECE; i++) {     /* a WAV is little-endian */
        uint32_t x = ring[i][0], y = ring[i][1];
        ring[i][0] = ((x >> 8) & 0x00ff00ffu) | ((x & 0x00ff00ffu) << 8);
        ring[i][1] = ((y >> 8) & 0x00ff00ffu) | ((y & 0x00ff00ffu) << 8);
    }
    if (f_write(&f, ring[a], PIECE * 8u, &got) != FR_OK || got != PIECE * 8u) { cpulog_event("spy: write error"); end(); return; }
    rd += PIECE;
    if (!(rd & (16u * PIECE - 1u))) f_sync(&f);
    if (rd >= TOTAL) spy_stop();
}
#else
void spy_start(void) {}
void spy_poll(void) {}
void spy_stop(void) {}
#endif
