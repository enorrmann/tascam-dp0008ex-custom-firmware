/* SPDX-License-Identifier: MIT
 * emu: the MCF5249's flash media interface in SD mode (MCF5253RM 13.5, as drum_machine/kernel/src/sdhost.c's header
 * describes it) and an SDHC card behind it (SD Physical Layer spec): the CMD line shifter (FLASHMEDIACMD2 / DATA2),
 * the data line shifter (CMD1 / DATA1), their edge and level flags (FLASHMEDIAINTSTAT), at the SD clock the driver
 * sets (FLASHMEDIACONFIG). The card's memory is an image file (a FAT volume: tools/mkfat.py). Card timings: sd_t. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cf.h"
#include "sys.h"
#include "sdcard.h"

/* rd_us, gap_us: usbprobe/ref/EMUCAL.TXT (the chip, a SanDisk 32 GB SDHC): sd_read_1 456 us, _8 895, _64 4378 */
sd_timing_t sd_t = {.rd_us = 290, .wr_us = 250, .wrm_us = 60, .stop_us = 10, .gap_us = 18};
uint64_t sd_reads, sd_writes, sd_cmds;
int sd_trace;

/* EMU_SDSTALL=MS,N: a card's own housekeeping: after every Nth write of many blocks it is busy MS ms (a real one now and
 * then: a loop's read waited 80 to 540 ms on the unit, 2026-12-26) */
static uint32_t stall_us(void)
{
    static int ms = -1, every = 1, n;
    const char *e;
    if (ms < 0) { ms = 0; if ((e = getenv("EMU_SDSTALL"))) sscanf(e, "%d,%d", &ms, &every); }
    return ms && every > 0 && ++n % every == 0 ? (uint32_t)ms * 1000u : 0;
}

static uint8_t *img;
static uint64_t img_n;
static int img_dirty;
static const char *img_path;

/* ---- the card */
static int c_state;                 /* 0 idle 1 ready 2 ident 3 stby 4 tran 5 data 6 rcv 7 prg */
static int c_app;                   /* the next command is an ACMD */
static uint16_t c_rca;
static uint8_t c_csd[16], c_cid[16];
static int c_hs;
/* the data the card sends (reads) or takes (writes) */
static int d_mode;                  /* 0 none, 1 read blocks (CMD17/18), 2 CMD6 status, 3 write (CMD24/25) */
static int d_multi;
static uint64_t d_lba;
static uint8_t d_st[64];

/* ---- the controller */
static uint32_t cfg, cmd1, cmd2;
static uint32_t edges;              /* FLASHMEDIAINTSTAT bits 7:0 (write 1 to clear) */
static int busy1, busy2;
static uint32_t stat_crc = 1;
/* CMD line: a command out, a response in */
static int c2;                      /* 0 idle, 1 sending a command */
static uint32_t c2_bits, c2_words, c2_got, c2_tx[2];
static uint64_t c2_sh_end, c2_free;  /* the shifter busy until; the buffer free from */
static uint64_t t_c2_txend, t_c2_resp, t_c2_rxend, t_cmd_end;
static uint32_t rsp[5];
static int rsp_n, rsp_r, rsp_bits, rsp_armed, rsp_ready;
static uint64_t rsp_t0;
/* data lines */
static int c1;                      /* 0 idle, 1 armed (wait for a start bit), 2 started (rise, no length yet),
                                       3 receiving, 4 sending, 5 CRC status coming, 6 CRC status in */
static uint64_t t_d_start, t_d_end, t_crc, busy_end;
static uint64_t pkt_t0, rx1_per;
/* receive flow control: the shifter and the DATA1 buffer, one word each; the controller holds the SD clock while
 * both are full, so a CPU slower than the card loses nothing (chip EMUCAL sd_read_64: 4378 us, CPU-bound) */
static uint64_t rx_ready, rx_last;   /* when word pkt_r is (was) in; when the previous word was read */
static int rx_end_pending;           /* the packet's last bit waits for the CPU to read the words */
static uint32_t pkt[160], rx1_n, pkt_r;
static int next_wait;
static uint32_t tx_need, tx_got;
static uint64_t tx_free;
static uint8_t tx_buf[520];

#define NEVER (~0ull)
static uint64_t clk(void) { return 40ull * ((cfg & 0xFF) + 1); }   /* tenths per SD clock: bus / (2 (div + 1)) */

/* ---- CRC7 for the frames (the card checks nothing: the driver's are right) */
static uint8_t crc7(const uint8_t *p, int n)
{
    uint8_t c = 0;
    int i, b;
    for (i = 0; i < n; i++) {
        uint8_t d = p[i];
        for (b = 0; b < 8; b++) {
            c <<= 1;
            if ((d ^ c) & 0x80) c ^= 0x09;
            d <<= 1;
        }
    }
    return c & 0x7F;
}

int sd_attach(const char *path, int writable)
{
    FILE *f = fopen(path, "rb");
    long n;
    uint32_t cs;
    if (!f) { perror(path); return -1; }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    img = malloc((size_t)n);
    if (!img || fread(img, 1, (size_t)n, f) != (size_t)n) { fclose(f); return -1; }
    fclose(f);
    img_n = (uint64_t)n;
    img_path = writable ? path : 0;
    cs = (uint32_t)(img_n / 512 / 1024);
    if (cs) cs--;
    memset(c_csd, 0, 16);                           /* CSD 2.0 (SDHC) */
    c_csd[0] = 0x40, c_csd[1] = 0x0E, c_csd[2] = 0x00, c_csd[3] = 0x32;
    c_csd[4] = 0x5B, c_csd[5] = 0x59, c_csd[6] = 0x00;
    c_csd[7] = (uint8_t)(cs >> 16 & 0x3F), c_csd[8] = (uint8_t)(cs >> 8), c_csd[9] = (uint8_t)cs;
    c_csd[10] = 0x7F, c_csd[11] = 0x80, c_csd[12] = 0x0A, c_csd[13] = 0x40, c_csd[14] = 0x00;
    c_csd[15] = (uint8_t)(crc7(c_csd, 15) << 1 | 1);
    memcpy(c_cid, "\x03SDEMU01\x10\x12\x34\x56\x78\x01\x6C", 15);
    c_cid[15] = (uint8_t)(crc7(c_cid, 15) << 1 | 1);
    return 0;
}
int sd_flush(void)
{
    FILE *f;
    if (!img_path || !img_dirty) return 0;
    f = fopen(img_path, "r+b");
    if (!f) { perror(img_path); return -1; }
    fwrite(img, 1, img_n, f);
    fclose(f);
    img_dirty = 0;
    return 0;
}

/* ---- responses: the bits after the start bit, before the end bit (46 or 134), packed as the shifter gives them */
static void resp_pack(const uint8_t *bits, int n)
{
    int i, w = 0, first = n % 32 ? n % 32 : 32, k = 0;
    memset(rsp, 0, sizeof rsp);
    for (i = 0; i < n; i++) {
        rsp[w] = rsp[w] << 1 | bits[i];
        if (++k == (w ? 32 : first)) w++, k = 0;
    }
    rsp_n = w, rsp_r = 0, rsp_bits = n;
}
static void resp48(int index, uint32_t arg, int r3)
{
    uint8_t b[46], f[5];
    int i;
    f[0] = (uint8_t)(index & 0x3F), f[1] = (uint8_t)(arg >> 24), f[2] = (uint8_t)(arg >> 16), f[3] = (uint8_t)(arg >> 8);
    f[4] = (uint8_t)arg;
    uint8_t crc = r3 ? 0x7F : crc7(f, 5);
    b[0] = 0;
    for (i = 0; i < 6; i++) b[1 + i] = r3 ? 1 : (uint8_t)(index >> (5 - i) & 1);
    for (i = 0; i < 32; i++) b[7 + i] = (uint8_t)(arg >> (31 - i) & 1);
    for (i = 0; i < 7; i++) b[39 + i] = (uint8_t)(crc >> (6 - i) & 1);
    resp_pack(b, 46);
}
static void resp136(const uint8_t *reg)
{
    uint8_t b[134];
    int i;
    b[0] = 0;
    for (i = 0; i < 6; i++) b[1 + i] = 1;
    for (i = 0; i < 127; i++) {                      /* register bits 127..1 */
        int bit = 127 - i;
        b[7 + i] = (uint8_t)(reg[15 - bit / 8] >> (bit % 8) & 1);
    }
    resp_pack(b, 134);
}
static uint32_t r1(void) { return (uint32_t)c_state << 9 | 0x100u | (c_app ? 0x20u : 0); }

static uint64_t t_cmd18;
static void stall_dump(void);
/* EMU_SDTRACE: the driver's last writes (register, value, time, pc), printed with the model's state when a data read
 * is given up (a CMD12 more than 200 ms after its CMD18: the driver's 300 ms timeout) */
static struct { uint32_t o, v, pc; uint64_t t; } wlog[512];
static unsigned wlog_n;
static void wlog_add(uint32_t o, uint32_t v)
{
    if (!sd_trace) return;
    wlog[wlog_n % 512].o = o, wlog[wlog_n % 512].v = v, wlog[wlog_n % 512].pc = cpu.fault_pc, wlog[wlog_n % 512].t = cpu.t;
    wlog_n++;
}
static void card_cmd(int cmd, uint32_t arg)          /* the command is in: the response (rsp) and the data phase */
{
    int app = c_app, has = 1;
    uint64_t lba = arg;
    sd_cmds++;
    c_app = 0;
    if (sd_trace) fprintf(stderr, "sd: %sCMD%d %08x (state %d) at %.6f s\n", app ? "A" : "", cmd, (unsigned)arg, c_state,
                          (double)cpu.t / (double)sys_tps);
    if (sd_trace && cmd == 18 && !app) t_cmd18 = cpu.t;
    if (sd_trace && cmd == 12 && !app && cpu.t - t_cmd18 > sys_tps / 5) stall_dump();
    if (app && (cmd == 41 || cmd == 6 || cmd == 23 || cmd == 13 || cmd == 51)) {
        if (cmd == 41) { if (c_state == 0) c_state = 1; resp48(0x3F, 0xC0FF8000u, 1); }
        else resp48(cmd, r1(), 0);
        t_c2_resp = img ? t_cmd_end + 2 * clk() : NEVER;
        return;
    }
    switch (cmd) {
    case 0: c_state = 0, c_hs = 0, d_mode = 0, has = 0; break;
    case 8: resp48(8, arg & 0xFFF, 0); break;
    case 55: c_app = 1; resp48(55, r1() | 0x20, 0); break;
    case 2: if (c_state == 1) c_state = 2; resp136(c_cid); break;
    case 3: c_state = 3, c_rca = 0x1234; resp48(3, (uint32_t)c_rca << 16 | 0x0500, 0); break;
    case 9: resp136(c_csd); break;
    case 10: resp136(c_cid); break;
    case 7: resp48(7, r1(), 0); if ((arg >> 16) == c_rca) c_state = 4; else c_state = 3; break;
    case 13: resp48(13, r1(), 0); break;
    case 16: resp48(16, r1(), 0); break;
    case 6:
        resp48(6, r1(), 0);
        memset(d_st, 0, sizeof d_st);
        d_st[0] = 0x00, d_st[1] = 0x64;               /* 100 mA */
        d_st[12] = 0x80, d_st[13] = 0x03;             /* group 1: default + high speed */
        d_st[16] = 0x01;                              /* function 1 (selected / can be) */
        d_st[17] = 0x01;
        if (arg >> 31) c_hs = 1;
        d_mode = 2, d_multi = 0;
        t_d_start = t_cmd_end + 8 * clk() + US(1);
        break;
    case 17: case 18:
        resp48(cmd, r1(), 0);
        d_mode = 1, d_multi = cmd == 18, d_lba = lba, c_state = 5;
        t_d_start = t_cmd_end + US(sd_t.rd_us);
        break;
    case 24: case 25:
        resp48(cmd, r1(), 0);
        d_mode = 3, d_multi = cmd == 25, d_lba = lba, c_state = 6;
        break;
    case 12:
        resp48(12, r1(), 0);
        d_mode = 0, t_d_start = NEVER;
        if (c_state == 6 || c_state == 7) busy_end = t_cmd_end + US(sd_t.wr_us + stall_us());
        else busy_end = t_cmd_end + US(sd_t.stop_us);
        c_state = 4;
        break;
    default:
        has = 0;
        if (sd_trace) fprintf(stderr, "sd: CMD%d not answered\n", cmd);
    }
    if (!img) has = 0, d_mode = 0, t_d_start = NEVER;   /* no card */
    t_c2_resp = has ? t_cmd_end + 2 * clk() : NEVER;
}

static void pkt_fill(void)                           /* the next packet the card sends */
{
    uint32_t i, n;
    memset(pkt, 0, sizeof pkt);
    if (d_mode == 2) {
        for (i = 0; i < 16; i++) pkt[i] = (uint32_t)d_st[4 * i] << 24 | (uint32_t)d_st[4 * i + 1] << 16 |
                                          (uint32_t)d_st[4 * i + 2] << 8 | d_st[4 * i + 3];
        return;
    }
    n = 128;
    if ((d_lba + 1) * 512 <= img_n)
        for (i = 0; i < n; i++) {
            const uint8_t *p = img + d_lba * 512 + 4 * i;
            pkt[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
        }
    sd_reads++;
    d_lba++;
}

/* ---- the timeline: everything due up to now */
void fm_sync(void)
{
    uint64_t now = cpu.t;
    for (;;) {
        uint64_t m = NEVER;
        int k = -1;
        if (t_c2_txend < m) m = t_c2_txend, k = 0;
        if (t_c2_resp < m) m = t_c2_resp, k = 1;
        if (t_c2_rxend < m) m = t_c2_rxend, k = 2;
        /* (a packet's last word may still be unread when it ends: the next one does not start over it.  The controller
         * holds the clock while its two words are full; without this an interrupt between a packet's last two reads
         * lost the last word and the driver waited its 300 ms: 1-2 reads in a 46 s PADLOOP run, never on the chip,
         * where it would happen several times a second) */
        if (t_d_start < m && c1 == 1 && pkt_r >= rx1_n) m = t_d_start, k = 3;
        if (t_d_end < m) m = t_d_end, k = 4;
        if (t_crc < m) m = t_crc, k = 5;
        if (k < 0 || m > now) break;
        switch (k) {
        case 0: {                                    /* the command is out: the card takes it */
            uint64_t bits = (uint64_t)(c2_tx[0] >> 18 & 0x3FFF) << 32 | c2_tx[1];
            t_c2_txend = NEVER;
            busy2 = 0, edges |= 0x10, c2 = 0;
            t_cmd_end = m;
            card_cmd((int)(bits >> 39 & 0x3F), (uint32_t)(bits >> 7));
            break;
        }
        case 1:                                      /* the card starts its response */
            t_c2_resp = NEVER;
            busy2 = 1, edges |= 0x20, rsp_ready = 1, rsp_t0 = m;
            if (rsp_armed) t_c2_rxend = m + (uint64_t)rsp_bits * clk();
            break;
        case 2:                                      /* the response is in */
            t_c2_rxend = NEVER;
            busy2 = 0, edges |= 0x10;
            break;
        case 3:                                      /* a data packet starts */
            t_d_start = NEVER;
            busy1 = 1, edges |= 0x02, c1 = 2, pkt_t0 = m, rx1_n = 0, pkt_r = 0;
            wlog_add(0xE03, (uint32_t)(m / 10));      /* (the trace: a packet starts, its time in cycles) */
            pkt_fill();
            break;
        case 4:                                      /* a packet's last bit */
            t_d_end = NEVER;
            if (c1 == 3 && pkt_r + 1 < rx1_n) {      /* the CPU is behind: the clock held, the end later */
                rx_end_pending = 1;
                break;
            }
            wlog_add(0xE04, (uint32_t)pkt_r);          /* (the trace: a packet ends, words read) */
            busy1 = 0, edges |= 0x01;
            if (c1 == 3) {                           /* received */
                stat_crc = 1;
                c1 = next_wait ? 1 : 0;
                if (d_mode == 1 && d_multi) t_d_start = m + 4 * clk() + US(sd_t.gap_us);   /* the card goes on until CMD12 */
                else d_mode = 0, c_state = 4;
            } else if (c1 == 4) {                    /* sent: the card programs it, its CRC status first */
                if ((d_lba + 1) * 512 <= img_n) memcpy(img + d_lba * 512, tx_buf + 4, 512), img_dirty = 1;
                sd_writes++;
                d_lba++;
                c1 = 5, t_crc = m + 2 * clk();
                busy_end = t_crc + 8 * clk() + US(d_multi ? sd_t.wrm_us : sd_t.wr_us);
                if (!d_multi) d_mode = 0, c_state = 4;
            } else c1 = 0;                           /* (the CRC status) */
            break;
        case 5:                                      /* the CRC status starts: "010", accepted */
            t_crc = NEVER;
            busy1 = 1, edges |= 0x02, pkt_t0 = m, c1 = 6;
            pkt[0] = 2, rx1_n = 0, pkt_r = 0;
            break;
        }
    }
}

static uint32_t int_level(void)
{
    uint32_t l = 0;
    uint64_t now = cpu.t;
    if (rsp_armed && rsp_ready && rsp_r < rsp_n) {
        int bits = 0, i;                             /* RCV2 full: the next response word is in */
        for (i = 0; i <= rsp_r; i++) bits += i ? 32 : (rsp_bits % 32 ? rsp_bits % 32 : 32);
        if (now >= rsp_t0 + (uint64_t)bits * clk()) l |= 0x400;
    }
    if (c2 != 1 || (c2_got < c2_words && now >= c2_free)) l |= 0x800;                 /* TX2 empty */
    if (pkt_r < rx1_n && now >= rx_ready) l |= 0x100;                                 /* RCV1 full */
    if (c1 != 4 || (tx_got < tx_need && now >= tx_free)) l |= 0x200;                  /* TX1 empty */
    return l;
}

uint32_t fm_rd(uint32_t o, int s)
{
    uint32_t v = 0;
    fm_sync();
    switch (o & ~3u) {
    case 0x460: v = cfg; break;
    case 0x464: v = cmd1; break;
    case 0x468: v = cmd2; break;
    case 0x46C:                                                            /* DATA1: a received word */
        if (int_level() & 0x100) {
            uint64_t nx = (rx_ready > rx_last ? rx_ready : rx_last) + rx1_per;
            v = pkt[pkt_r++];
            if (pkt_r == 1 || pkt_r >= rx1_n - 1) wlog_add(0xD00 + 0, (uint32_t)pkt_r);   /* (the trace: word 1, the last two) */
            if (pkt_r >= rx1_n && t_d_start != NEVER && t_d_start < cpu.t) t_d_start = cpu.t;   /* (held: it starts now) */
            rx_last = cpu.t, rx_ready = nx;
            if (rx_end_pending && pkt_r + 1 >= rx1_n) {   /* the last word in the shifter: the end bits follow */
                uint64_t e = (nx > cpu.t ? nx : cpu.t) + 17 * clk();
                rx_end_pending = 0, t_d_end = e;
                sys_schedule(e);
            }
        }
        break;
    case 0x470: if (int_level() & 0x400) v = rsp[rsp_r++]; break;          /* DATA2: a response word */
    case 0x474:
        v = stat_crc | (uint32_t)busy1 << 1 | (cpu.t < busy_end && (cmd1 >> 16 & 15) == 8 ? 4u : 0) | 8u |
            (uint32_t)busy2 << 4;
        break;
    case 0x47C: v = edges | int_level(); break;
    }
    return s == 4 ? v : (v >> (8 * (4 - s - (int)(o & 3)))) & (s == 1 ? 0xFFu : 0xFFFFu);
}

static void stall_dump(void)
{
    unsigned k;
    fprintf(stderr, "sd: a read given up after %.1f ms: c1 %d busy1 %d edges %02x cmd1 %08x pkt_r %d rx1_n %d next_wait %d "
            "d_mode %d d_multi %d t_d_start %s t_d_end %s pkt_t0 %.6f\n", (double)(cpu.t - t_cmd18) * 1e3 / (double)sys_tps,
            c1, busy1, (unsigned)edges, (unsigned)cmd1, pkt_r, rx1_n, next_wait, d_mode, d_multi,
            t_d_start == NEVER ? "never" : "set", t_d_end == NEVER ? "never" : "set", (double)pkt_t0 / (double)sys_tps);
    for (k = wlog_n > 512 ? wlog_n - 512 : 0; k < wlog_n; k++)
        fprintf(stderr, "sd:   %.6f s  %03x <- %08x  pc %08x\n", (double)wlog[k % 512].t / (double)sys_tps,
                (unsigned)wlog[k % 512].o, (unsigned)wlog[k % 512].v, (unsigned)wlog[k % 512].pc);
}

void fm_wr(uint32_t o, uint32_t v, int s)
{
    uint64_t now = cpu.t;
    if (s != 4) v <<= 8 * (4 - s - (int)(o & 3));   /* (the driver writes long words) */
    fm_sync();
    wlog_add(o & ~3u, v);
    switch (o & ~3u) {
    case 0x460: cfg = v; break;
    case 0x47C: edges &= ~(v & 0xFF); break;
    case 0x468: {                                    /* CMD2: the CMD line */
        uint32_t code = v >> 16 & 15, bits = v & 0xFFFF;
        cmd2 = v;
        if (v == 0) { c2 = 0, busy2 = 0, rsp_armed = 0, t_c2_txend = t_c2_rxend = NEVER; break; }
        if (code == 6 && bits) {                     /* send a command: the shifter starts (the rise) */
            c2 = 1, c2_bits = bits, c2_words = (bits + 31) / 32, c2_got = 0;
            c2_sh_end = c2_free = now;
            busy2 = 1, edges |= 0x20, rsp_armed = 0, rsp_ready = 0, rsp_n = rsp_r = 0;
        } else if (code == 0 && bits) {              /* receive the response */
            rsp_armed = 1, rsp_bits = (int)bits;
            if (rsp_ready) t_c2_rxend = (rsp_t0 + bits * clk() > now) ? rsp_t0 + bits * clk() : now;
        }
        break;
    }
    case 0x470:                                      /* DATA2: the command's words */
        if (c2 == 1 && c2_got < c2_words) {
            uint32_t nb = c2_got ? 32 : (c2_bits % 32 ? c2_bits % 32 : 32);
            uint64_t st = now > c2_sh_end ? now : c2_sh_end;
            c2_tx[c2_got ? 1 : 0] = v;
            c2_free = st, c2_sh_end = st + nb * clk();
            if (++c2_got == c2_words) t_c2_txend = c2_sh_end;
        }
        break;
    case 0x464: {                                    /* CMD1: the data lines */
        uint32_t code = v >> 16 & 15, bits = v & 0xFFFF;
        cmd1 = v;
        if (v == 0) { if (c1 != 5) c1 = 0; t_d_end = NEVER; busy1 = 0; break; }
        if (code == 8) break;                        /* wait while the card is busy (FLASHMEDIASTATUS bit 2) */
        if (code == 4 || code == 0) {
            next_wait = code == 4;
            if (!bits) { if (c1 == 0 || c1 == 1) c1 = 1; break; }   /* wait for a start bit */
            if (c1 == 2) {                           /* the packet started: its length */
                c1 = 3, rx1_n = (bits + 31) / 32, pkt_r = 0, rx1_per = 8 * clk();
                rx_ready = pkt_t0 + rx1_per, rx_last = pkt_t0, rx_end_pending = 0;
                t_d_end = pkt_t0 + (uint64_t)(bits / 4) * clk();
                if (t_d_end < now) t_d_end = now;
            } else if (c1 == 6) {                    /* the CRC status bits (DAT0) */
                rx1_n = 1, pkt_r = 0, rx1_per = bits * clk();
                rx_ready = pkt_t0 + rx1_per, rx_last = pkt_t0, rx_end_pending = 0;
                t_d_end = pkt_t0 + rx1_per;
                if (t_d_end < now) t_d_end = now;
            } else if (c1 == 0) c1 = 1;
            break;
        }
        if (code == 6 && bits) {                     /* send a data packet */
            c1 = 4, tx_need = (bits + 31) / 32, tx_got = 0, tx_free = now;
            busy1 = 1, edges |= 0x02;
        }
        break;
    }
    case 0x46C:                                      /* DATA1: a word to send */
        if (c1 == 4 && tx_got < tx_need) {
            uint64_t st = now > tx_free ? now : tx_free;
            if (tx_got < 130) {
                tx_buf[4 * tx_got] = (uint8_t)(v >> 24), tx_buf[4 * tx_got + 1] = (uint8_t)(v >> 16);
                tx_buf[4 * tx_got + 2] = (uint8_t)(v >> 8), tx_buf[4 * tx_got + 3] = (uint8_t)v;
            }
            tx_free = st + (tx_got ? 8 : 1) * clk();
            if (++tx_got == tx_need) t_d_end = tx_free;
        }
        break;
    }
}

void sd_reset(void)
{
    t_c2_txend = t_c2_resp = t_c2_rxend = t_d_start = t_d_end = t_crc = NEVER;
    busy_end = 0;
    c1 = c2 = 0;
    c_state = 0;
}
