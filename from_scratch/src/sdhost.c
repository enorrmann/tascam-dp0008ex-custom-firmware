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
    /* like the stock 0xd338: SD 4-bit, receive on falling edge */
    FM_CFG = CFG_SD4 | CFG_RXFALL | CFG_CLK(div);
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

int sdh_init(void)
{
    uint32_t resp[4];
    int r, hcs = 0;
    uint32_t t0;

    memset(&sdh, 0, sizeof sdh);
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
    set_clock(2);                              /* fast, like stock after CMD3 */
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

/* One block with CMD17 (manual 13.5.7.2 with BLOCKCOUNT = 1). */
static int read_block(uint32_t lba, uint8_t *buf)
{
    uint32_t addr = sdh.sdhc ? lba : lba << 9;
    uint32_t w, resp_words = 2, data_words = (4096 + 64) / 32, got = 0;
    uint32_t t0;
    int data_armed = 0, resp_armed = 0, r;

    FM_INT = I_EDGES;                          /* no stale edges */
    FM_CMD1 = 0x440000;                        /* wait for read, 4-bit */
    r = send_cmd(17, addr, 0x46);
    if (r) return r;
    t0 = uptime_ms();
    while (resp_words || got < data_words) {
        uint32_t f = FM_INT;
        if (!resp_armed && (f & I_B2RISE)) {
            FM_INT = I_B2RISE;
            FM_CMD2 = 0x400000 | R_48;         /* receive status, drive CMD after */
            resp_armed = 1;
        }
        if (!data_armed && (f & I_B1RISE)) {
            FM_INT = I_B1RISE;
            FM_CMD1 = 0x400000 | (4096 + 64);  /* last (only) block, 4-bit */
            data_armed = 1;
        }
        if ((f & I_RX2) && resp_words) {
            (void)FM_DATA2;                    /* R1 (46 bits = 2 words), not checked */
            resp_words--;
        }
        if (f & I_RX1) {
            w = FM_DATA1;
            if (got < 128) {
                buf[4 * got]     = (uint8_t)(w >> 24);
                buf[4 * got + 1] = (uint8_t)(w >> 16);
                buf[4 * got + 2] = (uint8_t)(w >> 8);
                buf[4 * got + 3] = (uint8_t)w;
            }
            got++;
        }
        if (uptime_ms() - t0 > 300)
            return -50 - (int)(got > 0);
    }
    wait_int(I_B1FALL, 20);
    FM_INT = I_EDGES;
    if (!(FM_STAT & 1))
        return -60;                            /* data CRC error */
    return 0;
}

/*
 * One block with CMD24: manual 13.5.7.3 (BLOCKCOUNT = 1), with the response
 * and CRC-status handling of the stock writer 0xa001dc74.
 */
static int write_block(uint32_t lba, const uint8_t *buf)
{
    uint32_t addr = sdh.sdhc ? lba : lba << 9;
    uint32_t w[2], t0, crcst;
    int r, i;

    FM_INT = I_EDGES;
    r = send_cmd(24, addr, 0xc6);              /* write command, drive data after */
    if (r) return r;
    if (wait_int(I_B2RISE, 100)) return -70;   /* R1 coming */
    FM_CMD2 = R_48;
    for (i = 0; i < 2; i++) {
        if (wait_int(I_RX2, 50)) return -71;
        w[i] = FM_DATA2;
    }
    wait_int(I_B2FALL, 50);
    if (((w[0] >> 7) & 0x3f) != 24 || (r48_arg(w) & 0xfdf90000UL))
        return -72;                            /* wrong echo or error bits */

    /* write data, 4-bit, CRC by hw.  4164 bits = 4 (start nibble: the
     * first word, all zero, left-justified remainder) + 4096 data + 64 CRC,
     * i.e. 131 words: 0, 128 data words, 2 CRC slots (replaced by hw).
     * Exactly what the stock writer 0xa001dc74 does (clr.l DATA1 first).
     * v0.10: 4160 bits, no zero word -> data shifted, CRC status bad;
     * v0.11: 4164 bits, 130 words -> shifter waiting for one more (-74). */
    FM_CMD1 = 0x660000 | (4 + 4096 + 64);
    for (i = -1; i < 130; i++) {
        if (wait_int(I_TX1, 50)) return -73;
        if (i < 0)
            FM_DATA1 = 0;                      /* start nibble */
        else if (i < 128)
            FM_DATA1 = (uint32_t)buf[4 * i] << 24 | (uint32_t)buf[4 * i + 1] << 16 |
                       (uint32_t)buf[4 * i + 2] << 8 | buf[4 * i + 3];
        else
            FM_DATA1 = 0;                      /* CRC slots: replaced by hw */
    }
    if (wait_int(I_B1FALL, 100)) return -74;   /* packet sent */
    if (wait_int(I_B1RISE, 100)) return -75;   /* CRC status starts */
    FM_CMD1 = 3;
    if (wait_int(I_RX1, 50)) return -76;
    FM_INT = I_B1FALL;
    crcst = FM_DATA1 & 7;                      /* read before the busy command, */
    FM_CMD1 = 0x80000;                         /* as stock 0xa001dea4: wait busy */
    t0 = uptime_ms();
    while (FM_STAT & 4)
        if (uptime_ms() - t0 > 1000) { FM_CMD1 = 0; FM_CMD2 = 0; return -77; }
    FM_CMD1 = 0;
    FM_CMD2 = 0;
    if (crcst != 2) {
        klog("sdh: CRC status %x", (unsigned)crcst);
        return -78;                            /* card rejected the data */
    }
    return 0;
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

int sdh_write(uint32_t lba, uint32_t n, const uint8_t *buf)
{
    int r = 0;
    if (!sdh.ok)
        return -1;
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

int sdh_read(uint32_t lba, uint32_t n, uint8_t *buf)
{
    int r = 0, tries;
    if (!sdh.ok)
        return -1;
    clk_run();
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
    if (r) {
        sdh.err = r;
        klog("sdh: read %u err %d", (unsigned)lba - 1, r);
    }
    return r;
}
