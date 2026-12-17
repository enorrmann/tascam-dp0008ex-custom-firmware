/* SPDX-License-Identifier: MIT */
#ifndef EMU_SDCARD_H
#define EMU_SDCARD_H
#include <stdint.h>
typedef struct {
    uint32_t rd_us;      /* a read command to its first data packet (the card's access time) */
    uint32_t wr_us;      /* a CMD24 block's programming (busy), and CMD12 after a CMD25 */
    uint32_t wrm_us;     /* a CMD25 block's busy */
    uint32_t stop_us;    /* CMD12 after a read */
    uint32_t gap_us;     /* between two blocks of a CMD18 (Nac) */
} sd_timing_t;
extern sd_timing_t sd_t;
extern uint64_t sd_reads, sd_writes, sd_cmds;
extern int sd_trace;
int sd_attach(const char *path, int writable);   /* the card's memory: an image file (no card without one) */
int sd_flush(void);                               /* written sectors back to the file (writable) */
void sd_reset(void);
#endif
