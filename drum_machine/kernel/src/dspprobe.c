/*
 * "DSP probe" (system menu, kernel 1.07): measures what the docs only
 * assumed about the effects DSP.  The probe program (dsp/probe) is sent
 * over the UART link to dsp_own's second-stage loader; it reports back as
 * framed words on the audio return (DSP IIS2 -> main IIS3 -> PDIR2 ->
 * DMA1 -> audio_tap).  The main CPU takes part in three tests:
 *   T7  card idle for ~1.1 s, then read continuously for 1 s;
 *   T5  left-only test tone into the DSP, which must swap and halve it;
 *   T8  during T5, DAC fed by the DSP (IIS1 TX = IIS3 RX) for 3 s.
 * The whole report (full-length lines) is appended to /KERNEL.LOG.
 */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "kernel.h"
#include "audio.h"
#include "dsp.h"
#include "uikit.h"
#include "sys.h"
#include "ff.h"
#include "FreeRTOS.h"
#include "task.h"

extern const uint8_t dsp_probe[], dsp_probe_end[];

#define SYNC      0xA55A5AA5UL
#define TAP_WORDS 65536                 /* 1.48 s of return words */
#define SIG_ADDR  0x005F0000UL          /* free SDRAM between the pool and the kernel */
enum { M_HELLO = 1, M_REGS, M_CLOCK, M_EMAC, M_SRAM, M_T7BEG, M_T7, M_T5BEG, M_T5END,
       M_ANN, M_PRB, M_UART, M_T5PROG, M_DONE = 15 };

static char *rep;
static uint32_t rep_n, rep_max;
static void rp(const char *fmt, ...)
{
    va_list ap;
    int k;
    if (!rep || rep_n + 2 >= rep_max) return;
    va_start(ap, fmt);
    k = vsnprintf(rep + rep_n, rep_max - rep_n - 2, fmt, ap);
    va_end(ap);
    if (k < 0) return;
    rep_n += (uint32_t)k < rep_max - rep_n - 2 ? (uint32_t)k : rep_max - rep_n - 3;
    rep[rep_n++] = '\r';
    rep[rep_n++] = '\n';
}

/* ---- parser of the return words ---- */
static struct {
    int st, swap;
    uint32_t hdr, id, n, k, sum, w[64];
} ps;
static uint32_t sig[4], main0[4];
static uint32_t t5_peak_l, t5_peak_r, t5_words, t5_active;
static uint32_t last_msg_ms, last_id, last_ann, done, bad_sums, msgs;
static uint32_t tps;                    /* DSP ticks per second (T3) */
static uint32_t probe_t0, mt_n, mt_id[64], mt_ms[64];   /* 1.08: arrival time of each message */
static uint32_t t7_begin, t5_begin, t8_on, t8_err0, t8_err1, t8_err2, t8_state;

static volatile uintptr_t low_mem = 0;  /* main SDRAM 0x0 (volatile: no null-pointer folding) */
static uint32_t sw16(uint32_t w) { return (w << 16) | (w >> 16); }

static void handle(uint32_t id, const uint32_t *w, uint32_t n)
{
    uint32_t i;
    msgs++;
    last_msg_ms = uptime_ms();
    last_id = id;
    if (mt_n < 64) { mt_id[mt_n] = id; mt_ms[mt_n] = last_msg_ms - probe_t0; mt_n++; }
    switch (id) {
    case M_HELLO:
        rp("HELLO probe %08x, loader UART %d (0 = DSP UART0, 1 = UART1)", (unsigned)w[0], (int)w[1]);
        rp("  SYPCR %02x -> %02x after writing |0x04 (bus monitor)%s", (unsigned)w[2], (unsigned)w[3],
           w[3] & 4 ? ": ON" : ": not writable / off");
        rp("  RSR %02x MPARK %02x PLLCR %08x IMR %08x IPR %08x", (unsigned)w[4], (unsigned)w[5],
           (unsigned)w[6], (unsigned)w[7], (unsigned)w[8]);
        break;
    case M_REGS:
        for (i = 0; i < 4; i++)
            rp("  CS%u: CSAR %08x CSMR %08x CSCR %08x%s", (unsigned)i, (unsigned)w[3 * i],
               (unsigned)w[3 * i + 1], (unsigned)w[3 * i + 2], (w[3 * i + 1] & 1) ? " (valid)" : " (V=0: off)");
        rp("  SDRAM: DCR %08x DACR0 %08x DMR0 %08x%s", (unsigned)w[12], (unsigned)w[13], (unsigned)w[14],
           (w[14] & 1) ? " (DMR0 valid: SDRAM block enabled)" : " (DMR0 V=0: no SDRAM block)");
        rp("  GPIO  rd %08x out %08x en %08x fn %08x", (unsigned)w[15], (unsigned)w[16], (unsigned)w[17], (unsigned)w[18]);
        rp("  GPIO1 rd %08x out %08x en %08x fn %08x", (unsigned)w[19], (unsigned)w[20], (unsigned)w[21], (unsigned)w[22]);
        rp("  exceptions so far %u", (unsigned)w[23]);
        break;
    case M_CLOCK: {
        uint32_t bus = w[1] * 256;      /* ticks are bus clock / 256 over w[0] frames */
        tps = w[1];
        rp("T3 clock: %u frames (44100 = 1 s) in %u ticks of bus/256 -> bus %u.%02u MHz",
           (unsigned)w[0], (unsigned)w[1], (unsigned)(bus / 1000000), (unsigned)(bus / 10000 % 100));
        rp("  if CPU = 2 x bus: CPU %u.%02u MHz (doc guess 118.5); PLLCR %08x; max wait %u polls",
           (unsigned)(bus * 2 / 1000000), (unsigned)(bus * 2 / 10000 % 100), (unsigned)w[3], (unsigned)w[2]);
        if (w[1]) {
            /* 1M x (subq + bne) loop */
            uint32_t us = w[1] >= 1000 ? w[4] * 1000 / (w[1] / 1000) : 0;
            rp("  1M subq/bne loop: %u ticks = %u us (main CPU: ~23300 us at 139.9 MHz)", (unsigned)w[4], (unsigned)us);
        }
        break; }
    case M_EMAC: {
        rp("T4 EMAC: exceptions %u, mac.w 1234 x -567 = %d (expected -699678) %s", (unsigned)w[0],
           (int)w[1], (!w[0] && (int)w[1] == -699678) ? "OK" : "FAIL", (unsigned)w[2]);
        if (w[0]) rp("  exception format word %08x", (unsigned)w[2]);
        if (tps) {
            uint32_t k;
            static const char *const nm[] = { "400k mac.w", "400k muls.w", "400k subq/bne", "400k SRAM1 reads", "400k SRAM0 reads" };
            static const uint8_t ix[] = { 3, 5, 6, 7, 8 };
            for (k = 0; k < 5; k++)
                rp("  %-18s %7u ticks = %6u us", nm[k], (unsigned)w[ix[k]],
                   (unsigned)(tps >= 1000 ? w[ix[k]] * 1000 / (tps / 1000) : 0));
            rp("  (exceptions in the mac loop: %u)", (unsigned)w[4]);
        }
        break; }
    case M_SRAM:
        rp("T2 SRAM %08x-%08x (%u KB): pass1 bad %u, pass2 bad %u, first bad %08x, exceptions %u -> %s",
           (unsigned)w[0], (unsigned)w[1], (unsigned)((w[1] - w[0]) / 1024), (unsigned)w[2], (unsigned)w[3],
           (unsigned)w[4], (unsigned)w[5], (!w[2] && !w[3]) ? "OK" : "FAIL");
        break;
    case M_UART:
        if (n == 0) { rp("T6 UART DSP->main: DSP starts sending 32 bytes c0..df"); break; }
        rp("T6 UART: DSP used UART%d, sent %u, TX timeouts %u", (int)w[0], (unsigned)w[1], (unsigned)w[2]);
        break;
    case M_T7BEG:
        t7_begin = uptime_ms();
        rp("T7 SD watch: window 2.25 s; main CPU idle 0-1.1 s, reads the card 1.1-2.1 s");
        break;
    case M_T7: {
        static const char *const nm[] = { "GPIO_READ", "GPIO1_READ", "FM_CFG", "FM_STAT", "FM_INT" };
        for (i = 0; i < 5; i++)
            rp("  %-10s idle: toggled %08x x%u | card busy: toggled %08x x%u%s", nm[i], (unsigned)w[4 * i],
               (unsigned)w[4 * i + 1], (unsigned)w[4 * i + 2], (unsigned)w[4 * i + 3],
               (w[4 * i + 2] & ~w[4 * i]) ? "  <- bits only while the card is busy" : "");
        rp("  DSP GPIO_FUNCTION %08x", (unsigned)w[20]);
        break; }
    case M_T5BEG:
        t5_begin = uptime_ms();
        t5_active = 1;
        t5_peak_l = t5_peak_r = t5_words = 0;
        break;
    case M_T5PROG:
        rp("  T5 progress: frames %u, DSP ISTAT %08x, polls max %u, DSP TX timeouts %u (+%u ms)", (unsigned)w[0],
           (unsigned)w[1], (unsigned)w[2], (unsigned)w[3], (unsigned)(last_msg_ms - t5_begin));
        break;
    case M_T5END:
        t5_active = 0;
        rp("  T5 end after %u ms, DSP TX timeouts so far %u", (unsigned)(last_msg_ms - t5_begin), (unsigned)w[7]);
        rp("T5 DSP software processing (out L = in R/2, out R = in L/2), 6 s:");
        rp("  frames %u of 264600, polls per frame min %u max %u total %u", (unsigned)w[0], (unsigned)w[1],
           (unsigned)w[2], (unsigned)w[3]);
        rp("  DSP ISTAT %08x: IIS2 TX under/over %u, PDIR2 under/over %u", (unsigned)w[4], (unsigned)w[5], (unsigned)w[6]);
        rp("  return seen by the main CPU: %u words, peak L %04x R %04x (expected L ~0, R ~1fff)",
           (unsigned)t5_words, (unsigned)t5_peak_l, (unsigned)t5_peak_r);
        rp("  -> %s", (w[0] == 264600 && t5_peak_l < 0x100 && t5_peak_r > 0x1c00 && t5_peak_r < 0x2200) ? "OK" : "check");
        break;
    case M_ANN:
        last_ann = w[0];
        break;
    case M_PRB: {
        const char *what = "";
        if (w[0] == SIG_ADDR && !w[1])
            what = (w[3] == sig[0] && w[4] == sig[1] && w[5] == sig[2] && w[6] == sig[3])
                   ? "  <- MAIN SDRAM SIGNATURE: DSP SEES MAIN SDRAM" : "  (not the main CPU signature)";
        if (w[0] == 0 && !w[1])
            what = (w[3] == main0[0] && w[4] == main0[1]) ? "  <- same as main SDRAM 0x0" : "  (differs from main SDRAM 0x0)";
        rp("T1 %08x: %s, exc %u fmt %08x pc %08x, data %08x %08x %08x %08x%s", (unsigned)w[0],
           w[1] ? "FAULT" : "read ok", (unsigned)w[1], (unsigned)w[2], (unsigned)w[7], (unsigned)w[3],
           (unsigned)w[4], (unsigned)w[5], (unsigned)w[6], what);
        break; }
    case M_DONE:
        rp("DONE: DSP TX timeouts %u, exceptions total %u", (unsigned)w[0], (unsigned)w[1]);
        done = 1;
        break;
    default:
        rp("message id %u, %u words", (unsigned)id, (unsigned)n);
    }
}

static void feed(uint32_t w)
{
    if (ps.swap) w = sw16(w);
    switch (ps.st) {
    case 0:
        if (w == SYNC) { ps.st = 1; break; }
        if (sw16(w) == SYNC) { ps.swap = !ps.swap; ps.st = 1; rp("(return words have L/R swapped)"); break; }
        if (t5_active) {
            int32_t l = (int16_t)(w >> 16), r = (int16_t)w;
            if (l < 0) l = -l;
            if (r < 0) r = -r;
            if ((uint32_t)l > t5_peak_l) t5_peak_l = (uint32_t)l;
            if ((uint32_t)r > t5_peak_r) t5_peak_r = (uint32_t)r;
            t5_words++;
        }
        break;
    case 1:
        if ((w >> 24) != 0x5D || (w & 0xffff) > 64) { ps.st = 0; break; }
        ps.hdr = w; ps.id = (w >> 16) & 0xff; ps.n = w & 0xffff; ps.k = 0; ps.sum = w;
        ps.st = ps.n ? 2 : 3;
        break;
    case 2:
        ps.w[ps.k++] = w;
        ps.sum += w;
        if (ps.k == ps.n) ps.st = 3;
        break;
    case 3:
        ps.st = 0;
        if (w != ps.sum) { bad_sums++; break; }
        handle(ps.id, ps.w, ps.n);
        break;
    }
}

/* T7: read the card continuously for `ms` */
static uint32_t sd_burst(uint8_t *buf, uint32_t ms)
{
    uint32_t t0 = uptime_ms(), lba = fs_volbase() + 8192, blocks = 0;
    while (uptime_ms() - t0 < ms) {
        if (sd_read(lba, 128, buf)) break;
        blocks += 128;
    }
    return blocks;
}

void scr_dspprobe(void)
{
    uint32_t *tap = 0, rd = 0, t0, i, ui_ms = 0, uart_n = 0, uart_ok = 0, sd_blocks = 0, txe0;
    uint8_t *img = 0, *sdbuf = 0, uart_rx[64];
    uint32_t n = (uint32_t)(dsp_probe_end - dsp_probe);
    FIL f;
    UINT bw;

    if (!sys_storage_ok()) { ui_message("DSP probe", "Card not mounted", 0); return; }
    if (strcmp(audio_backend(), "dma")) { ui_message("DSP probe", "Audio DMA not running", 0); return; }
    rep_max = 24 * 1024;
    rep = pvPortMalloc(rep_max);
    tap = pvPortMalloc(TAP_WORDS * 4);
    img = pvPortMalloc(n + 16);
    sdbuf = pvPortMalloc(64 * 1024);
    if (!rep || !tap || !img || !sdbuf) {
        ui_message("DSP probe", "Out of memory", 0);
        goto out;
    }
    rep_n = 0;
    memset(&ps, 0, sizeof ps);
    done = msgs = bad_sums = last_id = last_ann = tps = mt_n = 0;
    t5_active = t7_begin = t5_begin = t8_state = 0;
    rp("---- DSP probe, %s %s ----", KERNEL_NAME, KERNEL_VERSION);

    /* signature in main SDRAM, and the main CPU's own words at 0x0 */
    t0 = cpu_us() ^ (uptime_ms() << 12) ^ 0x6b8b4567UL;
    sig[0] = t0; sig[1] = ~t0; sig[2] = t0 * 2654435761UL; sig[3] = t0 ^ 0x5a5a5a5aUL;
    for (i = 0; i < 4; i++) {
        REG32(SIG_ADDR + 4 * i) = sig[i];
        main0[i] = ((volatile uint32_t *)low_mem)[i];
    }
    rp("main: signature at %08x = %08x %08x %08x %08x; main 0x0 = %08x %08x", (unsigned)SIG_ADDR,
       (unsigned)sig[0], (unsigned)sig[1], (unsigned)sig[2], (unsigned)sig[3], (unsigned)main0[0], (unsigned)main0[1]);

    /* probe image with its configuration block (start.S, +0x10) */
    memcpy(img + 11, dsp_probe, n);
    {
        uint8_t *p = img + 11;
        uint32_t cfg[6] = { 0x50434647UL, sig[0], main0[0], main0[1], main0[2], main0[3] }, k;
        uint16_t sum = 0;
        for (k = 0; k < 6; k++) {
            p[0x10 + 4 * k] = (uint8_t)(cfg[k] >> 24); p[0x11 + 4 * k] = (uint8_t)(cfg[k] >> 16);
            p[0x12 + 4 * k] = (uint8_t)(cfg[k] >> 8);  p[0x13 + 4 * k] = (uint8_t)cfg[k];
        }
        img[0] = 0xa5; img[1] = 0x5a; img[2] = 0x4c;
        img[3] = (uint8_t)(n >> 24); img[4] = (uint8_t)(n >> 16); img[5] = (uint8_t)(n >> 8); img[6] = (uint8_t)n;
        img[7] = 0x00; img[8] = 0x70; img[9] = 0xb0; img[10] = 0x00;      /* DSP 0x70B000 */
        for (k = 0; k < n; k++) sum += p[k];
        img[11 + n] = (uint8_t)(sum >> 8);
        img[12 + n] = (uint8_t)sum;
    }

    ui_progress("DSP probe", "loading...", 0, 1);
    audio_tone_left_only = 1;
    audio_test_tone(60000);
    audio_tap(tap, TAP_WORDS);
    delay_ms(50);
    klog_uart_off = 1;                     /* nothing else on the link while the program goes */
    while (USR1 & USR_RXRDY) (void)UTB1;
    t0 = uptime_ms();
    probe_t0 = t0;
    i = (uint32_t)dsp_send_raw(img, n + 13);
    rp("main: sent %u bytes to the DSP loader in %u ms (%s)", (unsigned)(n + 13),
       (unsigned)(uptime_ms() - t0), i ? "UART error" : "ok");

    last_msg_ms = uptime_ms();
    txe0 = audio_txerr;
    for (;;) {
        uint32_t w = audio_tap_pos(), now = uptime_ms(), limit;
        if (w - rd > TAP_WORDS) { rp("main: tap overrun, %u words lost", (unsigned)(w - rd - TAP_WORDS)); rd = w - TAP_WORDS; }
        while (rd != w)
            feed(tap[rd++ & (TAP_WORDS - 1)]);
        while (USR1 & USR_RXRDY) {
            uint8_t b = UTB1;
            if (uart_n < sizeof uart_rx) uart_rx[uart_n] = b;
            if (b == (uint8_t)(0xc0 + uart_ok)) uart_ok++;
            uart_n++;
        }
        /* 1.09: read the clock after the messages: handle() stamps last_msg_ms /
         * t7_begin / t5_begin later than an earlier `now`, and the unsigned
         * difference then wrapped to ~4e9 ms (false "DSP silent" timeouts) */
        now = uptime_ms();
        if (done) break;
        /* T7: card busy in the second half of the DSP's window */
        if (t7_begin && now - t7_begin >= 1100) {
            ui_progress("DSP probe", "T7: reading the card", 1, 2);
            sd_blocks = sd_burst(sdbuf, 1000);
            rp("main: T7 read %u blocks (%u KB/s)", (unsigned)sd_blocks, (unsigned)(sd_blocks / 2));
            t7_begin = 0;
            last_msg_ms = uptime_ms();
            continue;
        }
        /* T8: DAC fed by the DSP for 3 s in the middle of T5 */
        if (t5_begin) {
            if (t8_state == 0 && now - t5_begin >= 1000) {
                t8_err0 = audio_txerr;
                audio_dac_from_dsp(1);
                t8_on = now;
                t8_state = 1;
            } else if (t8_state == 1 && now - t8_on >= 3000) {
                audio_dac_from_dsp(0);
                t8_err1 = audio_txerr;
                t8_state = 2;
            }
        }
        if (t5_active == 0 && t5_begin && t8_state == 2) {
            t8_err2 = audio_txerr;
            rp("T8 DAC = DSP output (IIS1 TX = IIS3 RX) for 3 s: main TX FIFO errors before %u, during %u, after %u",
               (unsigned)(t8_err0 - txe0), (unsigned)(t8_err1 - t8_err0), (unsigned)(t8_err2 - t8_err1));
            rp("  expected by ear: tone LEFT, then RIGHT and quieter for 3 s, then LEFT again");
            t5_begin = 0;
        }
        limit = t5_active ? 15000 : t7_begin ? 4000 : 3000;
        if (now - last_msg_ms > limit) {
            rp("main: DSP silent for %u ms after message %u (last announced address %08x)%s",
               (unsigned)limit, (unsigned)last_id, (unsigned)last_ann,
               last_id == M_ANN ? " -> the DSP hung reading that address" : "");
            if (t8_state == 1) audio_dac_from_dsp(0);
            break;
        }
        if (now - ui_ms >= 200) {           /* the LCD is slow: keep the UART polled */
            ui_ms = now;
            ui_progress("DSP probe", t8_state == 1 ? "T8: LISTEN (right?)" : t5_active ? "T5: processing" : "running...", msgs, 45);
        }
        delay_ms(1);
    }
    audio_dac_from_dsp(0);
    audio_tap(0, 1);
    audio_test_tone(0);
    audio_tone_left_only = 0;
    rp("T6 UART DSP->main: %u bytes received, %u in sequence c0..; first: %02x %02x %02x %02x -> %s",
       (unsigned)uart_n, (unsigned)uart_ok, uart_rx[0], uart_rx[1], uart_rx[2], uart_rx[3],
       uart_ok >= 28 ? "WORKS" : uart_n ? "partial / garbled" : "nothing arrived");
    rp("main: uptime at send %u ms, now %u ms; message arrivals (id@ms from send):", (unsigned)probe_t0, (unsigned)uptime_ms());
    for (i = 0; i < mt_n; i += 8) {
        uint32_t k;
        char ln[160];
        int o = 0;
        for (k = i; k < mt_n && k < i + 8; k++)
            o += snprintf(ln + o, sizeof ln - o, " %u@%u", (unsigned)mt_id[k], (unsigned)mt_ms[k]);
        rp(" %s", ln);
    }
    rp("main: %u messages, %u bad checksums, finished %s", (unsigned)msgs, (unsigned)bad_sums,
       done ? "normally" : "by timeout");
    klog_uart_off = 0;
    klog("dsp probe: %u msgs, %s", (unsigned)msgs, done ? "done" : "timeout");

    if (f_open(&f, "/KERNEL.LOG", FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
        f_write(&f, rep, rep_n, &bw);
        f_close(&f);
    }
    fs_log_append("/KERNEL.LOG");
    ui_message("DSP probe", done ? "Done" : "Stopped (timeout)", "Report in /KERNEL.LOG");
out:
    klog_uart_off = 0;
    vPortFree(rep); rep = 0;
    vPortFree(tap);
    vPortFree(img);
    vPortFree(sdbuf);
}
