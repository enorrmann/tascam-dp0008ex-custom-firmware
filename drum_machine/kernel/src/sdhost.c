/*
 * Own SD host driver for the MCF5249 "flash media" interface (SD mode).
 *
 * Written from the MCF5253 Reference Manual (same block as the 5249),
 * chapter 13.5 "Flash Media Interface", and cross-checked against the stock
 * driver in SRAM (0xa001d530):
 *
 *   FLASHMEDIACONFIG 0x460  [21:20] card type (11 = SD 4-bit), [19] receive
 *                           on falling edge, [17:16] STOPCLOCK (00 run,
 *                           01 frozen low), [15:8]/[7:0] clock high/low.
 *   FLASHMEDIACMD1   0x464  data line shifter:  [22] wide, [21] send CRC,
 *                           [19:16] code, [15:0] bit counter.
 *   FLASHMEDIACMD2   0x468  CMD line shifter:   [23] drive data after the
 *                           command, [22] drive CMD after the response,
 *                           [19:16] code, [15:0] bit counter.
 *   FLASHMEDIADATA1/2 0x46c/0x470  rx/tx buffers.  For N bits the first word
 *                           holds N % 32 bits (tx: left-justified, rx:
 *                           right-justified), the rest are full words.
 *   FLASHMEDIASTATUS 0x474  [0] CRC ok (data), [1] shift busy 1, [2] int 1,
 *                           [3] CRC ok 2, [4] shift busy 2, [5] int 2.
 *   FLASHMEDIAINTSTAT 0x47c [11] TX2 empty [10] RCV2 full [9] TX1 empty
 *                           [8] RCV1 full, [5]/[4] busy2 rise/fall,
 *                           [1]/[0] busy1 rise/fall (edge bits: write 1 to
 *                           clear).
 *
 * The 48-bit command is sent as 46 bits (the interface adds the start and
 * end bits), the CRC7 is computed here.  Responses come back as 46 bits
 * (R1/R3/R6/R7) or 134 bits (R2), without start/end bits.  Data CRC16 is
 * generated/checked by the hardware.
 */
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"

#define FM_CFG   REG32(MBAR2 + 0x460)
#define FM_CMD1  REG32(MBAR2 + 0x464)
#define FM_CMD2  REG32(MBAR2 + 0x468)
#define FM_DATA1 REG32(MBAR2 + 0x46c)
#define FM_DATA2 REG32(MBAR2 + 0x470)
#define FM_STAT  REG32(MBAR2 + 0x474)
#define FM_INT   REG32(MBAR2 + 0x47c)

#define I_TX2    0x800
#define I_RX2    0x400
#define I_TX1    0x200
#define I_RX1    0x100
#define I_B2RISE 0x020
#define I_B2FALL 0x010
#define I_B1RISE 0x002
#define I_B1FALL 0x001
#define I_EDGES  0x0ff

#define CFG_SD4      0x00300000UL   /* card type SD, 4-bit */
#define CFG_RXFALL   0x00080000UL
#define CFG_STOPLOW  0x00010000UL
#define CFG_CLK(n)   ((uint32_t)(n) << 8 | (uint32_t)(n))

#define R_NONE  0
#define R_48    46
#define R_136   134

struct sdh_info sdh;

/* Read set-up (sdh_set_mode); sdh_init restores the normal values:
 * CMD18 at 17.5 MHz, verified identical to CMD17 at 11.65 MHz by the 0.62
 * speed test (3.3-3.7 MB/s against 0.6 MB/s in 0.61).  Writes of several
 * blocks: CMD25 at 17.5 MHz (WRM_DIV), falling back to the verified CMD24
 * per block at 11.65 MHz (WR_DIV) after an error. */
#define RD_DIV 1                    /* 69.9 MHz / 4 = 17.5 MHz */
#define WR_DIV 2                    /* 69.9 MHz / 6 = 11.65 MHz: CMD24 (verified) */
#define WRM_DIV 1                   /* 17.5 MHz for CMD25 multi-block writes */
static int  rd_multi = 1;           /* CMD18 for more than one block */
static uint8_t clk_div = RD_DIV;    /* CLOCKCOUNT: SD clock = bus / (2 * (div + 1)) */
static int  rx_fall = 1;            /* sample data on the falling edge (stock) */
static uint8_t wrm_div = WRM_DIV;   /* CMD25 clock (35 MHz in High Speed) */
static int hs_on;                   /* card in High Speed, reads / writes at 35 MHz */

/* ---- helpers ---- */
static int wait_int(uint32_t mask, uint32_t ms)
{
    uint32_t t0 = uptime_ms(), spin = 0;
    for (;;) {
        if (FM_INT & mask) {
            FM_INT = mask;           /* clear the edge flag(s) */
            return 0;
        }
        if (++spin >= 200) {
            spin = 0;
            if (uptime_ms() - t0 > ms)
                return -1;
        }
    }
}

static void fm_abort(void)
{
    FM_CMD1 = 0;
    FM_CMD2 = 0;
    FM_INT = 0xffffffffUL;
}

static void clk_run(void)  { FM_CFG = (FM_CFG & ~0x30000UL); }
static void clk_stop(void) { FM_CFG = (FM_CFG & ~0x30000UL) | CFG_STOPLOW; }

static void set_clock(uint8_t div)
{
    /* like the stock 0xd338: SD 4-bit, receive on falling edge (rx_fall) */
    FM_CFG = CFG_SD4 | (rx_fall ? CFG_RXFALL : 0) | CFG_CLK(div);
}

static uint8_t crc7(const uint8_t *p, int n)
{
    uint8_t crc = 0;
    int i, b;
    for (i = 0; i < n; i++) {
        uint8_t d = p[i];
        for (b = 0; b < 8; b++) {
            crc <<= 1;
            if ((d ^ crc) & 0x80)
                crc ^= 0x09;
            d <<= 1;
        }
    }
    return crc & 0x7f;
}

/*
 * Send a command.  code2 = FLASHMEDIACMD2[23:16] for the command phase
 * (0x06 no data, 0x46 read data).  rbits = response length (0, 46, 134).
 * resp receives the response words (first one right-justified).
 * For read commands (code2 0x46) the response phase is handled by the
 * caller together with the data.
 */
static int send_cmd(uint8_t cmd, uint32_t arg, uint8_t code2)
{
    uint8_t f[5] = { (uint8_t)(0x40 | cmd), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16),
                     (uint8_t)(arg >> 8), (uint8_t)arg };
    uint8_t crc = crc7(f, 5);
    /* 48-bit frame without the start bit (bit 47) and the end bit (bit 0):
     * 46 bits = f[0] bits 6..0, f[1..4], crc7 */
    uint32_t hi = ((uint32_t)(f[0] & 0x7f) << 7) | (f[1] >> 1);           /* 14 bits */
    uint32_t lo = ((uint32_t)f[1] << 31) | ((uint32_t)f[2] << 23) | ((uint32_t)f[3] << 15) |
                  ((uint32_t)f[4] << 7) | crc;                             /* 32 bits */

    FM_CMD2 = ((uint32_t)code2 << 16) | 46;
    /* SHIFT_BUSY2 rises when the command phase starts: consume that edge
     * (stock 0xa001e1dc / 0xa001e0c8 do the same) so that the next rise
     * means "the card started its response" */
    wait_int(I_B2RISE, 5);
    if (wait_int(I_TX2, 50)) return -10;
    FM_DATA2 = hi << 18;                       /* 14 bits, left-justified */
    if (wait_int(I_TX2, 50)) return -11;
    FM_DATA2 = lo;
    if (wait_int(I_B2FALL, 50)) return -12;    /* command shifted out */
    return 0;
}

/* receive a response of rbits on the CMD line (non-data command) */
static int get_resp(int rbits, uint32_t *w, uint32_t ms)
{
    int n = (rbits + 31) / 32, i;
    if (wait_int(I_B2RISE, ms)) return -20;     /* card started answering */
    FM_CMD2 = (uint32_t)rbits;                  /* code 0x00: receive status */
    for (i = 0; i < n; i++) {
        if (wait_int(I_RX2, 50)) return -21;
        w[i] = FM_DATA2;
    }
    if (wait_int(I_B2FALL, 50)) return -22;
    return 0;
}

/* 46-bit response: w[0] = 14 bits (T, index, status[31:25]), w[1] = status[24:0], crc */
static uint32_t r48_arg(const uint32_t *w)
{
    return ((w[0] & 0x7f) << 25) | (w[1] >> 7);
}

/* 134-bit R2 -> 16 bytes register[127:0] (bit 0, the end bit, set to 1).
 * Stream: w0 = 6 bits, w1..w4 = 128 bits; stream bit i = register bit i+1. */
static void r136_reg(const uint32_t *w, uint8_t *reg)
{
    int i;
    uint32_t v[4];
    for (i = 0; i < 4; i++)
        v[i] = (w[i + 1] << 1) | (i < 3 ? w[i + 2] >> 31 : 1);
    for (i = 0; i < 16; i++)
        reg[i] = (uint8_t)(v[i / 4] >> (24 - 8 * (i % 4)));
}

static int cmd_r(uint8_t cmd, uint32_t arg, int rbits, uint32_t *out, uint32_t ms)
{
    uint32_t w[5];
    int r;
    FM_INT = I_EDGES;                          /* no stale edges */
    r = send_cmd(cmd, arg, 0x06);
    if (r) { fm_abort(); return r; }
    if (rbits == R_NONE)
        return 0;
    r = get_resp(rbits, w, ms);
    if (r) { fm_abort(); return r; }
    if (out) {
        if (rbits == R_48) {
            out[0] = r48_arg(w);
            out[1] = (w[0] >> 7) & 0x3f;        /* echoed command index */
        } else {
            r136_reg(w, (uint8_t *)out);
        }
    }
    return 0;
}

static int acmd(uint8_t cmd, uint32_t arg, int rbits, uint32_t *out)
{
    uint32_t r55[2];
    int r = cmd_r(55, (uint32_t)sdh.rca << 16, R_48, r55, 100);
    if (r) return r - 100;
    return cmd_r(cmd, arg, rbits, out, 100);
}

static int wait_tran(void)
{
    uint32_t t0 = uptime_ms(), st[2];
    do {
        if (cmd_r(13, (uint32_t)sdh.rca << 16, R_48, st, 100) == 0 && ((st[0] >> 9) & 15) == 4)
            return 0;
    } while (uptime_ms() - t0 < 500);
    return -30;
}

static uint32_t csd_bits(const uint8_t *csd, int hi, int lo)
{
    uint32_t v = 0;
    int b;
    for (b = hi; b >= lo; b--)
        v = (v << 1) | ((csd[15 - b / 8] >> (b % 8)) & 1);
    return v;
}

/* ---- public ---- */
void sdh_release(void)
{
    fm_abort();
    clk_stop();               /* stock FUN_0000d318: clock frozen low */
    sdh.ok = 0;
}

/* Leaving to the stock firmware (soft reset, no power cycle): finish any
 * programming (CMD13 until TRAN), then CMD0 at the slow init clock so the
 * card is back in idle at default speed, as after power-on; the stock
 * driver initialises it from there.  The card stays in High Speed / TRAN
 * otherwise.  Bounded: wait_tran gives up after 500 ms. */
int sdh_to_idle(void)
{
    int r = -1;
    fm_abort();
    if (sdh.ok) {
        set_clock(0x58);
        clk_run();
        r = wait_tran();
        cmd_r(0, 0, R_NONE, NULL, 10);
        delay_ms(2);
    }
    clk_stop();
    sdh.ok = 0;
    hs_on = 0;
    return r;
}

int sdh_init(void)
{
    uint32_t resp[4];
    int r, hcs = 0;
    uint32_t t0;

    memset(&sdh, 0, sizeof sdh);
    hs_on = 0;
    rd_multi = 1;
    clk_div = RD_DIV;
    rx_fall = 1;
    wrm_div = WRM_DIV;
    fm_abort();
    set_clock(0x58);                           /* slow, like stock init */
    clk_run();
    delay_ms(2);

#define STEP(s) do { sdh.step = (s); } while (0)
    STEP("CMD0");
    if ((r = cmd_r(0, 0, R_NONE, NULL, 10)) != 0) goto fail;
    delay_ms(2);
    STEP("CMD8");
    r = cmd_r(8, 0x1aa, R_48, resp, 100);
    if (r == 0 && (resp[0] & 0xfff) == 0x1aa)
        hcs = 1;
    klog("sdh: CMD8 r%d %03x", r, (unsigned)(resp[0] & 0xfff));
    STEP("ACMD41");
    t0 = uptime_ms();
    for (;;) {
        r = acmd(41, (hcs ? 0x40000000UL : 0) | 0x00fc0000UL, R_48, resp);
        if (r == 0 && (resp[0] & 0x80000000UL))
            break;
        if (uptime_ms() - t0 > 1500) { if (!r) r = -40; goto fail; }
        delay_ms(5);
    }
    sdh.ocr = resp[0];
    sdh.sdhc = (sdh.ocr >> 30) & 1;
    STEP("CMD2");
    if ((r = cmd_r(2, 0, R_136, (uint32_t *)sdh.cid, 100)) != 0) goto fail;
    STEP("CMD3");
    if ((r = cmd_r(3, 0, R_48, resp, 100)) != 0) goto fail;
    sdh.rca = (uint16_t)(resp[0] >> 16);
    STEP("CMD9");
    if ((r = cmd_r(9, (uint32_t)sdh.rca << 16, R_136, (uint32_t *)sdh.csd, 100)) != 0) goto fail;
    set_clock(WR_DIV);                         /* fast, like stock after CMD3 */
    clk_run();
    STEP("CMD7");
    if ((r = cmd_r(7, (uint32_t)sdh.rca << 16, R_48, resp, 100)) != 0) goto fail;
    if ((r = wait_tran()) != 0) goto fail;
    STEP("ACMD6");
    if ((r = acmd(6, 2, R_48, resp)) != 0) goto fail;     /* 4-bit bus */
    STEP("CMD16");
    if ((r = cmd_r(16, 512, R_48, resp, 100)) != 0) goto fail;

    if (csd_bits(sdh.csd, 127, 126) == 1)
        sdh.sectors = (csd_bits(sdh.csd, 69, 48) + 1) * 1024;
    else
        sdh.sectors = ((csd_bits(sdh.csd, 73, 62) + 1) << (csd_bits(sdh.csd, 49, 47) + 2))
                      << csd_bits(sdh.csd, 83, 80) >> 9;
    clk_stop();
    sdh.ok = 1;
    STEP("ok");
    klog("sdh: OCR %08x RCA %04x %u sect", (unsigned)sdh.ocr, sdh.rca, (unsigned)sdh.sectors);
    return 0;
fail:
    sdh.err = r;
    klog("sdh: %s fallo %d INT %03x ST %02x", sdh.step, r, (unsigned)(FM_INT & 0xfff),
         (unsigned)(FM_STAT & 0x3f));
    fm_abort();
    clk_stop();
    return r ? r : -1;
}

/*
 * Data read command (CMD17, CMD18, CMD6), MCF5253RM 13.5.7.2: n packets
 * of 'bits' data bits each (+ 64 CRC bits on the 4 lines), 4-bit bus.
 * Before the command the data shifter waits for a start bit (0x44); on
 * every SHIFTBUSY1 rise it is given the packet length, with "wait for the
 * next start bit" (0x44) except for the last packet (0x40).  The R1
 * response (CMD line) is read, not checked.  Data words are stored as
 * long words (the buffer may be unaligned: ColdFire splits the access,
 * UM Table 3-9).  No STOP command here (see read_multi).
 */
/* one data packet once the command response is done: arm the shifter on
 * SHIFTBUSY1 rise, take `words` words, keep the first `dwords`.  Tight
 * loop in SRAM, like push_packet(). */
struct sdh_rstat sdh_rs;
/* Receive loop for packets after the command response.  1.00 measured
 * (audio + panel paused): the generic loop in read_data() 72.7 us per
 * packet at 17.5 MHz / 66.7 at 35 MHz, while this simple loop in SRAM
 * stayed at ~121 us at any clock.  The same body is built in SRAM and in
 * SDRAM (I-cache) to find out whether the placement is what hurts. */
static int rx_loop = 3;             /* 0 generic loop, 2 simple in SDRAM, 1 / 3 SRAM -O2
                                     * (default: fastest in 1.01; 1.49 dropped the -Os
                                     * SRAM copy to free fast RAM) */
void sdh_set_fast_rx(int mode) { rx_loop = mode; }

/* 1: every received word has the bytes of its two 16-bit halves swapped
 * (little-endian int16 audio -> CPU order, on the way: no second pass) */
static int rx_swap;
void sdh_set_swap(int on) { rx_swap = on; }
#define SWAP16X2(v) ((((v) & 0x00ff00ffu) << 8) | (((v) >> 8) & 0x00ff00ffu))

static inline __attribute__((always_inline))
int pull_body_x(uint32_t *w, uint32_t words, uint32_t dwords, uint32_t cmd1, const int swap)
{
    uint32_t got = 0, spin = 0, t0 = uptime_ms();
    int armed = 0;
    while (got < words) {
        uint32_t f = FM_INT;
        if (!armed && (f & I_B1RISE)) {
            FM_INT = I_B1RISE;
            FM_CMD1 = cmd1;
            armed = 1;
        }
        if (f & I_RX1) {
            uint32_t v = FM_DATA1;
            if (got < dwords) w[got] = swap ? SWAP16X2(v) : v;
            got++;
        } else if (++spin >= 256) {
            spin = 0;
            if (uptime_ms() - t0 > 300) return -50 - (int)(got > 0);
        }
    }
    return 0;
}

#define pull_body(w, words, dwords, cmd1) pull_body_x(w, words, dwords, cmd1, 0)

__attribute__((noinline)) static int pull_sdram(uint32_t *w, uint32_t words, uint32_t dwords, uint32_t cmd1)
{
    return pull_body(w, words, dwords, cmd1);
}

/* the same in SRAM built with -O2: -Os reloads the arguments from the
 * stack (task stack in SDRAM, ~25 cycles a load) on every word */
SRAM_CODE __attribute__((optimize("O2")))
static int pull_sram_o2(uint32_t *w, uint32_t words, uint32_t dwords, uint32_t cmd1)
{
    return pull_body(w, words, dwords, cmd1);
}

__attribute__((section(KSEC(".sram.text")), noinline, optimize("O2")))   /* (k2.1) its own: a port that never swaps
                                                                            * (sdh_set_swap) drops it, LTO too */
static int pull_sram_o2_swap(uint32_t *w, uint32_t words, uint32_t dwords, uint32_t cmd1)
{
    return pull_body_x(w, words, dwords, cmd1, 1);
}

static int read_data(uint8_t cmd, uint32_t arg, uint32_t n, uint32_t bits, uint8_t *buf)
{
    const uint32_t words = (bits + 64) / 32, dwords = bits / 32;
    uint32_t resp_left = 2;
    int r, resp_armed = 0;

    FM_INT = I_EDGES;                          /* no stale edges */
    FM_CMD1 = 0x440000;                        /* wait for read, 4-bit */
    r = send_cmd(cmd, arg, 0x46);
    if (r) return r;
    while (n) {
        uint32_t *w = (uint32_t *)buf, got = 0, spin = 0, t0 = uptime_ms();
        int armed = 0;
        if (rx_loop && resp_armed && !resp_left) {      /* response done: simple loop */
            uint32_t tp0 = TEST_US();
            uint32_t c1 = (n == 1 ? 0x400000UL : 0x440000UL) | (bits + 64);
            r = rx_swap ? pull_sram_o2_swap(w, words, dwords, c1) :
                rx_loop == 1 ? pull_sram_o2(w, words, dwords, c1) :   /* 1.49: the -Os SRAM copy is gone */
                rx_loop == 2 ? pull_sdram(w, words, dwords, c1) : pull_sram_o2(w, words, dwords, c1);
            if (r) return r;
            wait_int(I_B1FALL, 20);
            sdh_rs.us_slow += TEST_US() - tp0;
            sdh_rs.slow++;
            if (!(FM_STAT & 1)) return -60;
            buf += bits / 8;
            n--;
            continue;
        }
        {
            uint32_t tp0 = TEST_US();
        while (got < words || resp_left) {
            uint32_t f = FM_INT;
            if (!resp_armed && (f & I_B2RISE)) {
                FM_INT = I_B2RISE;
                FM_CMD2 = 0x400000 | R_48;     /* receive status, drive CMD after */
                resp_armed = 1;
            }
            if ((f & I_RX2) && resp_left) {
                (void)FM_DATA2;
                resp_left--;
            }
            if (!armed && (f & I_B1RISE)) {
                FM_INT = I_B1RISE;
                FM_CMD1 = (n == 1 ? 0x400000UL : 0x440000UL) | (bits + 64);
                armed = 1;
            }
            if (f & I_RX1) {
                uint32_t v = FM_DATA1;
                if (got < dwords) w[got] = rx_swap ? SWAP16X2(v) : v;
                got++;
            }
            if (++spin >= 256) {
                spin = 0;
                if (uptime_ms() - t0 > 300)
                    return -50 - (int)(got > 0);
            }
        }
        wait_int(I_B1FALL, 20);
        sdh_rs.us_slow += TEST_US() - tp0;      /* whole packet, generic loop */
        sdh_rs.slow++;
        }
        if (!(FM_STAT & 1))
            return -60;                        /* data CRC error */
        buf += bits / 8;
        n--;
    }
    FM_INT = I_EDGES;
    return 0;
}

static int read_block(uint32_t lba, uint8_t *buf)
{
    return read_data(17, sdh.sdhc ? lba : lba << 9, 1, 4096, buf);
}

/* n blocks with one CMD18, then CMD12 (R1b: wait while DAT0 is busy) */
static int read_multi(uint32_t lba, uint32_t n, uint8_t *buf)
{
    uint32_t st[2], t0;
    int r = read_data(18, sdh.sdhc ? lba : lba << 9, n, 4096, buf), r2;
    r2 = cmd_r(12, 0, R_48, st, 100);
    FM_CMD1 = 0x80000;                         /* wait busy, as after a write */
    t0 = uptime_ms();
    while (FM_STAT & 4)
        if (uptime_ms() - t0 > 200) break;
    FM_CMD1 = 0;
    FM_INT = I_EDGES;
    return r ? r : (r2 ? r2 - 200 : 0);
}

void sdh_set_mode(int multi, int div, int rxfall)
{
    rd_multi = multi;
    clk_div = (uint8_t)div;
    rx_fall = rxfall;
    set_clock(clk_div);
    clk_stop();
}

/*
 * High Speed (SD Physical Layer spec, CMD6 "switch function"): argument
 * 0x80FFFFF1 = mode 1 (switch), function group 1 = function 1 (high
 * speed), other groups unchanged.  The card answers with a 512-bit status
 * on the data lines; bits 379:376 = the function group 1 now selected
 * (byte 16, upper nibble): 1 = high speed, 0xF = not possible.
 */
/* 512-bit CMD6 status: [511:496] max current (mA, 0 = error), [415:400]
 * functions supported in group 1 (bit 1 = high speed), [379:376] function
 * selected in group 1 (0xF = cannot), [375:368] data structure version.
 * Byte b holds bits 511-8b .. 504-8b, so [379:376] is the LOW nibble of
 * byte 16 (0.62-0.93 read the high nibble = group 2 and said "no HS"). */
static void log_cmd6(const char *what, const uint8_t *st)
{
    /* "CMD6 q|c mA <max current> sop <group 1 support> sel <selected> v<ver>" */
    klog("CMD6 %s mA%u sop%02x%02x sel%x v%u", what,
         (unsigned)(st[0] << 8 | st[1]), st[12], st[13], (unsigned)(st[16] & 15), st[17]);
}

/* High Speed for normal use: switch the card (CMD6) and run reads and
 * CMD25 writes at 35 MHz (CLOCKCOUNT 0).  Verified 0.94-1.01: reads on
 * both edges, 2 MB writes compared.  A failing read or write at 35 MHz
 * drops back to 17.5 MHz for good (logged). */
int sdh_hs_on(void) { return hs_on; }

int sdh_enable_hs(void)
{
    int r = sdh_high_speed();
    if (r) { klog("sdh: HS not available %d, 17.5 MHz", r); return r; }
    clk_div = 0;
    wrm_div = 0;
    hs_on = 1;
    klog("sdh: High Speed, 35 MHz");
    return 0;
}

static void hs_drop(const char *why)
{
    if (!hs_on) return;
    hs_on = 0;
    clk_div = RD_DIV;
    wrm_div = WRM_DIV;
    klog("sdh: %s error at 35 MHz -> 17.5 MHz", why);
}

int sdh_high_speed(void)
{
    uint8_t st[64] __attribute__((aligned(4)));
    int r;
    if (!sdh.ok) return -1;
    set_clock(clk_div);
    clk_run();
    /* query first (mode 0): what group 1 supports, nothing changes */
    r = read_data(6, 0x00FFFFF1UL, 1, 512, st);
    if (!r) log_cmd6("q", st);
    if (!r) r = read_data(6, 0x80FFFFF1UL, 1, 512, st);
    clk_stop();
    if (r) { fm_abort(); klog("sdh: CMD6 error %d", r); return r; }
    log_cmd6("c", st);
    return (st[16] & 15) == 1 ? 0 : -90;           /* bits 379:376 = byte 16, LOW nibble */
}

/*
 * Writes, MCF5253RM 13.5.7.3 "Write Multiple Data Blocks" (BLOCKCOUNT = 1
 * for CMD24), with the response and CRC-status handling of the stock
 * writer 0xa001dc74.  write_cmd() sends CMD24/CMD25 and checks the R1
 * echo; write_packet() sends one 512-byte packet, reads the CRC status
 * and waits while the card is busy.
 */
static int write_cmd(uint8_t cmd, uint32_t lba)
{
    uint32_t addr = sdh.sdhc ? lba : lba << 9;
    uint32_t w[2];
    int r, i;

    FM_INT = I_EDGES;
    r = send_cmd(cmd, addr, 0xc6);             /* write command, drive data after */
    if (r) return r;
    if (wait_int(I_B2RISE, 100)) return -70;   /* R1 coming */
    FM_CMD2 = R_48;
    for (i = 0; i < 2; i++) {
        if (wait_int(I_RX2, 50)) return -71;
        w[i] = FM_DATA2;
    }
    wait_int(I_B2FALL, 50);
    if (((w[0] >> 7) & 0x3f) != cmd || (r48_arg(w) & 0xfdf90000UL))
        return -72;                            /* wrong echo or error bits */
    return 0;
}

/* The 131 words of a 4-bit data packet: a zero word (start nibble), 128
 * data words, 2 CRC slots (replaced by the hardware): no call per word,
 * whole 32-bit loads (big-endian = the byte order on the wire; ColdFire
 * splits a misaligned load, UM Table 3-9).  0.92 measured 0.76 ms per
 * packet with a wait_int() call and four byte loads per word.  Built in
 * SRAM and in SDRAM (tx_loop) to compare the placement (see pull_body). */
static int tx_loop = 3;             /* 1 SRAM, 2 SDRAM, 3 SRAM -O2 (default: fastest in 1.01) */
void sdh_set_tx_loop(int mode) { tx_loop = mode; }

static inline __attribute__((always_inline)) int push_body(const uint8_t *buf)
{
    const uint32_t *w = (const uint32_t *)buf;
    uint32_t i = 0, spin = 0, t0 = uptime_ms();
    while (i < 131) {
        if (FM_INT & I_TX1) {                     /* TX1EMPTY: a level, nothing to clear */
            FM_DATA1 = (i == 0 || i > 128) ? 0 : w[i - 1];
            i++;
        } else if (++spin >= 256) {
            spin = 0;
            if (uptime_ms() - t0 > 50) return -73;
        }
    }
    return 0;
}

__attribute__((noinline)) static int push_sdram(const uint8_t *buf) { return push_body(buf); }
SRAM_CODE __attribute__((optimize("O2"))) static int push_sram_o2(const uint8_t *buf) { return push_body(buf); }

static int write_packet(const uint8_t *buf)
{
    uint32_t t0, crcst;
    int i;
    /* write data, 4-bit, CRC by hw.  4164 bits = 4 (start nibble: the
     * first word, all zero, left-justified remainder) + 4096 data + 64 CRC,
     * i.e. 131 words: 0, 128 data words, 2 CRC slots (replaced by hw).
     * Exactly what the stock writer 0xa001dc74 does (clr.l DATA1 first).
     * v0.10: 4160 bits, no zero word -> data shifted, CRC status bad;
     * v0.11: 4164 bits, 130 words -> shifter waiting for one more (-74). */
    sdh_ws.t = TEST_US();
    FM_CMD1 = 0x660000 | (4 + 4096 + 64);
    if ((i = tx_loop == 2 ? push_sdram(buf) : push_sram_o2(buf)) != 0)   /* 1, 3: SRAM -O2 */
        return i;
    if (wait_int(I_B1FALL, 100)) return -74;   /* packet sent */
    t0 = TEST_US();
    sdh_ws.us_data += t0 - sdh_ws.t;
    sdh_ws.t = t0;
    if (wait_int(I_B1RISE, 100)) return -75;   /* CRC status starts */
    FM_CMD1 = 3;
    if (wait_int(I_RX1, 50)) return -76;
    FM_INT = I_B1FALL;
    crcst = FM_DATA1 & 7;                      /* read before the busy command, */
    FM_CMD1 = 0x80000;                         /* as stock 0xa001dea4: wait busy */
    {
        uint32_t u = TEST_US();
        sdh_ws.us_crc += u - sdh_ws.t;
        sdh_ws.t = u;
    }
    t0 = uptime_ms();
    while (FM_STAT & 4)
        if (uptime_ms() - t0 > 1000) { FM_CMD1 = 0; return -77; }
    FM_CMD1 = 0;
    {
        uint32_t u = TEST_US(), b = u - sdh_ws.t;
        sdh_ws.us_busy += b;
        if (b > sdh_ws.busy_max) sdh_ws.busy_max = b;
        sdh_ws.t = u;
        sdh_ws.blocks++;
    }
    if (crcst != 2) {
        klog("sdh: CRC status %x", (unsigned)crcst);
        return -78;                            /* card rejected the data */
    }
    return 0;
}

static int write_block(uint32_t lba, const uint8_t *buf)
{
    int r = write_cmd(24, lba);
    if (r == 0) r = write_packet(buf);
    FM_CMD1 = 0;
    FM_CMD2 = 0;
    return r;
}

/* where multi-block write time goes (write test): microseconds */
struct sdh_wstat sdh_ws;

/* ACMD23 SET_WR_BLK_ERASE_COUNT before CMD25: the card may erase the n
 * blocks in advance (SD Physical Layer spec; a hint, CMD12 still ends the
 * write).  If the card refuses it, it is not sent again until reboot. */
static int wr_pre = 1, wr_pre_logged;

/* n blocks with one CMD25, then CMD12 (R1b: wait while DAT0 is busy).
 * The card buffers and programs them together: single CMD24 writes made
 * it program every 512 bytes (0.65: 247 KB/s). */
static int write_multi(uint32_t lba, uint32_t n, const uint8_t *buf)
{
    uint32_t st[2] = { 0, 0 }, t0;
    int r, r2;
    sdh_ws.t = TEST_US();
    sdh_ws.cmds++;
    if (wr_pre) {
        r = acmd(23, n & 0x7fffffUL, R_48, st);
        if (r || st[1] != 23 || (st[0] & 0xfdf90000UL)) {   /* st[0] = card status, st[1] = echo */
            wr_pre = 0;
            klog("sdh: ACMD23 err %d %08x %u: off", r, (unsigned)st[0], (unsigned)st[1]);
        } else if (!wr_pre_logged) {
            wr_pre_logged = 1;
            klog("sdh: ACMD23 ok (%u blocks)", (unsigned)n);
        }
    }
    t0 = TEST_US();
    sdh_ws.us_pre += t0 - sdh_ws.t;
    sdh_ws.t = t0;
    r = write_cmd(25, lba);
    t0 = TEST_US();
    sdh_ws.us_cmd += t0 - sdh_ws.t;
    sdh_ws.t = t0;
    while (r == 0 && n) {
        r = write_packet(buf);
        buf += 512;
        n--;
    }
    FM_CMD1 = 0;
    FM_CMD2 = 0;
    sdh_ws.t = TEST_US();
    r2 = cmd_r(12, 0, R_48, st, 100);          /* stop transmission */
    FM_CMD1 = 0x80000;                         /* wait busy (programming) */
    t0 = uptime_ms();
    while (FM_STAT & 4)
        if (uptime_ms() - t0 > 1000) { r2 = r2 ? r2 : -79; break; }
    FM_CMD1 = 0;
    FM_INT = I_EDGES;
    sdh_ws.us_stop += TEST_US() - sdh_ws.t;
    return r ? r : (r2 ? r2 - 200 : 0);
}

/* After a failed write the card may still be in "receive data" state and
 * ignore everything else: stop it (CMD12), wait for "tran", else re-init. */
int sdh_recover(void)
{
    uint32_t st[2];
    int r;
    fm_abort();
    clk_run();
    r = cmd_r(12, 0, R_48, st, 100);
    if (r == 0)
        r = wait_tran();
    klog("sdh: recover CMD12 %d", r);
    if (r) {
        r = sdh_init();
        klog("sdh: recover init %d", r);
    }
    clk_stop();
    return r;
}

/* Writes of several blocks use CMD25 at WRM_DIV; if that fails once, the
 * card is recovered, the same blocks are written again the verified way
 * (CMD24 per block at WR_DIV) and CMD25 stays off until the next boot. */
static int wr_multi = 1;

int sdh_write(uint32_t lba, uint32_t n, const uint8_t *buf)
{
    int r = 0;
    if (!sdh.ok)
        return -1;
    if (wr_multi && n > 1) {
        set_clock(wrm_div);
        clk_run();
        r = write_multi(lba, n, buf);
        clk_stop();
        if (r == 0)
            return 0;
        fm_abort();
        if (hs_on) {                           /* first: same write at 17.5 MHz */
            hs_drop("write");
            sdh_recover();
            set_clock(wrm_div);
            clk_run();
            r = write_multi(lba, n, buf);
            clk_stop();
            if (r == 0)
                return 0;
            fm_abort();
        }
        klog("sdh: CMD25 %u+%u err %d: CMD24 from now", (unsigned)lba, (unsigned)n, r);
        wr_multi = 0;
        sdh_recover();
        r = 0;
    }
    set_clock(WR_DIV);                         /* single blocks: verified set-up */
    clk_run();
    while (n && r == 0) {
        r = write_block(lba, buf);
        if (r) {
            fm_abort();
            break;
        }
        lba++;
        buf += 512;
        n--;
    }
    clk_stop();
    if (r) {
        sdh.err = r;
        klog("sdh: write %u err %d", (unsigned)lba, r);
        sdh_recover();
    }
    return r;
}

int sdh_write_multi_on(void) { return wr_multi + (wr_multi && wr_pre); }   /* 2 = CMD25 + ACMD23 */
void sdh_set_wdiv(int div) { wrm_div = (uint8_t)div; }
void sdh_write_defaults(void) { wr_multi = 1; wr_pre = 1; wrm_div = hs_on ? 0 : WRM_DIV; }
int sdh_set_preerase(int on) { int o = wr_pre; wr_pre = on; return o; }

int sdh_read(uint32_t lba, uint32_t n, uint8_t *buf)
{
    int r = 0, tries;
    uint32_t lba0 = lba, n0 = n;
    uint8_t *buf0 = buf;
    if (!sdh.ok)
        return -1;
    set_clock(clk_div);                        /* reads: current read set-up */
    clk_run();
    if (rd_multi && n > 1) {
        for (tries = 0; tries < 3; tries++) {
            r = read_multi(lba, n, buf);
            if (r == 0) break;
            fm_abort();
            delay_ms(1);
        }
        n = 0;
    }
    while (n && r == 0) {
        for (tries = 0; tries < 3; tries++) {
            r = read_block(lba, buf);
            if (r == 0) break;
            fm_abort();
            delay_ms(1);
        }
        lba++;
        buf += 512;
        n--;
    }
    clk_stop();
    if (r && hs_on) {                          /* once more at 17.5 MHz */
        hs_drop("read");
        return sdh_read(lba0, n0, buf0);
    }
    if (r) {
        sdh.err = r;
        klog("sdh: read %u err %d", (unsigned)lba, r);
    }
    return r;
}

/* ---------------------------------------------------------------- */
/* Diagnostics (MENU > SD DMA probe) */

/* CMD17 of one block with the data shifter armed as usual, but the CPU
 * never reads FLASHMEDIADATA1: whatever is set up to take the words (a
 * DMA channel under test) has to do it.  Waits up to `ms` for the packet
 * to end (SHIFTBUSY1 fall).  *drained = words the CPU had to take out of
 * DATA1 afterwards to finish the packet.  Returns 0 = packet ended by
 * itself, -1 = it stalled.  The caller re-initialises the card after. */
int sdh_probe_nodata(uint32_t lba, uint32_t ms, uint32_t *drained)
{
    uint32_t t0, resp_left = 2, n = 0;
    int r, resp_armed = 0, armed = 0, ended = 0;
    *drained = 0;
    if (!sdh.ok) return -2;
    set_clock(clk_div);
    clk_run();
    FM_INT = I_EDGES;
    FM_CMD1 = 0x440000;                        /* wait for read, 4-bit */
    r = send_cmd(17, sdh.sdhc ? lba : lba << 9, 0x46);
    if (r) { clk_stop(); return -3; }
    t0 = uptime_ms();
    while (uptime_ms() - t0 < ms) {
        uint32_t f = FM_INT;
        if (!resp_armed && (f & I_B2RISE)) {
            FM_INT = I_B2RISE;
            FM_CMD2 = 0x400000 | R_48;
            resp_armed = 1;
        }
        if ((f & I_RX2) && resp_left) { (void)FM_DATA2; resp_left--; }
        if (!armed && (f & I_B1RISE)) {
            FM_INT = I_B1RISE;
            FM_CMD1 = 0x400000UL | (4096 + 64);
            armed = 1;
        }
        if (armed && (f & I_B1FALL)) { ended = 1; break; }
    }
    if (!ended) {                              /* finish it by hand */
        t0 = uptime_ms();
        while (uptime_ms() - t0 < 50 && n < 200) {
            if (FM_INT & I_RX1) { (void)FM_DATA1; n++; }
            if (FM_INT & I_B1FALL) break;
        }
    }
    *drained = n;
    fm_abort();
    clk_stop();
    return ended ? 0 : -1;
}

/* ns per access of each kind: SRAM code, n accesses per run, the fastest
 * of `runs` runs (one without an interrupt in it); interrupts stay on
 * (cpu_us needs the tick) */
static uint32_t bench_loop(int kind, volatile uint32_t *a, uint32_t n)
{
    uint32_t t0 = cpu_us(), i, x = 0;
    for (i = 0; i < n; i++) {
        switch (kind) {
        case 0: break;
        case 1: x += *a; break;
        case 2: *a = 0; break;
        }
    }
    (void)x;
    return cpu_us() - t0;
}

void sdh_bench(void)
{
    static const struct { const char *name; int kind; uint32_t addr; } t[] = {
        { "loop", 0, 0 },
        { "rd FM_INT", 1, MBAR2 + 0x47c },
        { "rd FM_STAT", 1, MBAR2 + 0x474 },
        { "rd FM_DATA1", 1, MBAR2 + 0x46c },
        { "rd FM_CFG", 1, MBAR2 + 0x460 },
        { "wr FM_INT 0", 2, MBAR2 + 0x47c },
        { "rd GPIO", 1, MBAR2 + 0x000 },
        { "rd MBAR IPR", 1, MBAR + 0x040 },
        { "rd SDRAM", 1, 0 },
        { "wr SDRAM", 2, 0 },
        { "rd SRAM0", 1, 0xa0007f00 },
        { "rd SRAM1", 1, 0xa001f000 },
    };
    static volatile uint32_t sdram_word;
    const uint32_t n = 256, runs = 32;
    uint32_t base = 0, i, k;
    for (i = 0; i < sizeof t / sizeof t[0]; i++) {
        volatile uint32_t *a = t[i].addr ? (volatile uint32_t *)t[i].addr : &sdram_word;
        uint32_t best = 0xffffffffUL, ns;
        for (k = 0; k < runs; k++) {
            uint32_t us = bench_loop(t[i].kind, a, n);
            if (us < best) best = us;
        }
        if (i == 0) base = best;
        ns = i ? (best > base ? best - base : 0) * 1000 / n : best * 1000 / n;
        klog("bench %-12s %4u ns %3u cyc", t[i].name, (unsigned)ns, (unsigned)(ns * 140 / 1000));
    }
    klog("bench: n%u, 1 us step = %u ns/access", (unsigned)n, (unsigned)(1000 / n));
}
