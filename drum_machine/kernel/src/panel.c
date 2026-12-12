/*
 * Front panel: key matrix, jog wheel, faders/knobs (ADC through the analog
 * mux), LED shift register, POWER key and foot switch.
 *
 * One scan step per 1 ms tick, in the same order as the stock scanner
 * FUN_00033e20: jog, keys of the selected row, ADC of the selected row,
 * then select the next row (the 3 row lines also address the analog mux).
 */
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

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
static const uint32_t colmask[4] = { 1UL << 4, 1UL << 5, 1UL << 16, 1UL << 20 };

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

static QueueHandle_t evq;
static volatile int32_t  jog_total;
static volatile uint32_t keys_stable;          /* bit = row*4+col */
static uint32_t keys_prev;
static volatile uint16_t fader_raw[NFADERS];
static volatile uint8_t  fader7[NFADERS];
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
static uint32_t row_t;                     /* (1.56) cpu_us() when the row (and the analog mux) last switched */
static volatile uint32_t adc_late;         /* reads put off: the row had not settled (panel_adc_late) */
#define ROW_SETTLE_US 1500                 /* real time a row is held before it is read */
/* (1.56) the task runs every PANEL_MS (was 1 ms: ~5 % of the CPU, the wake-ups and the scheduler's code from the
 * SDRAM each time); the jog stays at 1 ms in the tick interrupt (scan_jog) */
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

static void post(uint8_t type, uint8_t code, int16_t val)
{
    struct panel_event ev = { type, code, val };
    xQueueSend(evq, &ev, 0);
}

int panel_get(struct panel_event *ev, uint32_t timeout)
{
    return xQueueReceive(evq, ev, timeout) == pdTRUE;
}

int32_t  panel_jog_total(void)   { return jog_total; }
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
    if (id >= 0 && id < LED_COUNT)
        led_mode[id] = (uint8_t)mode;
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
    uint16_t m = 0;
    int i;
    if (!led_named)
        return;
    for (i = 0; i < LED_COUNT; i++) {
        switch (led_mode[i]) {
        case LED_ON:    m |= led_bits[i]; break;
        case LED_BLINK: if ((t / 500) & 1) m |= led_bits[i]; break;
        case LED_FAST:  if ((t / 125) & 1) m |= led_bits[i]; break;
        }
    }
    led_mask = m;
}

uint32_t panel_misc_inputs(void)
{
    return (GPIO_READ & (JOG_A_BIT | JOG_B_BIT | SW19_BIT | USB_DET_BIT | SD_DET_BIT | SD_DOOR_BIT)) |
           ((GPIO1_READ & POWER_KEY_BIT) ? 1 : 0) | ((GPIO1_READ & FOOT_BIT) ? 2 : 0);
}

/* ---- jog: quadrature, counted on every edge of A (FUN_000332d8) ---- */
static int jog_a, jog_cand, jog_cnt;
static int32_t jog_posted;           /* jog_total already posted (the task) */
static int jog_half;                 /* edges counted towards the next detent */

/* (1.56) the jog's quadrature from the tick interrupt (vApplicationTickHook, every 1 ms): a few instructions, no
 * task switch, while the panel task itself runs every PANEL_MS.  jog_total is written here only, the task posts
 * what it has not posted yet */
static void scan_jog(void)
{
    uint32_t g = GPIO_READ;
    int a = (g & JOG_A_BIT) != 0, b = (g & JOG_B_BIT) != 0;

    if (a == jog_a) {
        jog_cnt = 0;
    } else if (a == jog_cand && ++jog_cnt >= 1) {   /* 2 equal samples */
        jog_a = a;
        jog_cnt = 0;
        int step = (a == b) ? -1 : 1;
        /* one detent = two edges of A (measured: one click moved lists by
         * two): emit one step per two edges in the same direction */
        if ((jog_half > 0 && step < 0) || (jog_half < 0 && step > 0))
            jog_half = 0;
        jog_half += step;
        if (jog_half >= 2 || jog_half <= -2) {
            step = jog_half / 2;
            jog_half = 0;
            jog_total += step;
        }
    } else {
        jog_cand = a;
        jog_cnt = 0;
    }
}
void vApplicationTickHook(void) { scan_jog(); }

static void post_jog(void)           /* (the task) the detents counted since the last post */
{
    int32_t d = jog_total - jog_posted;
    if (d && uxQueueSpacesAvailable(evq) > 4) {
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
        uint32_t now = (cols & colmask[c]) ? bit : 0;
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
        if (n > fader7[id] + 1 || n + 1 < fader7[id] || n == 0 || n == 127)
            fader7[id] = n;                               /* +-1 hysteresis */
        /* mapping aid: log real movements (>= 12 steps), not noise */
        uint32_t now = xTaskGetTickCount();
        int d = (int)fader7[id] - (int)fader_logged[id];
        if (adc_rounds < 20) {
            fader_logged[id] = fader7[id];          /* settle after boot */
        } else if ((d >= 12 || d <= -12) && now - fader_log_t[id] > 150) {
            if (fader_log_on)
                klog("pot %02u: %3u->%3u", id, fader_logged[id], fader7[id]);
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
    static uint16_t sent = 0xffff;
    static uint32_t n;
    uint16_t w = (uint16_t)~led_mask;
    if (w == sent && (++n & 63)) return;     /* unchanged: resend now and then only */
    sent = w;
    if (qspi_lock(0)) {
        qspi_xfer(QSPI_LED, &w, 1);
        qspi_unlock();
    }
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

static TaskHandle_t panel_th;

/* diagnostics: stop / restart the scan task (keys, pots, LEDs) */
void panel_suspend(int on)
{
    if (!panel_th) return;
    if (on) vTaskSuspend(panel_th); else vTaskResume(panel_th);
}

static void panel_task(void *arg)
{
    TickType_t last = xTaskGetTickCount();
    uint32_t t = 0;
    (void)arg;

    int dwell = 0;
    for (;;) {
        post_jog();
        t += PANEL_MS;                           /* (t in ms: the LEDs' blink) */
        if (t % (2 * PANEL_MS) == 0) {           /* the LEDs every 4 ms (were 5) */
            led_compose(t);
            led_out();
        }
        /* each row (key matrix + analog mux) is held ROW_DWELL ticks and read
         * at the end: with 1 ms the ADC still carried part of the previous
         * channel (v0.16 log: every pot also "moved" the next id) */
        /* (1.56) and for ROW_SETTLE_US of real time: when the task ran late (the
         * scheduler suspended, a long interrupt), vTaskDelayUntil caught up in
         * passes back to back and the row was read right after the switch: the
         * ADC still held the previous pot, a jump that the application took
         * for a move (SLOOP: parameters set with nobody touching them) */
        if (++dwell >= ROW_DWELL) {
            if (cpu_us() - row_t < ROW_SETTLE_US) {
                adc_late++;
            } else {
                dwell = 0;
                scan_row(row);
                scan_adc(row);
                row = (row + 1) & 7;
                gpio1_out_modify(ROW_MASK, ROW_BITS(row));
                row_t = cpu_us();
            }
        }
        do_repeat();

        uint32_t g1 = GPIO1_READ;
        if (slow_update(&pwr, (g1 & POWER_KEY_BIT) != 0))
            post(pwr.state ? EV_PRESS : EV_RELEASE, K_POWER, 0);
        if (slow_update(&foot, (g1 & FOOT_BIT) != 0))
            post(foot.state ? EV_PRESS : EV_RELEASE, K_FOOT, 0);
        scans++;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(PANEL_MS));
    }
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
    if (fader_last < 0 || xTaskGetTickCount() - fader_last_t > max_age)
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
    evq = xQueueCreate(32, sizeof(struct panel_event));
    jog_a = jog_cand = (GPIO_READ & JOG_A_BIT) != 0;
    pwr.state = pwr.cand = (GPIO1_READ & POWER_KEY_BIT) != 0;
    foot.state = foot.cand = (GPIO1_READ & FOOT_BIT) != 0;
    row = 0;
    adc_state = 0;
    gpio1_out_modify(ROW_MASK, ROW_BITS(0));
    ADCONFIG = (uint16_t)((ADCONFIG & 0xfcff) | 0x0080);
    gpio1_out_modify(1UL << 19, 0);
    led_enable();
}

void panel_start(void)
{
    xTaskCreate(panel_task, "panel", 512, NULL, configMAX_PRIORITIES - 1, &panel_th);
}
