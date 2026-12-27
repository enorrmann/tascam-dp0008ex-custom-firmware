/*
 * Effects on the DSP (kernel 1.44).  See dspfx.h, dsp/fx/fxapi.h and
 * ARCHITECTURE.md §5.6.
 *
 * Boot (dspfx_boot, end of audio_init, audio running):
 *   1. the runtime (dsp/fx/rt.c) goes to dsp_own's second-stage loader
 *      (A5 5A 4C len addr data sum16, DSP 0x70B000); it starts in
 *      pass-through (FXM_THRU);
 *   2. latency: an impulse on the send must come back (audio_fx_calibrate);
 *      then FXM_MUTE and the impulse must NOT come back: that proves the
 *      runtime runs and hears commands (dsp_own would pass it through);
 *   3. FXM_RUN, module 0 (reverb) loaded, return level 100.
 * The UART is the DSP link (klog's copy to it is turned off for good).
 * Commands are sent by the calling task (app / sys), the status bytes are
 * read by the audio task (dspfx_poll): one reader, one writer.
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "audio.h"
#include "dsp.h"
#include "dspfx.h"

extern const uint8_t dsp_fxrt[], dsp_fxrt_end[];
extern const uint8_t fx_reverb[], fx_reverb_end[], fx_delay[], fx_delay_end[], fx_revdly[], fx_revdly_end[];
extern const uint8_t fx_granular[], fx_granular_end[], fx_resonator[], fx_resonator_end[];
extern const uint8_t fx_tapestop[], fx_tapestop_end[];

static struct { const uint8_t *b, *e; } mods[DSPFX_MAXMOD] = {
    { fx_reverb, fx_reverb_end },
    { fx_delay, fx_delay_end },
    { fx_revdly, fx_revdly_end },
    { fx_granular, fx_granular_end },
    { fx_resonator, fx_resonator_end },
    { fx_tapestop, fx_tapestop_end },
};
static int bpm = 120;
static const uint8_t sync_q24[] = FX_SYNC_Q24;
static int NMODS = 6;                           /* the built-in ones above; dspfx_add appends */

int dspfx_add(const uint8_t *b, const uint8_t *e)
{
    const struct fx_module *m = (const struct fx_module *)b;
    if (NMODS >= DSPFX_MAXMOD || m->magic != FX_MAGIC) return -1;
    mods[NMODS].b = b;
    mods[NMODS].e = e;
    return NMODS++;
}

struct dspfx_state dspfx = { .cur = -1, .div = 1, .ret = 100, .lat = -1 };

/* ---- the link's transmit side (2.0): a queue sent by the UART's TXRDY interrupt (level UART_IPL), so a command
 * costs no CPU waiting on the bus (polled: ~27 us a byte at 364 kbaud: a parameter ~300 us, a module ~110 ms).
 * The UART's DMA would only reach SRAM1 (UM 1.2): full in SLOOP. Polled before the scheduler or with the
 * interrupt masked. */
#define UART_IPL 5
#define UIMR_TXRDY 0x01
#define TXQ 512u
static uint8_t txq[TXQ];
static volatile uint32_t q_r, q_w;
static int q_on;

__attribute__((interrupt_handler)) void dspfx_uart_isr(void)
{
    uint32_t r = q_r;
    if (r != q_w && (USR1 & USR_TXRDY)) {
        UTB1 = txq[r];
        q_r = r = (r + 1) & (TXQ - 1);
    }
    if (r == q_w)
        UIMR1 = 0;
}

static void q_init(void)
{
    volatile uint32_t *vbr = kernel_vbr;
    if (q_on)
        return;
    q_r = q_w = 0;
    UIMR1 = 0;
    vbr[24 + UART_IPL] = (uint32_t)dspfx_uart_isr;
    ICR(4) = ICR_AVEC | ICR_IL(UART_IPL) | ICR_IP(0);
    IMR &= ~IMR_UART0;
    q_on = 1;
}

static int q_usable(void)
{
    uint32_t sr;
    __asm volatile ("move.w %%sr,%0" : "=d"(sr));
    return q_on && scheduler_running() && ((sr >> 8) & 7) < UART_IPL;
}

static int tx(const uint8_t *d, uint32_t n)
{
    uint32_t i;
    if (!q_usable()) {
        while (q_r != q_w)                       /* (the queue first, by hand) */
            dspfx_uart_isr();
        for (i = 0; i < n; i++) {
            uint32_t spin = 200000;
            while (!(USR1 & USR_TXRDY))
                if (!--spin) return -1;
            UTB1 = d[i];
        }
        return 0;
    }
    for (i = 0; i < n; i++) {
        uint32_t w = q_w, nw = (w + 1) & (TXQ - 1), t0;
        if (nw == q_r) {                         /* full: the interrupt drains ~37 bytes a ms */
            UIMR1 = UIMR_TXRDY;
            for (t0 = uptime_ms(); nw == q_r; ) {
                if (uptime_ms() - t0 > 200) return -1;
                delay_ms(1);
            }
        }
        txq[w] = d[i];
        q_w = nw;
    }
    UIMR1 = UIMR_TXRDY;
    return 0;
}

/* everything queued is out of the UART */
static int tx_done(void)
{
    uint32_t spin = 200000, t0 = uptime_ms();
    while (q_r != q_w) {
        if (!q_usable()) { dspfx_uart_isr(); continue; }
        if (uptime_ms() - t0 > 500) return -1;
        delay_ms(1);
    }
    while (!(USR1 & USR_TXEMP))
        if (!--spin) return -1;
    return 0;
}

/* A5 5A 46 cmd lenH lenL payload sumH sumL */
static int cmd(uint8_t c, const uint8_t *d, uint32_t n)
{
    uint8_t h[6] = { 0xa5, 0x5a, 0x46, c, (uint8_t)(n >> 8), (uint8_t)n }, s[2];
    uint16_t sum = (uint16_t)(c + h[4] + h[5]);
    uint32_t k;
    for (k = 0; k < n; k++) sum = (uint16_t)(sum + d[k]);
    s[0] = (uint8_t)(sum >> 8);
    s[1] = (uint8_t)sum;
    return (tx(h, 6) || tx(d, n) || tx(s, 2)) ? -1 : 0;   /* queued: tx_done() where the bytes must be out */
}

/* ---- status reports from the runtime ('D' 'S' 4 * FXS_WORDS bytes sum8, a byte every 3.3 ms) ---- */
static uint32_t ps, pk, psum;
static uint8_t pb[4 * FXS_WORDS];

#ifdef DM_BOOTCHECK
/* the runtime's check of the DSP's EMAC (rt.c FX_BOOTCHECK): 'C' n ~n; the mismatches, 999 = it did not say */
static volatile int chk_wait;
static uint32_t dsp_emac_check(void)
{
    uint32_t t0 = uptime_ms(), w = 0;
    while (uptime_ms() - t0 < 300)
        if (USR1 & USR_RXRDY) {
            w = (w << 8 | UTB1) & 0xffffff;
            if (w >> 16 == 'C' && ((w >> 8 ^ w) & 0xff) == 0xff) return w >> 8 & 0xff;
        }
    return 999;
}
#endif

void dspfx_poll(void)
{
    int lim = 16;
#ifdef DM_BOOTCHECK
    if (chk_wait) return;                        /* dspfx_boot reads the UART itself */
#endif
#if !defined(DM_TEST) && !defined(DM_FXSTATS)
    return;                                      /* status reports: test builds and an app's log (DM_FXSTATS) */
#endif
    while (lim-- && (USR1 & USR_RXRDY)) {
        uint32_t b = UTB1;
        dspfx.rx_bytes++;
        if (ps == 0) { ps = b == 'D'; continue; }
        if (ps == 1) { ps = b == 'S' ? 2 : b == 'D'; pk = 0; psum = 0; continue; }
        if (pk < sizeof pb) { pb[pk++] = (uint8_t)b; psum += b; continue; }
        ps = 0;
        if ((psum & 0xff) != b) { dspfx.rx_bad++; continue; }
        for (pk = 0; pk < FXS_WORDS; pk++)
            dspfx.st[pk] = ((uint32_t)pb[4 * pk] << 24) | ((uint32_t)pb[4 * pk + 1] << 16) |
                           ((uint32_t)pb[4 * pk + 2] << 8) | pb[4 * pk + 3];
        dspfx.st_n++;
    }
}

/* ---------------------------------------------------------------- */
int dspfx_count(void) { return NMODS; }

const struct fx_module *dspfx_info(int i)
{
    if (i < 0 || i >= NMODS) return 0;
    return (const struct fx_module *)mods[i].b;
}

static int lat_ms(void)
{
    return dspfx.lat > 0 ? (int)((dspfx.lat * 1000 + 22050) / 44100) : 0;
}

static void defaults(int mod)
{
    const struct fx_module *m = dspfx_info(mod);
    uint32_t k;
    if (!m || mod >= DSPFX_MAXMOD || dspfx.mvalid[mod]) return;
    for (k = 0; k < FX_NPARAM; k++)
        dspfx.mpar[mod][k] = k < m->nparams ? m->p[k].def : 0;
    dspfx.mvalid[mod] = 1;
}

/* ms from the tempo for a FXF_TIMECOMP parameter of module mod, 0 = its
 * sync parameter (FXF_SYNC) is off or missing */
int dspfx_synced(int mod, int id)
{
    const struct fx_module *m = dspfx_info(mod);
    uint32_t k;
    if (!m || id < 0 || id >= (int)m->nparams || !(m->p[id].flags & FXF_TIMECOMP) || mod >= DSPFX_MAXMOD) return 0;
    for (k = 0; k < m->nparams; k++)
        if (m->p[k].flags & FXF_SYNC) {
            int s = dspfx_get(mod, (int)k), ms;
            if (s <= 0 || s >= (int)sizeof sync_q24) return 0;
            ms = (int)(2500u * sync_q24[s] / (uint32_t)(bpm > 0 ? bpm : 120));
            if (ms < m->p[id].min) ms = m->p[id].min;
            if (ms > m->p[id].max) ms = m->p[id].max;
            return ms;
        }
    return 0;
}

static void send_param(int id)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    int v, sy;
    uint8_t d[3];
    if (!m || id < 0 || id >= (int)m->nparams) return;
    v = dspfx.mpar[dspfx.cur][id];
    if ((sy = dspfx_synced(dspfx.cur, id)) > 0) v = sy;          /* tempo sync */
    if (m->p[id].flags & FXF_TIMECOMP) {        /* the wet path is late: the effect makes up for it */
        v -= lat_ms();
        if (v < 1) v = 1;
    }
    d[0] = (uint8_t)id;
    d[1] = (uint8_t)((uint16_t)v >> 8);
    d[2] = (uint8_t)v;
    cmd(FXC_PARAM, d, 3);
}

void dspfx_preset(int mod, int id, int v)
{
    const struct fx_module *m = dspfx_info(mod);
    if (!m || mod >= DSPFX_MAXMOD || id < 0 || id >= (int)m->nparams) return;
    defaults(mod);
    if (v < m->p[id].min) v = m->p[id].min;
    if (v > m->p[id].max) v = m->p[id].max;
    dspfx.mpar[mod][id] = (int16_t)v;
    if (mod == dspfx.cur) {
        dspfx.par[id] = (int16_t)v;
        if (dspfx.up) {
            send_param(id);
            if (m->p[id].flags & FXF_SYNC) {     /* the synced time follows */
                uint32_t k;
                for (k = 0; k < m->nparams; k++)
                    if (m->p[k].flags & FXF_TIMECOMP) send_param((int)k);
            }
        }
    }
}

void dspfx_set_bpm(int b)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    uint32_t k;
    if (b < 20 || b > 300 || b == bpm) return;
    bpm = b;
    if (!m || !dspfx.up) return;
    for (k = 0; k < m->nparams; k++)
        if ((m->p[k].flags & FXF_TIMECOMP) && dspfx_synced(dspfx.cur, (int)k)) send_param((int)k);
}

int dspfx_send_mode(void)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    if (!m) return 1;
    if (m->hflags & FXH_INSERT) return 4;
    return (m->hflags & 3) ? (int)(m->hflags & 3) : 1;
}

void dspfx_param(int id, int v)  { dspfx_preset(dspfx.cur, id, v); }

int dspfx_get(int mod, int id)
{
    if (mod < 0 || mod >= DSPFX_MAXMOD || id < 0 || id >= FX_NPARAM || !dspfx_info(mod)) return 0;
    defaults(mod);
    return dspfx.mpar[mod][id];
}

void dspfx_presets_reset(void)
{
    int i;
    for (i = 0; i < DSPFX_MAXMOD; i++) dspfx.mvalid[i] = 0;
    if (dspfx.cur >= 0) {
        defaults(dspfx.cur);
        memcpy(dspfx.par, dspfx.mpar[dspfx.cur], sizeof dspfx.par);
    }
}

void dspfx_resend(void)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    uint32_t k;
    if (!m || !dspfx.up) return;
    for (k = 0; k < m->nparams; k++) send_param((int)k);
}

const char *dspfx_value_name(int mod, int id, int v, char *buf, size_t n)
{
    const struct fx_module *m = dspfx_info(mod);
    const char *s;
    uint32_t off, sz;
    int k;
    size_t w = 0;
    if (!m || id < 0 || id >= (int)m->nparams || m->p[id].unit != FXU_LIST || !m->p[id].list || !n) return 0;
    off = (uint32_t)m->p[id].list - FX_SLOT;       /* DSP address -> offset in the image */
    sz = (uint32_t)(mods[mod].e - mods[mod].b);
    if (off >= sz) return 0;
    s = (const char *)mods[mod].b + off;
    for (k = m->p[id].min; k < v && off < sz; off++, s++)
        if (*s == '|') k++;
        else if (!*s) return 0;
    while (off < sz && *s && *s != '|' && w + 1 < n) { buf[w++] = *s++; off++; }
    buf[w] = 0;
    return buf;
}

int dspfx_load(int i)
{
    const struct fx_module *m = dspfx_info(i);
    uint32_t n, t0;
    int r;
    if (!m || !dspfx.up || i >= DSPFX_MAXMOD) return -1;
    n = (uint32_t)(mods[i].e - mods[i].b);
    audio_fx_return(0);                          /* the return is silent while it loads */
    if (dspfx.div < (int)m->min_div) {           /* e.g. revdly: 22.05 kHz at least (memory) */
        uint8_t d = (uint8_t)m->min_div;
        dspfx.div = d;
        cmd(FXC_RATE, &d, 1);                    /* the old module re-inits at the new rate */
        tx_done();
        delay_ms(15);
    }
    t0 = uptime_ms();
    r = cmd(FXC_LOAD, mods[i].b, n);
    if (!r) r = tx_done();
    dspfx.load_ms = uptime_ms() - t0;
    dspfx.load_bytes = n;
    delay_ms(15);                                /* init clears the pools: the DSP polls nothing meanwhile */
    dspfx.cur = r ? -1 : i;
    audio_send_mux(!r && (m->hflags & FXH_MUX));   /* (1.58) the third send on the link */
    defaults(i);
    memcpy(dspfx.par, dspfx.mpar[i], sizeof dspfx.par);
    if (!r) dspfx_resend();                      /* this module's last values */
    dspfx_return(dspfx.ret);
    klog("fx %.8s %uB %ums %s", m->name, (unsigned)n, (unsigned)dspfx.load_ms, r ? "ERROR" : "ok");
    return r;
}

void dspfx_rate(int div)
{
    const struct fx_module *m = dspfx_info(dspfx.cur);
    uint8_t d;
    if (m && div < (int)m->min_div) div = (int)m->min_div;
    if (div < 1 || div > FX_DIV_MAX) return;
    dspfx.div = div;
    if (!dspfx.up) return;
    audio_fx_return(0);
    d = (uint8_t)div;
    cmd(FXC_RATE, &d, 1);
    tx_done();
    delay_ms(15);
    dspfx_return(dspfx.ret);
}

void dspfx_mode(int m)
{
    uint8_t d = (uint8_t)m;
    if (dspfx.up) cmd(FXC_MODE, &d, 1);
}

void dspfx_return(int level)
{
    if (level < 0) level = 0;
    if (level > 127) level = 127;
    dspfx.ret = level;
    audio_fx_return(dspfx.up && dspfx.cur >= 0 ? level * 258 : 0);
}

void dspfx_boot(void)
{
    uint32_t n = (uint32_t)(dsp_fxrt_end - dsp_fxrt), k, t0;
    uint8_t h[11], s[2];
    uint16_t sum = 0;
    int32_t lat, mute;
    int err;
    klog_uart_off = 1;                           /* the UART is the DSP link from now on */
    q_init();
    while (USR1 & USR_RXRDY) (void)UTB1;
    h[0] = 0xa5; h[1] = 0x5a; h[2] = 0x4c;
    h[3] = (uint8_t)(n >> 24); h[4] = (uint8_t)(n >> 16); h[5] = (uint8_t)(n >> 8); h[6] = (uint8_t)n;
    h[7] = 0x00; h[8] = 0x70; h[9] = 0xb0; h[10] = 0x00;         /* DSP 0x70B000 */
    for (k = 0; k < n; k++) sum = (uint16_t)(sum + dsp_fxrt[k]);
    s[0] = (uint8_t)(sum >> 8);
    s[1] = (uint8_t)sum;
    t0 = uptime_ms();
#ifdef DM_BOOTCHECK
    chk_wait = 1;
#endif
    err = tx(h, 11) || tx(dsp_fxrt, n) || tx(s, 2) || tx_done();
    klog("dspfx rt %uB %ums %s", (unsigned)n, (unsigned)(uptime_ms() - t0), err ? "UART ERR" : "ok");
    klog("dspfx snd irq%u st%u", (unsigned)audio_send_irqs, (unsigned)audio_send_storm);
    BOOTCHECK("dsp emac", dsp_emac_check());
#ifdef DM_BOOTCHECK
    chk_wait = 0;
#endif
    delay_ms(20);
    lat = audio_fx_calibrate(300);               /* the runtime starts in pass-through */
    dspfx.up = 1;                                /* commands allowed for the check */
    dspfx_mode(FXM_MUTE);
    tx_done();
    delay_ms(5);
    mute = audio_fx_calibrate(150);              /* must not come back now */
    dspfx.up = lat >= 0 && mute < 0;
    dspfx.lat = lat;
    klog("dspfx lat %dfr %dms mute%d", (int)lat, lat_ms(), (int)mute);
    klog("dspfx runtime %s st%u rx%u", dspfx.up ? "ok" : "NO", (unsigned)dspfx.st_n, (unsigned)dspfx.rx_bytes);
    if (!dspfx.up) {
        audio_fx_return(0);
        return;
    }
    dspfx_mode(FXM_RUN);
    dspfx_load(0);
}

void dspfx_stats(char *b, size_t n)
{
#if !defined(DM_TEST) && !defined(DM_FXSTATS)
    if (n) b[0] = 0;
    return;
#endif
    const uint32_t *s = dspfx.st;
    uint32_t busy = s[FXS_BUSY], tk = s[FXS_TICKS], pm = tk ? busy * 1000 / tk : 0;
    snprintf(b, n,
             " | fx %s %.4s d%u m%u st%u L%u.%u%% mx%uus ov%u un%u in%u out%u c%u/%u ld%u/%u f%u pool%u gap%uus@%u fr%u held%u tu%u@%u cn%u stl%u x%08x@%08x rx%u/%u"
             " | snd i%u u%u d%u x%u sr%u rr%u st%u rq%u lat%d",
             dspfx.up ? "up" : "DOWN", (const char *)&s[FXS_NAME], (unsigned)((s[FXS_STATE] >> 8) & 0xff),
             (unsigned)((s[FXS_STATE] >> 1) & 3), (unsigned)dspfx.st_n, (unsigned)(pm / 10), (unsigned)(pm % 10),
             (unsigned)(s[FXS_MAXBUSY] * 432 / 100), (unsigned)s[FXS_OVR], (unsigned)s[FXS_UND],
             (unsigned)(s[FXS_INPK] >> 16), (unsigned)(s[FXS_OUTPK] >> 16),
             (unsigned)(s[FXS_CMDS] >> 16), (unsigned)(s[FXS_CMDS] & 0xffff),
             (unsigned)(s[FXS_STATE] >> 24), (unsigned)(s[FXS_STALL] >> 16), (unsigned)((s[FXS_STATE] >> 16) & 0xff),
             (unsigned)((s[FXS_POOL] & 0xffff) << 4), (unsigned)(((s[FXS_POOL] >> 16) & 0xfff) * 433u / 100u),
             (unsigned)(s[FXS_POOL] >> 28), (unsigned)s[FXS_IOFR], (unsigned)(s[FXS_HELD] & 0xffffff),
             (unsigned)s[FXS_UNDIO], (unsigned)(s[FXS_HELD] >> 24), (unsigned)s[FXS_CANARY], (unsigned)(s[FXS_STALL] & 0xffff), (unsigned)s[FXS_EXCFMT], (unsigned)s[FXS_EXCPC],
             (unsigned)dspfx.rx_bytes, (unsigned)dspfx.rx_bad,
             (unsigned)audio_send_irqs, (unsigned)audio_send_under, (unsigned)audio_send_drop,
             (unsigned)audio_send_unov, (unsigned)audio_send_resync, (unsigned)audio_ret_resync, (unsigned)audio_send_storm,
             (unsigned)audio_ret_quiet, (int)dspfx.lat);
}
