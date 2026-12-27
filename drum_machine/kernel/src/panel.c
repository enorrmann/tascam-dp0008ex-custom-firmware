/*
 * Front panel: key matrix, jog wheel, faders/knobs (ADC through the analog
 * mux), LED shift register, POWER key and foot switch.
 *
 * One scan step per PANEL_MS, in the same order as the stock scanner
 * FUN_00033e20: jog, keys of the selected row, ADC of the selected row,
 * then select the next row (the 3 row lines also address the analog mux).
 *
 * (2.1) No task: the tick runs the scan (rt_cf.S: panel_tick every PANEL_T ticks, on the kernel's stack, IPL 3).
 * The events go to a ring the app's task reads (panel_get), woken by a binary semaphore given from the tick; the LED
 * word goes out through the QSPI's interrupt (qspi_led), no task waits for the bus.  What a task's switch cost before,
 * twice per pass (~1,500 cycles on the unit, RTBENCH 2.0), and its 1 KB stack and control block, are gone.
 */
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"

/* key code at [row][col] (stock table 0x33268) */
static const uint8_t keymap[8][4] = {
    { K_F1,      K_RECMODE, K_STOP,   K_REC1 },
    { K_F2,      K_PHANTOM, K_PLAY,   K_REC2 },
    { K_F3,      K_INPUT,   K_REC,    K_REC3 },
    { K_F4,      K_ASSIGN,  K_REW,    K_REC4 },
    { K_MENU,    K_REVERB,  K_FFWD,   K_REC5 },
    { K_TUNER,   K_EQ,      K_REPEAT, K_REC6 },
    { K_METRO,   K_HOME,    K_IO,     K_REC7 },
    { K_HISTORY, K_NONE,    K_UNREDO, K_REC8 },
};
/* the 4 columns' GPIO1 bits 4, 5, 16, 20: COLBIT(c), the shifts packed in an immediate ((k2.1) no table read off the
 * SDRAM in each row's scan: 2,000 a second) */
#define COLBIT(c) (1UL << ((0x14100504UL >> (8 * (c))) & 31u))

/* fader/knob id at [adc state][row] (stock table 0x33694); 0x1d = none,
 * 0x1c = special (stored apart by the stock firmware) */
static const uint8_t adcmap[5][8] = {
    { 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b },
    { 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13 },
    { 0x1c, 0x1d, 0x1d, 0x1d, 0x1d, 0x1d, 0x1d, 0x1d },
    { 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b },
    { 0x02, 0x01, 0x00, 0x1d, 0x1d, 0x1d, 0x1d, 0x1d },
};
#define NFADERS 0x1d

static const char *const names[0x22] = {
    "F1", "F2", "F3", "F4", "MENU", "TUNER", "METRO", "HISTORY",
    "RECMODE", "PHANTOM", "ASSIGN", "INPUT", "REVERB", "EQ", "HOME", "STOP",
    "PLAY", "REC", "<<|", "|>>", "REPEAT", "I/O", "UN/REDO",
    "REC1", "REC2", "REC3", "REC4", "REC5", "REC6", "REC7", "REC8",
    "POWER", "?", "FOOT",
};

/* (2.1) the events: a ring the tick fills and the app's task empties (one writer, one reader: no lock) */
#define EV_N 32
static struct panel_event evbuf[EV_N];
static volatile uint32_t ev_w, ev_r;
static rt_sem evs;                             /* given by the tick when it posted: panel_get waits on it */
static uint8_t ev_new;                         /* (the tick) posted in this pass */
volatile uint8_t panel_on;                     /* panel_start .. panel_suspend (rt_cf.S reads it: no call when 0) */
/* (2.0) the jog's state, read every tick by rt_cf.S (jog): {A as 0 / -1, its candidate, the edges}, its count */
int32_t panel_jog_st[3];
volatile int32_t panel_jog_cnt;
static volatile uint32_t keys_stable;          /* bit = row*4+col */
static uint32_t keys_prev;
static volatile uint16_t fader_raw[NFADERS];
static volatile uint8_t  fader7[NFADERS];
volatile uint32_t panel_fader_gen;                /* (k2.1) fader7's changes, counted (kernel.h) */
static uint16_t fader_f[NFADERS];              /* filtered, <<4 */
static uint8_t  fader_logged[NFADERS];
static uint32_t fader_log_t[NFADERS];
static volatile int fader_log_on;
static volatile int fader_last = -1;
static volatile uint32_t fader_last_t;
static uint32_t adc_rounds;
static volatile uint16_t led_mask;
static volatile int led_named = 1;             /* 0 while the raw test owns them */
static volatile uint32_t scans;
static int row, adc_state;
static uint16_t row_t;                     /* (1.56) prof_t() when the row (and the analog mux) last switched */
static volatile uint32_t adc_late;         /* reads put off: the row had not settled (panel_adc_late) */
#define ROW_SETTLE_T (PROF_HZ / 1000u * 3u / 2u)   /* 1.5 ms of real time a row is held before it is read (in
                                                     * prof_t counts: 13,125 of the 16-bit 7.5 ms span) */
/* (1.56) the scan every PANEL_MS (was 1 ms: ~5 % of the CPU when it was a task); the jog stays at 1 ms in the tick
 * itself (rt_cf.S jog).  (2.1) rt_cf.S PANEL_T is the same count */
#define PANEL_MS  2
#define ROW_DWELL 1               /* passes per row: 2 ms a row (1 ms mixed pots, v0.16; 3 ms was slow) */

const char *key_name(uint8_t c)
{
    if (c < sizeof names / sizeof names[0])
        return names[c];
    if (c == K_JOG)
        return "JOG";
    return "?";
}

static void post(uint8_t type, uint8_t code, int16_t val)   /* (the tick) */
{
    uint32_t w = ev_w;
    if (w - ev_r >= EV_N)
        return;                                /* full: lost, as the queue's send with no wait */
    evbuf[w % EV_N].type = type;
    evbuf[w % EV_N].code = code;
    evbuf[w % EV_N].value = val;
    __asm volatile ("" ::: "memory");
    ev_w = w + 1;
    ev_new = 1;
}

static inline uint32_t mask4(void)
{
    uint32_t sr;
    __asm volatile ("move.w %%sr,%0\n\tmove.w #0x2400,%%sr" : "=d"(sr) :: "memory", "cc");
    return sr;
}
static inline void unmask(uint32_t sr) { __asm volatile ("move.w %0,%%sr" :: "d"(sr) : "memory", "cc"); }

/* the fader moves the tick saw, logged here (a task: klog may wait) */
static volatile uint32_t fader_lg;             /* the ids moved */
static uint8_t fader_lg_from[32], fader_lg_to[32];
static void fader_log_flush(void)
{
    uint32_t m, sr;
    int id;
    if (!fader_lg)
        return;
    sr = mask4();
    m = fader_lg;
    fader_lg = 0;
    unmask(sr);
    for (id = 0; m; id++, m >>= 1)
        if (m & 1)
            klog("pot %02u: %3u->%3u", id, fader_lg_from[id], fader_lg_to[id]);
}

/* (the app's task) the next event; it waits up to timeout ticks for one */
int panel_get(struct panel_event *ev, uint32_t timeout)
{
    uint32_t end = rt_ticks + timeout, left = timeout;
    for (;;) {
        uint32_t r = ev_r;
        fader_log_flush();
        if (r != ev_w) {
            *ev = evbuf[r % EV_N];
            __asm volatile ("" ::: "memory");
            ev_r = r + 1;
            return 1;
        }
        if (timeout != portMAX_DELAY) {
            int32_t d = (int32_t)(end - rt_ticks);
            if (d <= 0)
                return 0;
            left = (uint32_t)d;
        }
        rt_sem_take(&evs, left);               /* an event, an old give (the ring read since), or the time */
    }
}

int32_t  panel_jog_total(void)   { return panel_jog_cnt; }
uint32_t panel_keys_down(void)   { return keys_stable; }
uint32_t panel_scans(void)       { return scans; }
uint8_t  panel_fader(int id)     { return (id >= 0 && id < NFADERS) ? fader7[id] : 0; }
uint16_t panel_fader_raw(int id) { return (id >= 0 && id < NFADERS) ? fader_raw[id] : 0; }
void     panel_leds(uint16_t m)  { led_mask = m; led_named = 0; }   /* raw test access */
void     panel_led_gpio(int on)  { gpio_out_modify(LED_GPIO_BIT, on ? LED_GPIO_BIT : 0); }

/*
 * Named LEDs.  Bits of the shift register from the stock tables (led id ->
 * bit 0x33930, key -> led 0x352ac of the factory test, FUN_00033d64):
 * REC1..8 = bits 0..7, POWER 8, PHANTOM 9, INPUT 10, ASSIGN 11,
 * UN/REDO 12+13 (two bits), REC 14.  Modes like the stock: on, slow and
 * fast blink.
 */
static const uint16_t led_bits[LED_COUNT] = {
    0x0001, 0x0002, 0x0004, 0x0008, 0x0010, 0x0020, 0x0040, 0x0080,
    0x0100, 0x0200, 0x0400, 0x0800, 0x3000, 0x4000,
};
static volatile uint8_t led_mode[LED_COUNT];
volatile uint32_t panel_led_gen;                  /* (k2.1) led_set's changes, counted (kernel.h) */
/* (2.1) the modes as three masks, kept by led_set: the tick ORs them, no loop over the LEDs every pass */
static volatile uint16_t led_on, led_slow, led_fast;

const char *led_name(int id)
{
    static const char *const n[LED_COUNT] = {
        "REC1", "REC2", "REC3", "REC4", "REC5", "REC6", "REC7", "REC8",
        "POWER", "PHANTOM", "INPUT", "ASSIGN", "UN/REDO", "REC",
    };
    return (id >= 0 && id < LED_COUNT) ? n[id] : "?";
}

void led_set(int id, int mode)
{
    if (id >= 0 && id < LED_COUNT && led_mode[id] != (uint8_t)mode) {
        uint16_t b = led_bits[id];
        uint32_t sr = mask4();               /* (the tick reads the three together) */
        led_mode[id] = (uint8_t)mode;
        panel_led_gen++;
        led_on = (uint16_t)((led_on & ~b) | (mode == LED_ON ? b : 0));
        led_slow = (uint16_t)((led_slow & ~b) | (mode == LED_BLINK ? b : 0));
        led_fast = (uint16_t)((led_fast & ~b) | (mode == LED_FAST ? b : 0));
        unmask(sr);
    }
    led_named = 1;
}

int led_get(int id)
{
    return (id >= 0 && id < LED_COUNT) ? led_mode[id] : 0;
}

/* LED of a key (factory test table 0x352ac), -1 if none */
int key_led(uint8_t code)
{
    if (code >= K_REC1 && code <= K_REC8) return LED_REC1 + (code - K_REC1);
    switch (code) {
    case K_PHANTOM: return LED_PHANTOM;
    case K_INPUT:   return LED_INPUT;
    case K_ASSIGN:  return LED_ASSIGN;
    case K_UNREDO:  return LED_UNREDO;
    case K_REC:     return LED_RECKEY;
    case K_POWER:   return LED_POWER;
    }
    return -1;
}

static void led_compose(uint32_t t)
{
    uint16_t m = led_on;
    if (!led_named)
        return;
    if ((t / 500) & 1) m |= led_slow;
    if ((t / 125) & 1) m |= led_fast;
    led_mask = m;
}

uint32_t panel_misc_inputs(void)
{
    return (GPIO_READ & (JOG_A_BIT | JOG_B_BIT | SW19_BIT | USB_DET_BIT | SD_DET_BIT | SD_DOOR_BIT)) |
           ((GPIO1_READ & POWER_KEY_BIT) ? 1 : 0) | ((GPIO1_READ & FOOT_BIT) ? 2 : 0);
}

/* ---- jog: quadrature, counted on every edge of A (FUN_000332d8) ---- */
static int32_t jog_posted;           /* panel_jog_cnt already posted (the task) */

/* (1.56) the jog's quadrature from the tick interrupt, every 1 ms, while the panel task itself runs every PANEL_MS;
 * (2.0) read by the tick itself (rt_cf.S jog: A as the sign, B bit 23).  panel_jog_cnt is written there only, the
 * task posts what it has not posted yet */
_Static_assert(JOG_A_BIT == 1UL << 31 && JOG_B_BIT == 1UL << 23, "rt_cf.S jog");

static void post_jog(void)           /* (the tick) the detents counted since the last post */
{
    int32_t d = panel_jog_cnt - jog_posted;
    if (d && EV_N - (ev_w - ev_r) > 4) {
        post(EV_JOG, K_JOG, (int16_t)d);
        jog_posted += d;
    }
}

/* ---- key matrix ---- */
static uint8_t rep_code = K_NONE;
static uint32_t rep_t;

static void scan_row(int r)
{
    uint32_t cols = ~GPIO1_READ & COL_MASK;   /* active low */
    int c;
    for (c = 0; c < 4; c++) {
        uint32_t bit = 1UL << (r * 4 + c);
        uint32_t now = (cols & COLBIT(c)) ? bit : 0;
        uint32_t prev = keys_prev & bit;
        keys_prev = (keys_prev & ~bit) | now;
        if (now != prev || now == (keys_stable & bit))
            continue;                          /* not stable yet / no change */
        keys_stable = (keys_stable & ~bit) | now;
        uint8_t code = keymap[r][c];
        if (code == K_NONE)
            continue;
        if (now) {
            post(EV_PRESS, code, 0);
            rep_code = code;
            rep_t = 0;
        } else {
            post(EV_RELEASE, code, 0);
            if (rep_code == code)
                rep_code = K_NONE;
        }
    }
}

static void do_repeat(void)
{
    if (rep_code == K_NONE)
        return;
    rep_t += PANEL_MS;
    if (rep_t >= 500 && (rep_t - 500) % 100 == 0)
        post(EV_REPEAT, rep_code, 0);
}

/* ---- faders / knobs (FUN_00033494) ---- */
static void scan_adc(int r)
{
    uint8_t id = adcmap[adc_state][r];
    uint16_t v = ADVALUE;

    if (v == 0) {
        /* the stock scanner falls back to a digital input for these */
        uint32_t d;
        switch (adc_state) {
        case 0: case 3: d = GPIO1_READ & (1UL << 6); break;
        case 1: case 4: d = GPIO1_READ & (1UL << 7); break;
        default:        d = GPIO_READ & (1UL << 28); break;
        }
        v = d ? 0x0fff : 0;
    }
    if (id < NFADERS) {
        uint16_t x = (uint16_t)(0x0fff - (v & 0x0fff));
        fader_raw[id] = x;
        {   /* adaptive: a real move (> ~3 steps of 127) jumps straight to the
             * reading, small changes (noise) are smoothed */
            int diff = (int)(x << 4) - (int)fader_f[id];
            if (diff > (96 << 4) || diff < -(96 << 4)) fader_f[id] = (uint16_t)(x << 4);
            else fader_f[id] = (uint16_t)(fader_f[id] + (diff >> 2));
        }
        /* 12 bit -> 0..127; measured range of the pots ~150..3930 */
        int xs = (fader_f[id] >> 4) - 150;
        xs = xs <= 0 ? 0 : (xs * 2202) >> 16;     /* * 127 / 3780 without a division */
        uint8_t n = (uint8_t)(xs > 127 ? 127 : xs);
        if ((n > fader7[id] + 1 || n + 1 < fader7[id] || n == 0 || n == 127) && n != fader7[id]) {
            fader7[id] = n;                               /* +-1 hysteresis */
            panel_fader_gen++;                            /* (k2.1) ctl_poll: nothing moved, one read */
        }
        /* mapping aid: log real movements (>= 12 steps), not noise */
        uint32_t now = rt_ticks;
        int d = (int)fader7[id] - (int)fader_logged[id];
        if (adc_rounds < 20) {
            fader_logged[id] = fader7[id];          /* settle after boot */
        } else if ((d >= 12 || d <= -12) && now - fader_log_t[id] > 150) {
            if (fader_log_on) {                     /* (2.1) logged by panel_get, in the app's task */
                fader_lg_from[id] = fader_logged[id];
                fader_lg_to[id] = fader7[id];
                fader_lg |= 1u << id;
            }
            fader_logged[id] = fader7[id];
            fader_log_t[id] = now;
            fader_last = id;
            fader_last_t = now;
        }
    }
    if (r == 7) {
        if (adc_state == 4)
            adc_rounds++;
        adc_state = (adc_state + 1) % 5;
        uint16_t cfg = ADCONFIG & 0xfcff;
        if (adc_state == 1 || adc_state == 4)
            cfg |= 0x0100;
        else if (adc_state == 2)
            cfg |= 0x0200;
        ADCONFIG = cfg | 0x0080;
        gpio1_out_modify(1UL << 19, adc_state >= 3 ? (1UL << 19) : 0);
    }
}

/* ---- LED shift register on QSPI CS0 (FUN_000336c4) ---- */
static void led_out(void)
{
    static uint16_t sent = 0xffff;           /* (led_enable: all off) */
    uint16_t w = (uint16_t)~led_mask;
    if (w == sent)                           /* (2.1) unchanged: nothing (was a resend every 64 passes) */
        return;
    if (qspi_led(w))                         /* (2.1) through the QSPI's interrupt; not while a task holds the bus */
        sent = w;
}

/* ---- POWER key / foot switch: slow debounce (40 ms) ---- */
struct slow { int state, cand, cnt; };
static struct slow pwr, foot;

static int slow_update(struct slow *s, int now)
{
    if (now == s->state) { s->cnt = 0; return 0; }
    if (now != s->cand) { s->cand = now; s->cnt = 0; return 0; }
    if ((s->cnt += PANEL_MS) < 40) return 0;
    s->state = now; s->cnt = 0;
    return 1;
}

/* diagnostics: stop / restart the scan (keys, pots, LEDs; the jog keeps counting) */
void panel_suspend(int on) { panel_on = !on; }

/* (2.1) one pass of the scan, from the tick (rt_cf.S, every PANEL_T ticks while panel_on; IPL 3, the kernel's
 * stack): what the panel task did each period.  Returns 1 when it woke the task waiting for an event: the tick looks
 * for a switch. */
int panel_tick(void)
{
    static uint32_t t;
    static int dwell;
    uint32_t g1;
    ev_new = 0;
    post_jog();
    t += PANEL_MS;                           /* (t in ms: the LEDs' blink) */
    if (t % (2 * PANEL_MS) == 0) {           /* the LEDs every 4 ms (were 5) */
        led_compose(t);
        led_out();
    }
    /* each row (key matrix + analog mux) is held ROW_DWELL passes and read
     * at the end: with 1 ms the ADC still carried part of the previous
     * channel (v0.16 log: every pot also "moved" the next id) */
    /* (1.56) and for ROW_SETTLE_T of real time: when the task ran late (the
     * scheduler suspended, a long interrupt), vTaskDelayUntil caught up in
     * passes back to back and the row was read right after the switch: the
     * ADC still held the previous pot, a jump that the application took
     * for a move (SLOOP: parameters set with nobody touching them).  (2.1)
     * From the tick there is no catching up, a tick held off long is still possible */
    if (++dwell >= ROW_DWELL) {
        if ((uint16_t)(prof_t() - row_t) < ROW_SETTLE_T) {
            adc_late++;
        } else {
            dwell = 0;
            scan_row(row);
            scan_adc(row);
            row = (row + 1) & 7;
            gpio1_out_modify(ROW_MASK, ROW_BITS(row));
            row_t = prof_t();
        }
    }
    do_repeat();

    g1 = GPIO1_READ;
    if (slow_update(&pwr, (g1 & POWER_KEY_BIT) != 0))
        post(pwr.state ? EV_PRESS : EV_RELEASE, K_POWER, 0);
    if (slow_update(&foot, (g1 & FOOT_BIT) != 0))
        post(foot.state ? EV_PRESS : EV_RELEASE, K_FOOT, 0);
    scans++;
    return ev_new ? (int)rt_sem_give_isr(&evs) : 0;
}

void panel_fader_log(int on) { fader_log_on = on; }
uint32_t panel_adc_late(void) { return adc_late; }

/* Mapping measured on the unit (v0.16, pots turned in order):
 * track t (0..7): VOL = id 20+t, PAN = id 12+t, REVERB = id 4+t;
 * MASTER = id 2.  INPUT A/B gain knobs are analog (not read). */
uint8_t panel_pot(int track, int kind)
{
    static const uint8_t base[3] = { 20, 12, 4 };
    if (track < 0 || track > 7 || kind < 0 || kind > 2)
        return 0;
    return fader7[base[kind] + track];
}

uint8_t panel_master(void) { return fader7[2]; }

int panel_fader_last(uint32_t max_age)
{
    if (fader_last < 0 || rt_ticks - fader_last_t > max_age)
        return -1;
    return fader_last;
}

/* first word to the LEDs (all off), then enable the outputs, like the end
 * of the stock app_entry (FUN_00033cc4 + FUN_0000d64c(1)) */
static void led_enable(void)
{
    uint16_t w = 0xffff;                       /* active low: all off */
    qspi_lock(WAIT_FOREVER);
    qspi_xfer(QSPI_LED, &w, 1);
    qspi_unlock();
    gpio1_out_modify(LED_OE_BIT, 0);
}

void panel_init(void)
{
    klog("ADCONFIG %04x ADVALUE %04x", ADCONFIG, ADVALUE);
    rt_sem_init(&evs, 1);
    panel_jog_st[0] = panel_jog_st[1] = -((int32_t)GPIO_READ < 0);   /* JOG_A_BIT, bit 31: 0 / -1 */
    pwr.state = pwr.cand = (GPIO1_READ & POWER_KEY_BIT) != 0;
    foot.state = foot.cand = (GPIO1_READ & FOOT_BIT) != 0;
    row = 0;
    adc_state = 0;
    gpio1_out_modify(ROW_MASK, ROW_BITS(0));
    ADCONFIG = (uint16_t)((ADCONFIG & 0xfcff) | 0x0080);
    gpio1_out_modify(1UL << 19, 0);
    led_enable();
}

/* the tick scans from its next pass (rt_start: the tick's first); panel_tick never uses the EMAC (tools/kcheck.py
 * checks it: the tick saves no EMAC register) */
void panel_start(void) { panel_on = 1; }
