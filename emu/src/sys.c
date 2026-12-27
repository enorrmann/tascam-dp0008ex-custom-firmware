/* SPDX-License-Identifier: MIT
 * emu: the MCF5249's peripherals as the DP-008EX uses them (sys.h). Register layouts: MCF5249 UM ch. 9 (SIM),
 * 12 (timers), 13 (UART), 14 (DMA), 16 (QSPI), 17 (audio), 9.4.2 (secondary interrupts); the board's wiring from
 * drum_machine/kernel (board.h, panel.c, lcd.c, audio.c). README.md says what is modelled and how. */
#include <stdlib.h>
#include <string.h>
#include "cf.h"
#include "sys.h"

uint64_t sys_tps = 1400000000ull;
uint64_t sys_next = ~0ull;
audio_sink_fn sys_audio_out;
audio_src_fn sys_audio_in;
FILE *sys_uart_log;
int sys_uart_echo;
uint32_t sys_audio_under, sys_audio_frames, sys_send_frames, sys_mute, sys_input_frames, sys_input_over;
uint16_t sys_leds;

static uint8_t r1[0x10000], r2[0x10000];      /* MBAR, MBAR2: the registers' bytes (big endian) */
static uint32_t getb(const uint8_t *r, uint32_t o, int s)
{
    uint32_t v = 0;
    int i;
    for (i = 0; i < s; i++) v = v << 8 | r[(o + (uint32_t)i) & 0xFFFFu];
    return v;
}
static void putb(uint8_t *r, uint32_t o, uint32_t v, int s)
{
    int i;
    for (i = s - 1; i >= 0; i--, v >>= 8) r[(o + (uint32_t)i) & 0xFFFFu] = (uint8_t)v;
}
#define HIT(o, s, reg, rs) ((o) < (uint32_t)(reg) + (uint32_t)(rs) && (uint32_t)(reg) < (o) + (uint32_t)(s))
#define M1(o, s) getb(r1, o, s)
#define M2(o, s) getb(r2, o, s)

/* ---------------------------------------------------------------- events */
enum { EV_FRAME, EV_T0, EV_T1, EV_QSPI, EV_FM, EV_JOG, NEV };
static uint64_t ev[NEV];
static void ev_recalc(void)
{
    int i;
    sys_next = ~0ull;
    for (i = 0; i < NEV; i++)
        if (ev[i] < sys_next) sys_next = ev[i];
}
void sys_schedule(uint64_t t) { if (t < ev[EV_FM]) ev[EV_FM] = t, ev_recalc(); }

/* ---------------------------------------------------------------- interrupts */
static uint32_t lvl_lo, vec_lo, vec7;          /* the best request below level 7, and level 7's vector */
static int nmi_armed, prev7, presented7;
static uint32_t ipr(void);
static uint32_t audio_stat(void);
void sys_irq_update(void)
{
    uint32_t p = ipr() & ~M1(0x044, 4), b, best = 0, bprio = 0, bvec = 0, l7 = 0, v7 = 0;
    int n;
    for (b = 8; b <= 18; b++) {                     /* the SIM: ICR level / priority, autovector or the module's */
        uint32_t icr, l, pr, v;
        if (!(p >> b & 1)) continue;
        icr = r1[0x4C + b - 8], l = icr >> 2 & 7, pr = icr & 3;
        if (!l) continue;
        if (icr & 0x80) v = 24 + l;
        else if (b >= IRQ_DMA0 && b <= IRQ_DMA3) v = r1[0x314 + 0x40 * (b - IRQ_DMA0)];
        else if (b == IRQ_UART0 || b == IRQ_UART1) v = r1[(b == IRQ_UART0 ? 0x1C0 : 0x200) + 0x30];
        else v = 15;
        if (l == 7) { if (!l7) l7 = 1, v7 = v; continue; }
        if (l > best || (l == best && pr > bprio)) best = l, bprio = pr, bvec = v;
    }
    {                                               /* the secondary controller: INTPRI level, INTBASE + n */
        uint64_t sp = (uint64_t)(audio_stat() & M2(0x094, 4)) | (uint64_t)(M2(0x0C0, 4) & M2(0x0C4, 4) & 0xFF) << 32;
        while (sp) {
            uint32_t l;
            n = __builtin_ctzll(sp);
            sp &= sp - 1;
            l = M2(0x140 + 4 * (uint32_t)(n / 8), 4) >> (4 * (n % 8)) & 7;
            if (!l) continue;
            if (l == 7) { if (!l7) l7 = 1, v7 = r2[0x16B] + (uint32_t)n; continue; }
            if (l > best) best = l, bprio = 0, bvec = r2[0x16B] + (uint32_t)n;
        }
    }
    lvl_lo = best, vec_lo = bvec, vec7 = v7;
    if (l7 && !prev7) nmi_armed = 1;                /* level 7 is edge triggered (UM §9.3) */
    prev7 = (int)l7;
}
void sys_irq_present(void)
{
    if (presented7 && cpu.ipl_pending == 0) nmi_armed = 0;   /* taken */
    presented7 = nmi_armed;
    if (nmi_armed) cpu.ipl_pending = 7, cpu.ipl_vector = vec7;
    else cpu.ipl_pending = lvl_lo, cpu.ipl_vector = vec_lo;
}

/* ---------------------------------------------------------------- timers (UM ch. 12) */
/* t0: when TCN was 0 (restart mode: the last restart); rb: free run, the start of the turn the next reference event
 * falls in (TCN goes on counting through the reference: t0 stays, chip EMUCAL tcn0_per_ms) */
typedef struct { uint32_t o; uint64_t t0, rb; uint8_t ter; } tmr_t;
static tmr_t tm[2] = {{0x140, 0, 0, 0}, {0x180, 0, 0, 0}};
static uint64_t tmr_period(tmr_t *t)                /* tenths per count; 0 = stopped */
{
    uint32_t tmr = M1(t->o, 2), clk = tmr >> 1 & 3;
    if (!(tmr & 1) || clk == 0 || clk == 3) return 0;
    return 20ull * ((tmr >> 8) + 1) * (clk == 2 ? 16 : 1);   /* the bus clock is the core's / 2 */
}
static uint32_t tmr_cycle(tmr_t *t)                 /* counts from 0 to the reference event and the restart */
{
    uint32_t trr = M1(t->o + 4, 2);
    return (M1(t->o, 2) & 8) ? trr + 1 : 0x10000;
}
static void tmr_sched(int i)
{
    tmr_t *t = &tm[i];
    uint64_t p = tmr_period(t);
    ev[EV_T0 + i] = p ? (M1(t->o, 2) & 8 ? t->t0 + p * tmr_cycle(t) : t->rb + p * (M1(t->o + 4, 2) + 1u)) : ~0ull;
}
static void tmr_event(int i)                        /* the reference reached */
{
    tmr_t *t = &tm[i];
    uint64_t p = tmr_period(t);
    t->ter |= 2;
    if (M1(t->o, 2) & 8) t->t0 += p * tmr_cycle(t);   /* restart */
    else t->rb += p * 0x10000u;                    /* free run: the next time round (TCN not reset) */
    tmr_sched(i);
}
static uint32_t tmr_tcn(tmr_t *t)
{
    uint64_t p = tmr_period(t);
    if (!p) return 0;
    return (uint32_t)((cpu.t - t->t0) / p) % tmr_cycle(t);
}

/* ---------------------------------------------------------------- UARTs (UM ch. 13): TX timed, RX from the DSP stub */
typedef struct { uint32_t o; uint64_t sh_end, hold_end; int hold; uint8_t rx[256]; int rx_r, rx_n; } uart_t;
static uart_t ua[2] = {{0x1C0, 0, 0, 0, {0}, 0, 0}, {0x200, 0, 0, 0, {0}, 0, 0}};
static void uart_settle(uart_t *u)
{
    if (u->hold && cpu.t >= u->sh_end) u->hold = 0, u->sh_end = u->hold_end;
}
static uint8_t uart_usr(uart_t *u)
{
    uart_settle(u);
    return (uint8_t)((u->rx_n ? 1 : 0) | (u->hold ? 0 : 4) | (!u->hold && cpu.t >= u->sh_end ? 8 : 0));
}
static uint8_t uart_uisr(uart_t *u) { uint8_t s = uart_usr(u); return (uint8_t)((s & 4 ? 1 : 0) | (s & 1 ? 2 : 0)); }
static void dsp_byte(uint8_t b);
static void uart_line(uint8_t b);
static void uart_tx(uart_t *u, uint8_t b)
{
    uint64_t bt = 10ull * 32 * (M1(u->o + 0x18, 1) << 8 | M1(u->o + 0x1C, 1)) * 20;   /* 10 bits at bus / (32 div) */
    uart_settle(u);
    if (cpu.t >= u->sh_end) u->sh_end = cpu.t + bt;
    else if (!u->hold) u->hold = 1, u->hold_end = u->sh_end + bt;
    else u->hold_end += bt;                          /* (written while not ready: overrun on the chip) */
    if (u == &ua[0]) {
        dsp_byte(b);
        uart_line(b);
    }
}

/* UART0 carries klog's lines ("[   s.ms] text\r\n") and the DSP's program (the same port, dsp.c): a line goes
 * to the log from its last "[ <digits>.<3 digits>] ", the binary before it is dropped */
static char uline[512];
static int ulen;
static void uart_line(uint8_t b)
{
    int i, start = -1;
    if (b != '\n') {
        if (ulen == (int)sizeof uline - 1) memmove(uline, uline + 256, (size_t)(ulen -= 256));   /* (binary: the tail) */
        uline[ulen++] = (char)b;
        return;
    }
    uline[ulen] = 0;
    for (i = ulen - 1; i >= 0; i--) {
        int k = i + 1, d = 0;
        if (uline[i] != '[') continue;
        while (k < ulen && uline[k] == ' ') k++;
        while (k < ulen && uline[k] >= '0' && uline[k] <= '9') k++, d++;
        if (d && k + 4 < ulen && uline[k] == '.' && uline[k + 4] == ']') { start = i; break; }
    }
    if (start >= 0 && sys_uart_log) {
        char *e = uline + ulen;
        while (e > uline + start && (e[-1] == '\r' || e[-1] == ' ')) e--;
        *e = 0;
        if (getenv("EMU_KTIME")) fprintf(sys_uart_log, "%s @%.3f\n", uline + start, (double)cpu.t / (double)sys_tps);
        else fprintf(sys_uart_log, "%s\n", uline + start);
        if (sys_uart_echo) fprintf(stderr, "%s\n", uline + start);
    }
    ulen = 0;
}

/* ---------------------------------------------------------------- the DSP link (README.md): not emulated. With
 * sys_dsp_ack (dp8 -D) its handshakes are answered as drum_machine/kernel/src/dsp.c describes them: GPIO_INT_STAT
 * bit 4 when its boot loader is started over IIC2 (the stock FUN_0000efd0's 0x55 command), bit 12 + bit 4 after a
 * program packet on UART0, bit 1 after a command packet (type 4). Packet: type, length (4, big endian), data, sum (2).
 * Our own program (dsp_own.S, 0x20d8 bytes): a heartbeat on bit 1.  Its second-stage loader (A5 5A 4C, length, address, data, sum): the effects runtime of a CHECK=1 build
 * says its EMAC check found nothing ('C' 0 FF, eight times; the check itself runs on out/dspbench). */
int sys_dsp_ack;
static int dsp_st, dsp_type, dsp_iic_cmd;
static uint32_t dsp_len, dsp_got;
static int dsp_own_up;                              /* dsp_own.S runs: its heartbeat, a GPIO edge */
static void dsp_edge(uint32_t bits) { putb(r2, 0x0C0, M2(0x0C0, 4) | bits, 4); }
static uint32_t dsp2_w, dsp2_n, dsp2_len;
static void dsp2_byte(uint8_t b)
{
    int i;
    if (!dsp2_n) {
        dsp2_w = (dsp2_w << 8 | b) & 0xffffff;
        if (dsp2_w == 0xa55a4c) dsp2_n = 1, dsp2_len = 0;
        return;
    }
    if (dsp2_n <= 4) dsp2_len = dsp2_len << 8 | b;
    if (++dsp2_n < 11 + dsp2_len || dsp2_n < 11) return;   /* length 4, address 4, data, sum 2 */
    dsp2_n = dsp2_w = 0;
    for (i = 0; i < 24 && ua[0].rx_n < 256; i++)
        ua[0].rx[(ua[0].rx_r + ua[0].rx_n++) & 255] = (uint8_t)(i % 3 == 0 ? 'C' : i % 3 == 1 ? 0 : 0xff);
}
static void dsp_byte(uint8_t b)
{
    if (!sys_dsp_ack) return;
    dsp2_byte(b);
    switch (dsp_st) {
    case 0: if (b <= 4) dsp_type = b, dsp_len = 0, dsp_got = 0, dsp_st = 1; return;
    case 1: case 2: case 3: case 4:
        dsp_len = dsp_len << 8 | b;
        dsp_st++;
        if (dsp_st == 5 && (dsp_len == 0 || dsp_len > (1u << 20))) dsp_st = dsp_len ? 0 : 6;
        return;
    case 5: if (++dsp_got == dsp_len) dsp_st = 6; return;
    case 6: dsp_st = 7; return;
    case 7:
        dsp_st = 0;
        dsp_edge(dsp_type == 4 ? 0x2u : 0x1010u);
        if (dsp_type == 0 && dsp_len == 0x20d8) dsp_own_up = 1;
        sys_irq_update();
        return;
    }
}
static void dsp_reset(void)                         /* GPIO_OUT bit 5 = 0: a soft reset (hw_reboot_stock) goes by here */
{
    dsp_st = dsp_iic_cmd = dsp_own_up = 0;
    dsp2_w = dsp2_n = dsp2_len = 0;
}
static void dsp_iic(uint8_t b, int stop)            /* IIC2: the loader's start command */
{
    if (!sys_dsp_ack) return;
    if (!stop) { if (b == 0x55) dsp_iic_cmd = 1; return; }
    if (dsp_iic_cmd) dsp_iic_cmd = 0, dsp_edge(0x10);
}

/* ---------------------------------------------------------------- audio (UM ch. 17): 44 100 frames a second */
#define P3N 8        /* PDOR3 FIFO (IIS1 TX), frames */
#define P1N 8        /* PDOR1 (IIS2 TX: the effect send) */
#define D2N 8        /* PDIR2 (IIS3 RX: the DSP's return) */
#define D1N 6        /* PDIR1 (IIS1 RX: the codec's ADC): the UM's 6 frames, left and right read apart */
static uint32_t p3[P3N], p1[P1N], d2[D2N];
static int p3_r, p3_n, p1_r, p1_n, d2_r, d2_n, p3_started, p1_started;
static uint32_t p1_l;
static uint32_t d1[2][D1N];                         /* [0] left, [1] right, as the registers show them */
static int d1_r[2], d1_n[2];
static uint32_t a_sticky;                           /* INTERRUPTSTAT's latched bits */
static uint64_t fk;                                 /* frames since the start */
static void dma_requests(void);
static uint32_t audio_stat(void)
{
    uint32_t s = a_sticky;
    if (p1_n == 0) s |= 1u << 3;                    /* IIS2 TX empty */
    if (p3_n <= P3N - 4) s |= 1u << 4;              /* IIS1 TX (PDOR3) room for a line */
    if (d2_n) s |= 1u << 1;                         /* PDIR2 full */
    {                                               /* PDIR1 full: DataInControl 7:6 = 1, 2, 3 or 6 frames in */
        static const uint8_t need[4] = {1, 2, 3, 6};
        int n = d1_n[0] < d1_n[1] ? d1_n[0] : d1_n[1];
        if (n >= need[M2(0x030, 4) >> 6 & 3]) s |= 1u;
    }
    return s;
}
/* PDIR1, PDIR3's word (UM Table 17-26): ~s s, then the 20-bit sample in bits 29:10 */
static uint32_t pdir_word(int16_t v)
{
    uint32_t s = v < 0;
    return (s ^ 1u) << 31 | s << 30 | ((uint32_t)(uint16_t)v << 14);
}
/* IIS1 RX: a frame from the codec's ADC.  PDIR1's source is DataInControl 12, 2:0 = 0100 (iis1RcvData); bit 10: reads
 * as zero; bit 8 held: in reset */
/* the codec (PCM3793A / 94A), what its ADC needs: 0x51 (5:4 L, R muted, so out of reset), 0x52 (1:0 R, L up), 0x4A (0
 * VCOM), 0x54 (0: slave), 0x55 (7 reset).  From the stock set-up's values; EMU_CODEC="51=30,52=0": others, a set-up gone wrong */
static uint8_t codec[128];
static uint32_t codec_n;
static uint64_t codec_vdown;                         /* when VCOM went down (0x4A bit 0) */
static void codec_poke(const char *e)
{
    unsigned a, v;
    for (; e && sscanf(e, "%x=%x", &a, &v) == 2; e = strchr(e, ',') ? strchr(e, ',') + 1 : 0) codec[a & 127] = (uint8_t)v;
}
static void codec_init(void)
{
    static const uint8_t R[][2] = { { 0x48, 3 }, { 0x4a, 3 }, { 0x51, 0 }, { 0x52, 0x3f }, { 0x57, 0x11 }, { 0x4f, 12 }, { 0x50, 12 }, { 0x49, 0xff } };
    size_t i;
    for (i = 0; i < sizeof R / sizeof R[0]; i++) codec[R[i][0]] = R[i][1];
    codec_poke(getenv("EMU_CODEC"));
    codec_n = 1;
}
void sys_codec(const char *e)              /* (dp8 -i "T codec 51=30") */
{
    if (!codec_n) codec_init();
    codec_poke(e);
}
static void codec_write(const uint8_t *b, int n)     /* a register, then its value(s) */
{
    int i;
    if (!codec_n) codec_init();
    for (i = 1; i < n; i++) {
        uint8_t a = (b[0] + i - 1) & 127;
        if (a == 0x4a && (codec[a] & 1) && !(b[i] & 1)) codec_vdown = cpu.t;
        if (a == 0x55 && (b[i] & 0x80)) memset(codec, 0, sizeof codec), codec[0x51] = 0x30;
        else codec[a] = b[i];
        if (getenv("EMU_CODEC")) fprintf(stderr, "codec %.3f: %02x = %02x\n", (double)cpu.t / (sys_tps ? sys_tps : 1), a, b[i]);
    }
}
/* the power latch let go (GPIO1_OUT bit 17): was the codec down (0x48, 0x49, 0x4A, 0x52: 0), and VCOM for how long */
static void codec_power_off(void)
{
    if (!codec_n) codec_init();
    fprintf(stderr, "latch released: codec %s (48=%02x 49=%02x 4a=%02x 52=%02x), VCOM down %u ms\n",
            codec[0x48] | codec[0x49] | codec[0x4a] | codec[0x52] ? "UP" : "down", codec[0x48], codec[0x49], codec[0x4a], codec[0x52],
            codec[0x4a] & 1 ? 0u : (unsigned)((double)(cpu.t - codec_vdown) * 1000.0 / (double)(sys_tps ? sys_tps : 1)));
}
static void input_frame(int16_t l, int16_t r)
{
    uint32_t dic = M2(0x030, 4), up[2];
    int c;
    if (!codec_n) codec_init();
    up[0] = (codec[0x4a] & 1) && !codec[0x54] && (codec[0x52] & 1) && !(codec[0x51] & 0x20);
    up[1] = (codec[0x4a] & 1) && !codec[0x54] && (codec[0x52] & 2) && !(codec[0x51] & 0x10);
    if ((dic & 0x1007) != 4 || (dic & 0x100)) return;
    if (dic & 0x400) l = r = 0;
    if (d1_n[0] == D1N || d1_n[1] == D1N) {         /* full: the frame is lost, both sides (17.4.4 keeps them in step) */
        a_sticky |= 1u << 12;
        sys_input_over++;
        return;
    }
    for (c = 0; c < 2; c++) d1[c][(d1_r[c] + d1_n[c]++) % D1N] = up[c] ? pdir_word(c ? r : l) | 1u << 10 : pdir_word(0);   /* (the last of its 20 bits: an ADC is never still) */
    sys_input_frames++;
}
static uint32_t pdir1_rd(int c)
{
    uint32_t v = 0;
    if (d1_n[c]) v = d1[c][d1_r[c]], d1_r[c] = (d1_r[c] + 1) % D1N, d1_n[c]--;
    else a_sticky |= 1u << 12;                      /* underrun: the same flag (UM: PDIR1 under / overrun) */
    return v;
}
static void audio_frame(void)
{
    int16_t l = 0, r = 0;
    fk++;
    if (dsp_own_up && !(fk & 4095)) dsp_edge(0x2);
    ev[EV_FRAME] = (fk + 1) * sys_tps / 44100u;
    if (p3_n) {
        uint32_t v = p3[p3_r];
        p3_r = (p3_r + 1) % P3N, p3_n--;
        l = (int16_t)(v >> 16), r = (int16_t)v;
    } else if (p3_started) sys_audio_under++, a_sticky |= 1u << 31;
    sys_mute = (M2(0x004, 4) >> 7) & 1;            /* GPIO7: the codec output muted (board.h AUDIO_MUTE_BIT) */
    if (sys_audio_out) sys_audio_out(sys_mute ? 0 : l, sys_mute ? 0 : r);
    sys_audio_frames++;
    {
        int16_t il = 0, ir = 0;
        if (sys_audio_in) sys_audio_in(sys_mute ? 0 : l, sys_mute ? 0 : r, &il, &ir);
        input_frame(il, ir);
    }
    if (p1_n) p1_r = (p1_r + 1) % P1N, p1_n--, sys_send_frames++;
    else if (p1_started && (M2(0x094, 4) & 8)) a_sticky |= 1u << 29;
    if (M2(0x018, 4) && d2_n < D2N) d2[(d2_r + d2_n++) % D2N] = 0;   /* IIS3 RX: the DSP returns silence */
    else if (M2(0x018, 4)) a_sticky |= 1u << 10;
    dma_requests();
}
static void audio_wr(uint32_t o, uint32_t v)
{
    if (o >= 0x34 && o < 0x44) p1_l = v;            /* PDOR1 L */
    else if (o >= 0x44 && o < 0x54) {               /* PDOR1 R: a frame */
        if (p1_n < P1N) p1[(p1_r + p1_n++) % P1N] = (p1_l & 0xFFFF0000u) | (v >> 16 & 0xFFFF);
        else a_sticky |= 1u << 29;
        p1_started = 1;
    } else if (o >= 0x74 && o < 0x84) {             /* PDOR3: L[31:16] R[15:0] */
        if (p3_n < P3N) p3[(p3_r + p3_n++) % P3N] = v;
        else a_sticky |= 1u << 31;
        p3_started = 1;
    }
}
static uint32_t pdir2_rd(void)
{
    uint32_t v = 0;
    if (d2_n) v = d2[d2_r], d2_r = (d2_r + 1) % D2N, d2_n--;
    else a_sticky |= 1u << 10;
    return v;
}

/* ---------------------------------------------------------------- DMA (UM ch. 14) */
static uint32_t bcr_get(int ch)
{
    uint32_t o = 0x30C + 0x40u * (uint32_t)ch;
    return (r1[0x00C] & 1) ? M1(o, 4) & 0xFFFFFF : M1(o, 2);
}
static void bcr_set(int ch, uint32_t v)
{
    uint32_t o = 0x30C + 0x40u * (uint32_t)ch;
    if (r1[0x00C] & 1) putb(r1, o, (M1(o, 4) & 0xFF000000u) | (v & 0xFFFFFF), 4);
    else putb(r1, o, v & 0xFFFF, 2);
}
static uint32_t io_rd_int(uint32_t a, int s);
static void io_wr_int(uint32_t a, uint32_t v, int s);
static uint32_t bus_rd(uint32_t a, int s)
{
    if ((a & 0xFFFF0000u) == MBAR_BASE || (a & 0xFFFF0000u) == MBAR2_BASE) return io_rd_int(a, s);
    return mem_peek(a, s);
}
static void bus_wr(uint32_t a, uint32_t v, int s)
{
    if ((a & 0xFFFF0000u) == MBAR_BASE || (a & 0xFFFF0000u) == MBAR2_BASE) io_wr_int(a, v, s);
    else mem_poke(a, v, s);
}
static void dma_xfer(int ch)                         /* one transfer: the larger of the source and destination sizes */
{
    static const int SZ[4] = {4, 1, 2, 16};
    uint32_t o = 0x300 + 0x40u * (uint32_t)ch, dcr = M1(o + 8, 4), sar = M1(o, 4), dar = M1(o + 4, 4);
    int ss = SZ[dcr >> 20 & 3], ds = SZ[dcr >> 17 & 3], unit = ss > ds ? ss : ds, k;
    uint8_t b[16];
    uint32_t left = bcr_get(ch);
    if ((uint32_t)unit > left) unit = (int)left;
    for (k = 0; k < unit; k += ss > 4 ? 4 : ss) {
        int n = ss > 4 ? 4 : ss;
        putb(b, (uint32_t)k, bus_rd((dcr & (1u << 22)) ? sar + (uint32_t)k : sar, n), n);
    }
    for (k = 0; k < unit; k += ds > 4 ? 4 : ds) {
        int n = ds > 4 ? 4 : ds;
        bus_wr((dcr & (1u << 19)) ? dar + (uint32_t)k : dar, getb(b, (uint32_t)k, n), n);
    }
    if (dcr & (1u << 22)) putb(r1, o, sar + (uint32_t)unit, 4);
    if (dcr & (1u << 19)) putb(r1, o + 4, dar + (uint32_t)unit, 4);
    bcr_set(ch, left - (uint32_t)unit);
    if (left - (uint32_t)unit == 0) r1[o + 0x10] = (uint8_t)((r1[o + 0x10] & ~2u) | 1u);   /* DONE, not BSY */
}
static int dma_cond(int ch)                          /* the channel's peripheral request (DMAROUTE, DMACONFIG) */
{
    uint32_t route = M2(0x188, 4) >> (8 * ch) & 0xFF, k;
    if (route != 0x80 && route != 0x81) return 0;
    k = route & 1;
    return (r2[0x09F] >> k & 1) ? p3_n <= P3N - 4 : d2_n > 0;
}
static void dma_requests(void)
{
    int ch;
    for (ch = 0; ch < 4; ch++) {
        uint32_t o = 0x300 + 0x40u * (uint32_t)ch, dcr = M1(o + 8, 4);
        int guard = 64;
        if (!(dcr & (1u << 30))) continue;
        while (bcr_get(ch) && dma_cond(ch) && guard--) {
            dma_xfer(ch);
            if (!(dcr & (1u << 29))) continue;       /* CS = 0: the whole block on one request */
        }
    }
}
static void dma_dcr_written(int ch)
{
    uint32_t o = 0x300 + 0x40u * (uint32_t)ch, dcr = M1(o + 8, 4);
    if (dcr & (1u << 16)) {                          /* START */
        putb(r1, o + 8, dcr & ~(1u << 16), 4);
        if (!(dcr & (1u << 30)))
            while (bcr_get(ch)) dma_xfer(ch);        /* (memory to memory: done at once) */
    }
    if (dcr & (1u << 30)) r1[o + 0x10] |= 2, dma_requests();
}

/* ---------------------------------------------------------------- QSPI (UM ch. 16): the LCD (CS1), the LEDs (CS0) */
static uint16_t qram[0x30];
static uint8_t qar;
static void lcd_byte(uint8_t b, int a0);
static void qspi_start(void)
{
    uint32_t qmr = M1(0x400, 2), qdlyr = M1(0x404, 2), qwr = M1(0x408, 2), i, n, bus = 0;
    uint32_t baud = qmr & 0xFF, qcd = qdlyr >> 8 & 0x7F, dtl = qdlyr & 0xFF;
    uint32_t newqp = qwr & 15, endqp = qwr >> 8 & 15;
    uint8_t cb[16];
    int cn = 0;
    if (!baud) baud = 2;
    n = ((endqp - newqp) & 15) + 1;
    for (i = 0; i < n; i++) {
        uint32_t q = (newqp + i) & 15, cmd = qram[0x20 + q], bits = (cmd & 0x4000) ? (qmr >> 10 & 15) : 8;
        uint32_t cs = cmd >> 8 & 15, w = qram[q];
        if (!bits) bits = 16;
        if (!(cs & 2)) {                             /* the LCD: A0 = GPIO30 */
            int a0 = (int)(M2(0x004, 4) >> 30 & 1);
            if (bits > 8) lcd_byte((uint8_t)(w >> 8), a0);
            lcd_byte((uint8_t)w, a0);
        }
        if (!(cs & 4)) cb[cn++] = (uint8_t)w;        /* the codec */
        if (!(cs & 1)) sys_leds = (uint16_t)~w;      /* the LED shift register (panel.c: w = ~led_mask) */
        qram[0x10 + q] = 0;
        bus += bits * 2 * baud + ((cmd & 0x1000) ? (qcd ? qcd : 128) : baud) + ((cmd & 0x2000) ? 32 * (dtl ? dtl : 256) : 17);
    }
    if (cn > 1) codec_write(cb, cn);
    putb(r1, 0x408, (qwr & ~0xF0u) | endqp << 4, 2);
    ev[EV_QSPI] = cpu.t + 20ull * bus;
}
static void qspi_done(void)
{
    ev[EV_QSPI] = ~0ull;
    putb(r1, 0x40C, M1(0x40C, 2) | 1, 2);            /* SPIF */
    putb(r1, 0x404, M1(0x404, 2) & 0x7FFF, 2);       /* SPE cleared */
}

/* ---------------------------------------------------------------- the LCD: ST7565 (lcd.c's commands) */
uint8_t lcd_ram[9][132];
int lcd_on, lcd_adc_rev, lcd_inverse, lcd_allon, lcd_start, lcd_com_rev, lcd_writes;
static int lcd_page, lcd_col, lcd_arg;              /* lcd_arg: the next byte is a command's argument */
static void lcd_reset(void)
{
    lcd_on = lcd_adc_rev = lcd_inverse = lcd_allon = lcd_start = lcd_com_rev = 0;
    lcd_page = lcd_col = lcd_arg = 0;
}
static void lcd_byte(uint8_t b, int a0)
{
    if (a0) {
        if (lcd_page < 9 && lcd_col < 132) lcd_ram[lcd_page][lcd_col] = b;
        if (lcd_col < 131) lcd_col++;
        lcd_writes++;
        return;
    }
    if (lcd_arg) { lcd_arg = 0; return; }
    if (b == 0xAE || b == 0xAF) lcd_on = b & 1;
    else if (b >= 0x40 && b <= 0x7F) lcd_start = b & 63;
    else if (b >= 0xB0 && b <= 0xB8) lcd_page = b & 15;
    else if ((b & 0xF0) == 0x10) lcd_col = (lcd_col & 15) | (b & 15) << 4;
    else if ((b & 0xF0) == 0x00) lcd_col = (lcd_col & 0xF0) | (b & 15);
    else if (b == 0xA0 || b == 0xA1) lcd_adc_rev = b & 1;
    else if (b == 0xA6 || b == 0xA7) lcd_inverse = b & 1;
    else if (b == 0xA4 || b == 0xA5) lcd_allon = b & 1;
    else if ((b & 0xF0) == 0xC0) lcd_com_rev = (b >> 3) & 1;
    else if (b == 0x81 || b == 0xF8 || b == 0xAC || b == 0xAD) lcd_arg = 1;   /* contrast, booster, indicator */
    else if (b == 0xE2) lcd_reset();
}
void lcd_pixels(uint8_t px[64][128])
{
    int x, y;
    for (y = 0; y < 64; y++)
        for (x = 0; x < 128; x++) {
            int row = ((lcd_com_rev ? 63 - y : y) + lcd_start) & 63, c = lcd_adc_rev ? x + 4 : 127 - x, on;
            on = lcd_ram[row >> 3][c] >> (row & 7) & 1;
            if (lcd_inverse) on ^= 1;
            if (lcd_allon) on = 1;
            px[y][x] = (uint8_t)(lcd_on ? on : 0);
        }
}
static uint32_t crc_tab[256];
static uint32_t crc32_of(uint32_t c, const uint8_t *p, size_t n)
{
    size_t i;
    if (!crc_tab[1]) {
        uint32_t k, j, v;
        for (k = 0; k < 256; k++) {
            for (v = k, j = 0; j < 8; j++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            crc_tab[k] = v;
        }
    }
    for (i = 0; i < n; i++) c = crc_tab[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c;
}
static void png_chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n)
{
    uint8_t h[8] = {(uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n,
                    (uint8_t)type[0], (uint8_t)type[1], (uint8_t)type[2], (uint8_t)type[3]};
    uint32_t c = ~crc32_of(crc32_of(~0u, h + 4, 4), d, n);
    uint8_t t[4] = {(uint8_t)(c >> 24), (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
    fwrite(h, 1, 8, f);
    fwrite(d, 1, n, f);
    fwrite(t, 1, 4, f);
}
int lcd_png(const char *path, int scale)           /* grey: the panel's colours, stored deflate (no zlib) */
{
    static uint8_t px[64][128];
    uint32_t w = 128u * (uint32_t)scale + 8, h = 64u * (uint32_t)scale + 8, row = w + 1, raw_n = row * h, x, y;
    uint8_t *raw = malloc(raw_n), *z, ih[13];
    uint32_t zn = 0, a = 1, b = 0, i;
    FILE *f = fopen(path, "wb");
    if (!f || !raw) { free(raw); if (f) fclose(f); return -1; }
    lcd_pixels(px);
    for (y = 0; y < h; y++) {
        raw[y * row] = 0;
        for (x = 0; x < w; x++) {
            int in = x >= 4 && y >= 4 && x < w - 4 && y < h - 4;
            int on = in && px[(y - 4) / (uint32_t)scale][(x - 4) / (uint32_t)scale];
            raw[y * row + 1 + x] = (uint8_t)(on ? 0x20 : 0xB8);
        }
    }
    z = malloc(raw_n + raw_n / 65535 * 5 + 16);
    z[zn++] = 0x78, z[zn++] = 0x01;
    for (i = 0; i < raw_n;) {
        uint32_t n = raw_n - i > 65535 ? 65535 : raw_n - i;
        z[zn++] = (uint8_t)(i + n == raw_n);
        z[zn++] = (uint8_t)n, z[zn++] = (uint8_t)(n >> 8), z[zn++] = (uint8_t)~n, z[zn++] = (uint8_t)(~n >> 8);
        memcpy(z + zn, raw + i, n);
        zn += n, i += n;
    }
    for (i = 0; i < raw_n; i++) a = (a + raw[i]) % 65521, b = (b + a) % 65521;
    z[zn++] = (uint8_t)(b >> 8), z[zn++] = (uint8_t)b, z[zn++] = (uint8_t)(a >> 8), z[zn++] = (uint8_t)a;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    ih[0] = (uint8_t)(w >> 24), ih[1] = (uint8_t)(w >> 16), ih[2] = (uint8_t)(w >> 8), ih[3] = (uint8_t)w;
    ih[4] = (uint8_t)(h >> 24), ih[5] = (uint8_t)(h >> 16), ih[6] = (uint8_t)(h >> 8), ih[7] = (uint8_t)h;
    ih[8] = 8, ih[9] = 0, ih[10] = 0, ih[11] = 0, ih[12] = 0;
    png_chunk(f, "IHDR", ih, 13);
    png_chunk(f, "IDAT", z, zn);
    png_chunk(f, "IEND", 0, 0);
    fclose(f);
    free(raw);
    free(z);
    return 0;
}
void lcd_text(FILE *f)                              /* two pixel rows a character line */
{
    static uint8_t px[64][128];
    static const char *const ch[4] = {" ", "▀", "▄", "█"};
    int x, y;
    lcd_pixels(px);
    fprintf(f, "+--------------------------------------------------------------------------------------------------------------------------------+\n");
    for (y = 0; y < 64; y += 2) {
        fputc('|', f);
        for (x = 0; x < 128; x++) fputs(ch[px[y][x] | px[y + 1][x] << 1], f);
        fputs("|\n", f);
    }
    fprintf(f, "+--------------------------------------------------------------------------------------------------------------------------------+\n");
}

/* ---------------------------------------------------------------- the panel: keys, jog, pots, power (panel.c) */
static uint32_t keys;                               /* bit row * 4 + col */
static int jog_a, jog_b, power_down, foot_down;
static int8_t jog_q[4096];
static int jog_qr, jog_qn;
static uint8_t pot[0x1D];
static const char *const KEYS[32] = {
    "F1", "RECMODE", "STOP", "REC1", "F2", "PHANTOM", "PLAY", "REC2", "F3", "INPUT", "REC", "REC3",
    "F4", "ASSIGN", "REW", "REC4", "MENU", "REVERB", "FFWD", "REC5", "TUNER", "EQ", "REPEAT", "REC6",
    "METRO", "HOME", "IO", "REC7", "HISTORY", "", "UNREDO", "REC8"};
int sys_key_code(const char *name)
{
    static const char *const ALIAS[][2] = {{"<<|", "REW"}, {"|>>", "FFWD"}, {"I/O", "IO"}, {"UN/REDO", "UNREDO"}};
    int i;
    for (i = 0; i < 4; i++)
        if (!strcmp(name, ALIAS[i][0])) name = ALIAS[i][1];
    for (i = 0; i < 32; i++)
        if (KEYS[i][0] && !strcmp(name, KEYS[i])) return i;
    return -1;
}
const char *sys_key_name(int code) { return code >= 0 && code < 32 ? KEYS[code] : "?"; }
void sys_key(int code, int down)
{
    if (code < 0 || code >= 32) return;
    if (down) keys |= 1u << code;
    else keys &= ~(1u << code);
}
void sys_power_key(int down) { power_down = down; }
void sys_foot(int down) { foot_down = down; }
void sys_pot(int id, int v) { if (id >= 0 && id < 0x1D) pot[id] = (uint8_t)(v < 0 ? 0 : v > 127 ? 127 : v); }
void sys_jog(int d)                                 /* a detent = A rises and falls, B a quarter behind (panel.c) */
{
    static const int8_t CW[4] = {2, 3, 1, 0}, CCW[4] = {1, 3, 2, 0};   /* (A << 1 | B) states */
    int i, k;
    for (i = 0; i < (d < 0 ? -d : d); i++)
        for (k = 0; k < 4 && jog_qn < 4096; k++) jog_q[(jog_qr + jog_qn++) % 4096] = (d > 0 ? CW : CCW)[k];
    if (ev[EV_JOG] == ~0ull) ev[EV_JOG] = cpu.t, ev_recalc();
}
static void jog_step(void)
{
    if (!jog_qn) { ev[EV_JOG] = ~0ull; return; }
    jog_a = jog_q[jog_qr] >> 1 & 1, jog_b = jog_q[jog_qr] & 1;
    jog_qr = (jog_qr + 1) % 4096, jog_qn--;
    ev[EV_JOG] = cpu.t + MS(3);
}
static int sel_row(void)
{
    uint32_t o = M2(0x0B4, 4);
    return (o >> 18 & 1) | (o >> 12 & 1) << 1 | (o >> 14 & 1) << 2;
}
static uint32_t gpio_in(int bank)                   /* the pins the board drives; the others read back the output */
{
    uint32_t out = M2(bank ? 0x0B4 : 0x004, 4), in, mask;
    if (bank) {
        static const uint32_t COL[4] = {1u << 4, 1u << 5, 1u << 16, 1u << 20};
        int r = sel_row(), c;
        mask = COL[0] | COL[1] | COL[2] | COL[3] | 1u << 13 | 1u << 21 | 1u << 6 | 1u << 7;
        in = 0;
        for (c = 0; c < 4; c++)
            if (!(keys >> (r * 4 + c) & 1)) in |= COL[c];   /* active low */
        if (power_down) in |= 1u << 13;
        if (foot_down) in |= 1u << 21;
    } else {
        mask = 1u << 31 | 1u << 23 | 1u << 19 | 1u << 12 | 1u << 7 | 1u << 6 | 1u << 28 | 1u << 1;
        in = (uint32_t)jog_a << 31 | (uint32_t)jog_b << 23;
    }
    return (out & ~mask) | in;
}
static uint16_t adc_value(void)
{
    static const uint8_t MAP[5][8] = {
        {0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b}, {0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13},
        {0x1c, 0x1d, 0x1d, 0x1d, 0x1d, 0x1d, 0x1d, 0x1d}, {0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b},
        {0x02, 0x01, 0x00, 0x1d, 0x1d, 0x1d, 0x1d, 0x1d}};
    uint32_t ch = M2(0x402, 2) >> 8 & 3, bank = M2(0x0B4, 4) >> 19 & 1, st, id;
    st = bank ? (ch == 0 ? 3 : ch == 1 ? 4 : 2) : (ch > 2 ? 2 : ch);
    id = MAP[st][sel_row()];
    if (id >= 0x1D) return 0x800;
    return (uint16_t)(0x0FFF - (150 + pot[id] * 3780u / 127u));
}

/* ---------------------------------------------------------------- I2C (UM ch. 11): MBAR + 0x280 and IIC2 at MBAR2 + 0x440.
 * The devices (the codec, the DSP's boot port) acknowledge every byte and read as 0xFF; a byte takes no time. */
static void i2c_wr(uint8_t *r, uint32_t b, uint32_t o, int s, uint8_t old_cr, uint8_t old_sr)
{
    if (HIT(o, s, b + 8, 1)) {                       /* MBCR: MSTA 0 -> 1 START (bus busy), 1 -> 0 STOP */
        uint8_t cr = r[b + 8];
        if ((cr & 0x20) && !(old_cr & 0x20)) r[b + 0xC] |= 0x20;
        if (!(cr & 0x20) && (old_cr & 0x20)) r[b + 0xC] &= (uint8_t)~0x20;
    }
    if (HIT(o, s, b + 0xC, 1))                       /* MBSR: IIF and IAL are cleared by writing 0 */
        r[b + 0xC] = (uint8_t)((old_sr & ~0x12u) | (old_sr & r[b + 0xC] & 0x12u));
    if (HIT(o, s, b + 0x10, 1)) r[b + 0xC] = (uint8_t)((r[b + 0xC] & ~1u) | 0x82);   /* a byte out: done, ACK */
}
static void i2c_rd(uint8_t *r, uint32_t b, uint32_t o, int s)
{
    if (HIT(o, s, b + 0x10, 1) && !(r[b + 8] & 0x10)) {   /* receiving: the byte, and the next one starts */
        r[b + 0x10] = 0xFF;
        r[b + 0xC] |= 0x82;
    }
}

/* ---------------------------------------------------------------- the register file */
static uint32_t ipr(void)
{
    uint32_t p = 0;
    int i;
    for (i = 0; i < 2; i++)
        if ((tm[i].ter & 2) && (M1(tm[i].o, 2) & 0x10)) p |= 1u << (IRQ_T0 + i);
    for (i = 0; i < 2; i++)
        if (uart_uisr(&ua[i]) & M1(ua[i].o + 0x14, 1)) p |= 1u << (IRQ_UART0 + i);
    for (i = 0; i < 4; i++) {
        uint32_t o = 0x300 + 0x40u * (uint32_t)i;
        if ((r1[o + 0x10] & 0x71) && (M1(o + 8, 4) >> 31)) p |= 1u << (IRQ_DMA0 + i);
    }
    if ((M1(0x40C, 2) & 1) && (M1(0x40C, 2) & 0x100)) p |= 1u << IRQ_QSPI;
    if ((r1[0x28C] & 2) && (r1[0x288] & 0x40)) p |= 1u << IRQ_I2C;
    return p;
}
static uint32_t mbar_rd(uint32_t o, int s)
{
    int i;
    if (HIT(o, s, 0x040, 4)) putb(r1, 0x040, ipr(), 4);
    for (i = 0; i < 2; i++) {
        if (HIT(o, s, tm[i].o + 0xC, 2)) putb(r1, tm[i].o + 0xC, tmr_tcn(&tm[i]), 2);
        if (HIT(o, s, tm[i].o + 0x11, 1)) r1[tm[i].o + 0x11] = tm[i].ter;
    }
    for (i = 0; i < 2; i++) {
        uart_t *u = &ua[i];
        if (HIT(o, s, u->o + 4, 1)) r1[u->o + 4] = uart_usr(u);
        if (HIT(o, s, u->o + 0x14, 1)) r1[u->o + 0x14] = uart_uisr(u);
        if (HIT(o, s, u->o + 0xC, 1)) {
            r1[u->o + 0xC] = u->rx_n ? u->rx[u->rx_r] : 0;
            if (u->rx_n) u->rx_r = (u->rx_r + 1) & 255, u->rx_n--;
        }
    }
    if (HIT(o, s, 0x414, 2)) {                       /* QDR at QAR */
        putb(r1, 0x414, qram[qar % 0x30], 2);
        qar = (uint8_t)((qar + 1) & 0x3F);
    }
    if (HIT(o, s, 0x410, 2)) putb(r1, 0x410, qar, 2);
    if (o >= 0x280 && o < 0x2A0) i2c_rd(r1, 0x280, o, s);
    return getb(r1, o, s);
}
static void mbar_wr(uint32_t o, uint32_t v, int s)
{
    uint8_t old[0x40];
    int i, ch;
    uint32_t tmr_old[2] = {M1(0x140, 2), M1(0x180, 2)};
    uint8_t i2c_cr = r1[0x288], i2c_sr = r1[0x28C];
    memcpy(old, r1 + (o & 0xFFC0u), 0x40);
    putb(r1, o, v, s);
    if (o >= 0x280 && o < 0x2A0) i2c_wr(r1, 0x280, o, s, i2c_cr, i2c_sr);
    for (i = 0; i < 2; i++) {                        /* timers */
        tmr_t *t = &tm[i];
        if (HIT(o, s, t->o + 0x11, 1)) t->ter &= (uint8_t)~r1[t->o + 0x11];   /* TER: write 1 to clear */
        if (HIT(o, s, t->o, 2)) {
            uint32_t n = M1(t->o, 2);
            if (!(n & 1) || ((tmr_old[i] ^ n) & 7)) t->t0 = t->rb = cpu.t;   /* reset / (re)started: count from 0 */
            tmr_sched(i);
        }
        if (HIT(o, s, t->o + 4, 2)) tmr_sched(i);
        if (HIT(o, s, t->o + 0xC, 2)) t->t0 = t->rb = cpu.t, tmr_sched(i);   /* any write clears TCN */
    }
    for (i = 0; i < 2; i++) {                        /* UARTs */
        uart_t *u = &ua[i];
        if (HIT(o, s, u->o + 0xC, 1)) uart_tx(u, r1[u->o + 0xC]);
        if (HIT(o, s, u->o + 0x8, 1)) {
            uint8_t c = r1[u->o + 8] >> 4 & 7;
            if (c == 2) u->rx_n = 0;                 /* reset the receiver */
            if (c == 3) u->hold = 0, u->sh_end = cpu.t;   /* reset the transmitter */
        }
    }
    for (ch = 0; ch < 4; ch++) {                     /* DMA */
        uint32_t b = 0x300 + 0x40u * (uint32_t)ch;
        if (HIT(o, s, b + 0x10, 1)) r1[b + 0x10] = (r1[b + 0x10] & 1) ? 0 : old[(b + 0x10) & 0x3F];   /* DONE: clear */
        if (HIT(o, s, b + 8, 4)) dma_dcr_written(ch);
    }
    if (HIT(o, s, 0x40C, 2)) {                       /* QIR: flags write 1 to clear, enables plain */
        uint32_t w = M1(0x40C, 2), prev = (uint32_t)old[0x0C] << 8 | old[0x0D];
        putb(r1, 0x40C, (w & 0xFF00u) | (prev & 0xFFu & ~(w & 0xFFu)), 2);
    }
    if (HIT(o, s, 0x410, 2)) qar = (uint8_t)(M1(0x410, 2) & 0x3F);
    if (HIT(o, s, 0x414, 2)) qram[qar % 0x30] = (uint16_t)M1(0x414, 2), qar = (uint8_t)((qar + 1) & 0x3F);
    if (HIT(o, s, 0x404, 2) && (M1(0x404, 2) & 0x8000)) qspi_start();
    ev_recalc();
}
static uint32_t mbar2_rd(uint32_t o, int s)
{
    if (o >= 0x460 && o < 0x480) return fm_rd(o, s);
    if (HIT(o, s, 0x000, 4)) putb(r2, 0x000, gpio_in(0), 4);
    if (HIT(o, s, 0x0B0, 4)) putb(r2, 0x0B0, gpio_in(1), 4);
    if (HIT(o, s, 0x098, 4)) putb(r2, 0x098, audio_stat(), 4);
    if (HIT(o, s, 0x180, 4)) putb(r2, 0x180, M2(0x180, 4) | 0x80000000u, 4);   /* PLL locked */
    if (HIT(o, s, 0x406, 2)) putb(r2, 0x406, adc_value(), 2);
    if (o >= 0x440 && o < 0x460) i2c_rd(r2, 0x440, o, s);
    if ((o >= 0x34 && o < 0x44) || (o >= 0x54 && o < 0x64)) {   /* PDIR1 L, R (written: PDOR1 L, PDOR2 L) */
        uint32_t v = pdir1_rd(o >= 0x54);
        return s == 4 ? v : v >> (8 * (4 - s - (int)(o & 3)));
    }
    if (o >= 0x74 && o < 0x84) {
        uint32_t v = pdir2_rd();
        putb(r2, o & ~3u, v, 4);
        return getb(r2, o, s);
    }
    return getb(r2, o, s);
}
static void mbar2_wr(uint32_t o, uint32_t v, int s)
{
    uint32_t gout = M2(0x004, 4), gstat = M2(0x0C0, 4), g1out = M2(0x0B4, 4);
    if (o >= 0x460 && o < 0x480) { fm_wr(o, v, s); return; }
    if (o >= 0x34 && o < 0x84) {
        audio_wr(o & ~3u, s == 4 ? v : v << (8 * (4 - s)));
        dma_requests();
        sys_irq_update();
        return;
    }
    if (HIT(o, s, 0x098, 4)) {                       /* INTERRUPTCLEAR */
        uint32_t c = s == 4 ? v : v << (8 * (4 - s - (int)(o & 3)));
        a_sticky &= ~c;
        return;
    }
    {
        uint8_t cr = r2[0x448], sr = r2[0x44C];
        putb(r2, o, v, s);
        if (o >= 0x440 && o < 0x460) {
            i2c_wr(r2, 0x440, o, s, cr, sr);
            if (HIT(o, s, 0x450, 1)) dsp_iic(r2[0x450], 0);
            if (HIT(o, s, 0x448, 1) && !(r2[0x448] & 0x80)) dsp_iic(0, 1);   /* the module off: the boot done */
        }
    }
    if (HIT(o, s, 0x0C0, 4)) putb(r2, 0x0C0, gstat & ~M2(0x0C0, 4), 4);   /* GPIO_INT_STAT: write 1 to clear */
    if (HIT(o, s, 0x004, 4) && !(M2(0x004, 4) >> 5 & 1)) dsp_reset();            /* the DSP held in reset (DSP_RUN_BIT) */
    if (HIT(o, s, 0x004, 4) && (gout >> 31 & 1) && !(M2(0x004, 4) >> 31 & 1)) lcd_reset();   /* LCD /RES */
    if (HIT(o, s, 0x0B4, 4) && !(g1out >> 17 & 1) && (M2(0x0B4, 4) >> 17 & 1)) codec_power_off();   /* POWER_HOLD_BIT */
    if (HIT(o, s, 0x010, 4) && (M2(0x010, 4) & 0x800)) p3_n = 0;   /* IIS1: TX FIFO reset */
    if (HIT(o, s, 0x014, 4) && (M2(0x014, 4) & 0x800)) p1_n = 0;   /* IIS2 */
    if (HIT(o, s, 0x030, 4) && (M2(0x030, 4) & 0x200)) d2_n = 0;   /* PDIR2 reset */
    if (HIT(o, s, 0x030, 4) && (M2(0x030, 4) & 0x100)) d1_n[0] = d1_n[1] = 0;   /* PDIR1 reset */
    if (HIT(o, s, 0x09F, 1) || HIT(o, s, 0x188, 4)) dma_requests();
}
static uint32_t io_rd_int(uint32_t a, int s)
{
    return (a & 0xFFFF0000u) == MBAR_BASE ? mbar_rd(a & 0xFFFFu, s) : mbar2_rd(a & 0xFFFFu, s);
}
static void io_wr_int(uint32_t a, uint32_t v, int s)
{
    if ((a & 0xFFFF0000u) == MBAR_BASE) mbar_wr(a & 0xFFFFu, v, s);
    else mbar2_wr(a & 0xFFFFu, v, s);
}
static uint32_t sys_io_rd(uint32_t a, int s)
{
    uint32_t v;
    sys_sync();
    v = io_rd_int(a, s);
    sys_irq_update();
    return v;
}
static void sys_io_wr(uint32_t a, uint32_t v, int s)
{
    sys_sync();
    io_wr_int(a, v, s);
    sys_irq_update();
}

void sys_sync(void)
{
    int changed = 0;
    if (cpu.t < sys_next) return;
    for (;;) {
        int i, k = -1;
        uint64_t m = ~0ull;
        for (i = 0; i < NEV; i++)
            if (ev[i] < m) m = ev[i], k = i;
        if (k < 0 || m > cpu.t) break;
        changed = 1;
        switch (k) {
        case EV_FRAME: audio_frame(); break;
        case EV_T0: case EV_T1: tmr_event(k - EV_T0); break;
        case EV_QSPI: qspi_done(); break;
        case EV_FM: ev[EV_FM] = ~0ull; fm_sync(); break;
        case EV_JOG: jog_step(); break;
        }
    }
    ev_recalc();
    if (changed) sys_irq_update();
}

void sys_init(void)
{
    int i;
    memset(r1, 0, sizeof r1);
    memset(r2, 0, sizeof r2);
    for (i = 0; i < NEV; i++) ev[i] = ~0ull;
    ev[EV_FRAME] = sys_tps / 44100u;
    r1[0x044] = r1[0x045] = r1[0x046] = r1[0x047] = 0xFF;   /* IMR: all masked */
    for (i = 0; i < 0x1D; i++) pot[i] = 64;
    putb(r2, 0x180, 0x80000000u, 4);
    lcd_reset();
    cf_io_rd = sys_io_rd;
    cf_io_wr = sys_io_wr;
    ev_recalc();
}

/* the registers as written (no read side effects), the ones not 0 */
void sys_regs(FILE *f)
{
    uint32_t o;
    fprintf(f, "regs at %08x, %.3f s\n", (unsigned)cpu.pc, (double)cpu.t / (double)sys_tps);
    for (o = 0; o < 0x400; o += 4)
        if (getb(r1, o, 4)) fprintf(f, "  MBAR+%03x %08x\n", (unsigned)o, (unsigned)getb(r1, o, 4));
    for (o = 0; o < 0x480; o += 4)
        if (getb(r2, o, 4)) fprintf(f, "  MBAR2+%03x %08x\n", (unsigned)o, (unsigned)getb(r2, o, 4));
}
