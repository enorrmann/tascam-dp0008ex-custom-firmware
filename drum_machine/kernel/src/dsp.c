/*
 * Effects DSP start-up (second ColdFire, no RAM of its own).
 *
 * Before kboot hands over, the stock app_entry has already booted the DSP
 * with its small loader over the I2C-like port (FUN_0000a59c ->
 * FUN_0000efd0) and initialised the codec (FUN_0000e5e4, FUN_0000e150).
 * What is left is FUN_000092ec: send the two program parts over UART1 and
 * a start packet, then switch the UART to the faster divider.
 *
 * Packet (FUN_0000ec30): type (1 byte), length (4 bytes, big endian), data,
 * 16-bit sum of all previous bytes (big endian).  Before a packet the DSP
 * must not be busy (GPIO_READ bit 1, FUN_0000d2a8); it answers with edges
 * latched in GPIO_INT_STAT: bit 12 after a program packet (FUN_0000d1f8),
 * bit 1 after a command (FUN_0000d26c), bit 4 "program part accepted"
 * (FUN_0000d230).
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "dsp.h"

extern const uint8_t dsp_part0[], dsp_part0_end[], dsp_part1[], dsp_part1_end[];
extern const uint8_t dsp_own[], dsp_own_end[];

struct dsp_state dsp;

/* bytes the DSP sends back on UART1 (kept for the log) */
static void rx_keep(uint8_t b)
{
    if (dsp.rx_n < sizeof dsp.rx) dsp.rx[dsp.rx_n] = b;
    dsp.rx_n++;
}

void dsp_poll_rx(void)
{
    while (USR1 & USR_RXRDY)
        rx_keep(UTB1);
}

static void uart1_init(void)
{
    /* same as the stock FUN_ffe01090, then TX + RX enabled, no interrupts */
    UCR1 = 0x20;               /* reset receiver */
    UCR1 = 0x30;               /* reset transmitter */
    UCR1 = 0x10;               /* reset mode register pointer */
    UIMR1 = 0;
    USR1 = 0xdd;               /* UCSR: timer clock both ways */
    UMR1_1 = 0x13;             /* 8 bits, no parity */
    UMR1_1 = 0x07;             /* 1 stop bit */
    UBG1_1 = 0;
    UBG2_1 = 6;
    UCR1 = 0x05;               /* RX + TX enable */
}

static int put(uint8_t b)
{
    uint32_t spin = 200000;
    while (!(USR1 & USR_TXRDY))
        if (!--spin) return -1;
    UTB1 = b;
    dsp_poll_rx();
    return 0;
}

/* raw bytes to the DSP (second-stage loader of dsp_own.S) */
int dsp_send_raw(const uint8_t *d, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        if (put(d[i])) return -1;
    while (!(USR1 & USR_TXEMP))
        ;
    return 0;
}

/* wait for a GPIO_INT_STAT bit, clear it; 1 = seen */
static int wait_edge(uint32_t bit, uint32_t ms)
{
    uint32_t t0 = uptime_ms();
    do {
        if (GPIO_INT_STAT & bit) {
            GPIO_INT_STAT = bit;
            return 1;
        }
        dsp_poll_rx();
    } while (uptime_ms() - t0 < ms);
    return 0;
}

static int busy(void)        /* FUN_0000d2a8 */
{
    if (GPIO_READ & 2) {
        GPIO_INT_STAT = 2;
        return 1;
    }
    GPIO_INT_STAT = 0x200;
    return 0;
}

static int packet(uint8_t type, const uint8_t *d, uint32_t n)
{
    uint16_t sum = type;
    uint8_t h[5];
    uint32_t i, t0 = uptime_ms();
    while (busy())
        if (uptime_ms() - t0 > 1000) { klog("dsp: ocupado (tipo %d)", type); break; }
    h[0] = type;
    h[1] = (uint8_t)(n >> 24); h[2] = (uint8_t)(n >> 16); h[3] = (uint8_t)(n >> 8); h[4] = (uint8_t)n;
    for (i = 0; i < 5; i++) {
        if (i) sum += h[i];
        if (put(h[i])) return -1;
    }
    for (i = 0; i < n; i++) {
        sum += d[i];
        if (put(d[i])) return -1;
    }
    if (put((uint8_t)(sum >> 8)) || put((uint8_t)sum)) return -1;
    while (!(USR1 & USR_TXEMP))
        ;
    return 0;
}

/*
 * Command to the running DSP program: packet type 4, first byte = command
 * index (table 0x70ab00 in the DSP), then its arguments.  The DSP answers
 * with an edge on GPIO_INT_STAT bit 1 (FUN_0000d26c).
 * Known commands (DSP handlers):
 *   0 mode: 0 silence (start-up default), 1 straight through, 2..4 effects
 *   1 path A mute: 0 = open (gain ramps to 1.0), else muted
 *   9 path B mute: same
 *  37 write DSP memory: flag, length, address (4), data
 */
int dsp_command(const uint8_t *d, uint32_t n)
{
    int r, ack;
    uint32_t g0 = GPIO_READ, s0 = GPIO_INT_STAT, t0 = uptime_ms();
    GPIO_INT_STAT = 0x2;
    r = packet(4, d, n);
    if (r) return r;
    ack = wait_edge(0x2, 300);
    klog("cmd %d: ack %d %ums G %x>%x S %x", d[0], ack, (unsigned)(uptime_ms() - t0),
         (unsigned)(g0 & 0xffff), (unsigned)(GPIO_READ & 0xffff), (unsigned)(s0 & 0xffff));
    delay_ms(20);
    return ack ? 0 : 1;
}

void dsp_log_rx(const char *what)
{
    unsigned i, n = dsp.rx_n < sizeof dsp.rx ? dsp.rx_n : sizeof dsp.rx;
    char b[40];
    klog("%s: %u bytes", what, (unsigned)dsp.rx_n);
    for (i = 0; i < n; i += 12) {
        unsigned k, p = 0;
        for (k = i; k < n && k < i + 12; k++)
            p += (unsigned)snprintf(b + p, sizeof b - p, "%02x", dsp.rx[k]);
        klog(" %s", b);
    }
}

/* DSP oscillator level (cmd 20): on = 0.25 of full scale */
int dsp_osc(int on)
{
    uint8_t c[5] = { 20, on ? 0x20 : 0, 0, 0, 0 };
    dsp.osc = on;
    return dsp_command(c, 5);
}

/*
 * Own DSP program (dsp/dsp_own.S): sent as the loader's part 0, which the
 * loader runs as soon as it is in.  It routes the DSP's IIS1 receiver
 * (our mix) to its transmitter (codec DAC) in hardware and toggles a GPIO
 * line as a heartbeat (GPIO_INT_STAT bit 1 here).
 */
int dsp_start_own(void)
{
    uint32_t n = (uint32_t)(dsp_own_end - dsp_own), t0;
    dsp.int_en = GPIO_INT_EN;
    dsp.int_stat0 = GPIO_INT_STAT;
    uart1_init();
    GPIO_INT_STAT = 0x1000 | 0x10 | 0x2;
    t0 = uptime_ms();
    dsp.err = packet(0, dsp_own, n);
    dsp.ack[0] = wait_edge(0x1000, 1500);
    dsp.ms = uptime_ms() - t0;
    /* heartbeat: count edges for 500 ms */
    GPIO_INT_STAT = 0x2;
    dsp.beats = 0;
    t0 = uptime_ms();
    while (uptime_ms() - t0 < 500)
        if (GPIO_INT_STAT & 0x2) {
            GPIO_INT_STAT = 0x2;
            dsp.beats++;
        }
    dsp.started = !dsp.err && dsp.ack[0] && dsp.beats;
    klog("dsp propio: %u B err %d ack %d %ums latidos %u/500ms", (unsigned)n, dsp.err, dsp.ack[0],
         (unsigned)dsp.ms, (unsigned)dsp.beats);
    return dsp.started ? 0 : -1;
}

uint32_t dsp_heartbeats(void)
{
    if (GPIO_INT_STAT & 0x2) {
        GPIO_INT_STAT = 0x2;
        dsp.beats++;
    }
    return dsp.beats;
}

int dsp_start(void)
{
    uint32_t n0 = (uint32_t)(dsp_part0_end - dsp_part0), n1 = (uint32_t)(dsp_part1_end - dsp_part1);
    uint32_t t0 = uptime_ms();
    dsp.int_en = GPIO_INT_EN;
    dsp.int_stat0 = GPIO_INT_STAT;
    klog("dsp: INT_EN %08x STAT %08x", (unsigned)dsp.int_en, (unsigned)dsp.int_stat0);
    uart1_init();
    GPIO_INT_STAT = 0x1000 | 0x10 | 0x2;          /* forget old edges */

    dsp.err = packet(0, dsp_part0, n0);
    dsp.ack[0] = wait_edge(0x1000, 1500);
    dsp.ok[0] = wait_edge(0x10, 1500);
    if (!dsp.err) dsp.err = packet(1, dsp_part1, n1);
    dsp.ack[1] = wait_edge(0x1000, 1500);
    dsp.ok[1] = wait_edge(0x10, 1500);
    if (!dsp.err) dsp.err = packet(2, 0, 0);
    dsp.ack[2] = wait_edge(0x2, 1000);
    dsp.ok[2] = wait_edge(0x1000, 1000);
    UBG2_1 = 28;                                   /* FUN_0000d1e0 */
    dsp.ms = uptime_ms() - t0;
    dsp.started = !dsp.err && dsp.ok[2];
    if (!dsp.err) {
        /* mode 7 (DSP 0x700c50): IIS1 out = IIS1 in straight (no gains),
         * effect return = the DSP's own sine oscillator (tuner OSC, 0x701d34):
         * y = imp + 2c*y1 - y2, out = amp * y; cmd 19 = imp, c, start; cmd 20 = amp.
         * 440 Hz: c = cos(2pi 440/44100) = 0x7fbfa1f5, imp = 0.5 sin() = 0x04026e1e */
        static const uint8_t mode7[] = { 0, 7 }, open_a[] = { 1, 0 }, open_b[] = { 9, 0 };
        static const uint8_t osc[] = { 19, 0x04, 0x02, 0x6e, 0x1e, 0x7f, 0xbf, 0xa1, 0xf5, 0, 0, 0, 1 };
        /* when does the DSP stop answering?  ping (osc level 0, harmless)
         * every ~2 ms for 300 ms after "go" and log the answers */
        {
            static const uint8_t ping[] = { 20, 0, 0, 0, 0 };
            uint32_t t0 = uptime_ms(), last_ok = 0, n = 0, nok = 0, first_fail = 0;
            while (uptime_ms() - t0 < 300) {
                int r;
                GPIO_INT_STAT = 0x2;
                r = packet(4, ping, sizeof ping) == 0 && wait_edge(0x2, 5);
                n++;
                if (r) { nok++; last_ok = uptime_ms() - t0; }
                else if (!first_fail) first_fail = uptime_ms() - t0 + 1;
                delay_ms(2);
            }
            klog("dsp ping: %u/%u ok, ultimo ok %ums, 1a falla %ums", (unsigned)nok, (unsigned)n,
                 (unsigned)last_ok, (unsigned)(first_fail ? first_fail - 1 : 0));
        }
        dsp_osc(0);
        dsp_command(osc, sizeof osc);
        dsp.cmd[0] = (uint8_t)dsp_command(mode7, 2);

        dsp.cmd[1] = (uint8_t)dsp_command(open_a, 2);
        dsp.cmd[2] = (uint8_t)dsp_command(open_b, 2);
        /* Right after the boot commands (after the DSP ran its own IIS set-up,
         * which would overwrite this), while it still serves commands:
         * hardware bypass.  Command 37 writes DSP memory (flag, length,
         * address, data); the byte at DSP 0x80000012 is IIS1CONFIG bits
         * 15:8.  0x0c = TX FIFO reset, then 0x04 = TXSOURCE "IIS1 RcvData":
         * the DSP's transmitter to the codec DAC repeats what its receiver
         * gets from our IIS1, whatever its program does. */
        static const uint8_t rst[] = { 37, 0, 1, 0x80, 0x00, 0x00, 0x12, 0x0c };
        static const uint8_t byp[] = { 37, 0, 1, 0x80, 0x00, 0x00, 0x12, 0x04 };
        dsp.byp[0] = (uint8_t)dsp_command(rst, sizeof rst);
        dsp.byp[1] = (uint8_t)dsp_command(byp, sizeof byp);
        klog("dsp: bypass IIS1 %d %d (0 = ok)", dsp.byp[0], dsp.byp[1]);
        klog("dsp: cmd modo/A/B %d %d %d (0 = ok)", dsp.cmd[0], dsp.cmd[1], dsp.cmd[2]);
        delay_ms(200);
        dsp_poll_rx();
        dsp_log_rx("dsp rx");
    }
    klog("dsp: p0 %u/%u p1 %u/%u go %u/%u", dsp.ack[0], dsp.ok[0], dsp.ack[1], dsp.ok[1],
         dsp.ack[2], dsp.ok[2]);
    klog("dsp: err %d, %u ms, STAT %08x", dsp.err, (unsigned)dsp.ms, (unsigned)GPIO_INT_STAT);
    return dsp.started ? 0 : -1;
}
