/* PADLOOP: the DP-008EX's panel as the SP-404MKII's controls (spkeys.h, SP404.md).
 *
 *   ASSIGN SHIFT      MENU VALUE (press)    HOME EXIT          IO REMAIN       UN/REDO HOLD
 *   REC REC           REC MODE RESAMPLE     TUNER MARK         PHANTOM PATTERN SELECT
 *   METRO PATTERN EDIT, ASSIGN + METRO RECORD SETTING          REPEAT ROLL     INPUT EXT SOURCE
 *   REVERB BUS FX (held + pads 1-5: DIRECT FX 1-5)             EQ MFX          FOOT the looper
 *   F1-F4 BPM SYNC, GATE, LOOP, REVERSE; TRACK EDIT: their other page: PITCH/SPEED, START/END, COPY, DEL
 *   (a screen of its own: F1 PITCH/SPEED, F3 COPY, F4 DEL on either page)
 *   TRACK EDIT held + ASSIGN + pad: SHIFT + pad 9-16
 *   <<| |>> the banks (a page: its rows; ASSIGN + them the banks; a screen of its own: the banks, ASSIGN + rows)
 *   PLAY / STOP the pattern, PLAY held + <<| |>> a bar back / on
 */
#include "kernel.h"
#include "spkeys.h"

enum { ANY, SOFT_A, SOFT_B, SH, NOSH, W_PLAY };   /* when an entry holds */
#define IN(c) (1u << (c))
#define ALL   (IN(CTX_TOP) | IN(CTX_PAGE) | IN(CTX_MODAL))
static const struct { int8_t sp; uint8_t code, when, ctx; } MAP[] = {   /* the first that holds */
    { SP_REW, K_REW, W_PLAY, ALL },             { SP_FF, K_FFWD, W_PLAY, ALL },
    { SP_UP, K_REW, NOSH, IN(CTX_PAGE) },       { SP_DOWN, K_FFWD, NOSH, IN(CTX_PAGE) },
    { SP_UP, K_REW, SH, IN(CTX_MODAL) },        { SP_DOWN, K_FFWD, SH, IN(CTX_MODAL) },
    { SP_BANK_DN, K_REW, ANY, ALL },            { SP_BANK_UP, K_FFWD, ANY, ALL },
    { SP_PITCH, K_F1, ANY, IN(CTX_MODAL) },     { SP_COPY, K_F3, ANY, IN(CTX_MODAL) },
    { SP_DEL, K_F4, ANY, IN(CTX_MODAL) },
    { SP_BPM_SYNC, K_F1, SOFT_A, ALL },         { SP_GATE, K_F2, SOFT_A, ALL },
    { SP_LOOP, K_F3, SOFT_A, ALL },             { SP_REVERSE, K_F4, SOFT_A, ALL },
    { SP_PITCH, K_F1, SOFT_B, ALL },            { SP_START_END, K_F2, SOFT_B, ALL },
    { SP_COPY, K_F3, SOFT_B, ALL },             { SP_DEL, K_F4, SOFT_B, ALL },
    { SP_REC_SET, K_METRO, SH, ALL },           { SP_PTN_EDIT, K_METRO, ANY, ALL },
    { SP_SHIFT, K_ASSIGN, ANY, ALL },           { SP_VALUE, K_MENU, ANY, ALL },
    { SP_EXIT, K_HOME, ANY, ALL },              { SP_REMAIN, K_IO, ANY, ALL },
    { SP_HOLD, K_UNREDO, ANY, ALL },            { SP_REC, K_REC, ANY, ALL },
    { SP_RESAMPLE, K_RECMODE, ANY, ALL },       { SP_MARK, K_TUNER, ANY, ALL },
    { SP_PTN_SELECT, K_PHANTOM, ANY, ALL },     { SP_ROLL, K_REPEAT, ANY, ALL },
    { SP_EXT_SRC, K_INPUT, ANY, ALL },          { SP_BUS_FX, K_REVERB, ANY, ALL },
    { SP_MFX, K_EQ, ANY, ALL },                 { SP_PADS_HI, K_TRACK_EDIT, ANY, ALL },
    { SP_PLAY, K_PLAY, ANY, ALL },              { SP_STOP, K_STOP, ANY, ALL },
    { SP_FOOT, K_FOOT, ANY, ALL },
};
#define NMAP ((int)(sizeof MAP / sizeof MAP[0]))

static uint8_t page, ctx;
/* the control + 1 each key held was pressed as, 0 up: kept by the events (sp_key, sp_key_up), so a key counts as held
 * as it was when the event looked at came in, however late the UI reads it (pads and keys come in one queue) */
static int8_t was[64];
static uint8_t n_was;                     /* how many are held: none is the common case (sp_down is asked every loop) */

static void set_was(uint8_t code, int v)
{
    if (code >= sizeof was) return;
    n_was = (uint8_t)(n_was + (v != 0) - (was[code] != 0));
    was[code] = (int8_t)v;
}

static int held(uint8_t code) { return code < sizeof was && was[code]; }

static int holds(int i)
{
    if (!(MAP[i].ctx & IN(ctx))) return 0;
    switch (MAP[i].when) {
    case SOFT_A: return !page;
    case SOFT_B: return page;
    case SH: return held(K_ASSIGN);
    case NOSH: return !held(K_ASSIGN);
    case W_PLAY: return held(K_PLAY);
    }
    return 1;
}

static int find(uint8_t code)
{
    int i;
    for (i = 0; i < NMAP; i++)
        if (MAP[i].code == code && holds(i)) return MAP[i].sp;
    return SP_NONE;
}

void sp_context(int c) { ctx = (uint8_t)c; }

int sp_key(uint8_t code)                  /* (a repeat: what its press was) */
{
    int s;
    if (held(code)) return was[code] - 1;
    s = find(code);
    set_was(code, s + 1);
    return s;
}

int sp_key_up(uint8_t code)
{
    int s = held(code) ? was[code] - 1 : find(code);
    set_was(code, 0);
    return s;
}

/* a key's bit in panel_keys_down(): row x 4 + column of the panel's matrix (kernel/src/panel.c keymap) */
static int key_down(uint8_t code)
{
    static const uint8_t ROW1[7] = { 0, 1, 3, 2, 4, 5, 6 };   /* REC MODE, PHANTOM, ASSIGN, INPUT, REVERB, EQ, HOME */
    int b;
    if (code <= K_TRACK_EDIT) b = 4 * code;
    else if (code <= K_HOME) b = 4 * ROW1[code - K_RECMODE] + 1;
    else if (code <= K_UNREDO) b = 4 * (code - K_STOP) + 2;
    else if (code <= K_REC8) b = 4 * (code - K_REC1) + 3;
    else return 0;
    return (int)(panel_keys_down() >> b & 1u);
}

void sp_sync(void)                        /* (no event waits) the keys whose press or release a dialog took */
{
    uint8_t c;
    for (c = 0; c < K_REC1; c++) {
        int d = key_down(c);
        if (d != (was[c] != 0)) { if (d) (void)sp_key(c); else set_was(c, 0); }
    }
}

int sp_code(int sp)                       /* (the LEDs ask it every 30 ms: looked up once) */
{
    static uint8_t code[64], known;
    int i;
    if (!known) {
        for (i = NMAP - 1; i >= 0; i--)   /* (the first entry of each stays) */
            if (MAP[i].sp >= 0 && MAP[i].sp < (int)sizeof code) code[MAP[i].sp] = MAP[i].code;
        known = 1;
    }
    return sp >= 0 && sp < (int)sizeof code ? code[sp] : 0;
}

int sp_down(int sp)
{
    int i;
    if (!n_was) return 0;
    for (i = 0; i < NMAP; i++)
        if (MAP[i].sp == sp && held(MAP[i].code) && was[MAP[i].code] - 1 == sp) return 1;
    return 0;
}

uint32_t sp_state(void) { return panel_keys_down(); }
int sp_pad(uint8_t code) { return code >= K_REC1 && code <= K_REC8 ? code - K_REC1 : -1; }
int sp_pad_down(int k) { return k >= 0 && k < 8 && key_down((uint8_t)(K_REC1 + k)); }

int sp_soft(int i) { return i >= 0 && i < 4 ? find((uint8_t)(K_F1 + i)) : SP_NONE; }
void sp_soft_page(void) { page ^= 1; }

/* (k2.1) an LED is set only when it changes, or when another hand moved one (the kernel's screens: panel_led_gen) */
static void led(int id, int mode)
{
    static uint8_t shown[LED_COUNT];      /* mode + 1; 0 not known */
    static uint32_t gen;
    int i;
    if (gen != panel_led_gen) {
        for (i = 0; i < LED_COUNT; i++) shown[i] = 0;
        gen = panel_led_gen;
    }
    if (id < 0 || id >= LED_COUNT || shown[id] == mode + 1) return;
    led_set(id, mode);
    shown[id] = (uint8_t)(mode + 1);
    gen = panel_led_gen;
}

void sp_led(int sp, int mode)
{
    int c = sp_code(sp);
    if (c) led(key_led((uint8_t)c), mode);
}

void dev_pad_led(int k, int mode) { if (k >= 0 && k < 8) led(LED_REC1 + k, mode); }
