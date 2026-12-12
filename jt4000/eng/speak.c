/*
 * SPEAK: the JT-4000 SDK's examples/speak in fixed point: a talking
 * typewriter.  LPC words (the 1978 Speak & Spell's method), each at a note,
 * make a sentence that plays back.  32 kHz through eng/xhost.c.
 *
 * Panel: WORD picks a word; a pad adds it after the cursor at the pad's note
 * (and says it).  SENTENCE shows the sentence: jog = cursor, pads = the
 * word's note, REC = say it, IO = delete it, UNDO-REDO = a pause after it.
 * VOICE holds the SDK's voice settings, speed and mouth size.  PLAY plays the
 * sentence (LOOP: again and again); while it plays, pads re-pitch the word
 * being spoken.  The presets are 8 sentences, kept with the engine's file.
 */
#include <string.h>
#include "xport.h"
#include "xlpc.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-const-variable"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "../engines/sdk/examples/speak/words.h"
#pragma GCC diagnostic pop

#define SENTENCE_MAX 32
#define SENTENCES 8
#define REST 0xFF
#define KEY_LOW 47
enum { OCTAVE, TONE, BREATH, ROUGH, VIBRATO, BEND, DOUBLE, SETTINGS };

enum { V_OCT, V_TONE, V_BREATH, V_ROUGH, V_VIB, V_BEND, V_DOUBLE, V_SPEED, V_SIZE, V_WORD, V_LOOP, NV };
static int16_t V[NV + 1];
#define PRESET_V NV                                     /* the sentence */
static const char *NAMES[WORD_COUNT];
static const char *const SENT_NAMES[SENTENCES] = { "SENTENCE 1", "SENTENCE 2", "SENTENCE 3", "SENTENCE 4",
                                                    "SENTENCE 5", "SENTENCE 6", "SENTENCE 7", "SENTENCE 8" };

/* ---- the speech engine ---- */
static struct {
    const uint8_t *volatile pending;
    volatile int32_t note, ratio, speed;                /* Q24 */
    const uint8_t *p;
    int frames, frames_left, ticks_left;
    volatile uint8_t active;
    uint8_t voiced, tail;
    int32_t k[XL_ORDER], dk[XL_ORDER], g, dg;          /* Q30 */
    struct xl_lattice lat;
    uint32_t phase, phase2, inc, inc2, lfo;             /* Q31 (phases), turns */
    int32_t amp, carry, lp, pole, pole_gain, breath, rough;   /* Q24 */
    int32_t cur, prev, acc;                             /* Q26, Q26, Q24 */
} E;
static int8_t setting[SETTINGS];

static void next_frame(void)
{
    int32_t tk[XL_ORDER], tg = 0, per;
    int v = E.voiced, i;
    if (E.pending) {
        E.p = E.pending + 1;
        E.frames = E.frames_left = E.pending[0];
        E.pending = 0;
        E.active = 1;
        E.tail = 0;
    }
    E.ticks_left = ((mx(E.speed, E.ratio) >> 8) * 160) >> 16;
    if (E.ticks_left < 16) E.ticks_left = 16;
    for (i = 0; i < XL_ORDER; i++) tk[i] = E.k[i];
    if (!E.active) {
        E.dg = E.g = 0;
        for (i = 0; i < XL_ORDER; i++) E.dk[i] = 0;
        return;
    }
    if (E.frames_left == 0) {
        if (E.tail) { E.active = 0; E.g = E.dg = 0; return; }
        E.tail = 1;
    } else {
        uint8_t head = *E.p++;
        int gain = head & 0x7F;
        v = (head & 0x80) != 0;
        E.frames_left--;
        if (gain) {
            int n = v ? XL_ORDER : XL_ORDER_UNVOICED;
            for (i = 0; i < XL_ORDER; i++) tk[i] = xl_coef(i < n ? (int8_t)*E.p++ : 0);
            tg = xl_gain_tab[gain];
        }
    }
    if (v != E.voiced || E.g < 107)
        for (i = 0; i < XL_ORDER; i++) E.k[i] = tk[i];
    E.voiced = (uint8_t)v;
    per = xd_div(1, E.ticks_left, 30);
    for (i = 0; i < XL_ORDER; i++) E.dk[i] = m31((tk[i] >> 1) - (E.k[i] >> 1), per) * 4;
    E.dg = m31(tg - E.g, per) * 2;
}

/* a pulse when the phase passes 1, placed between two samples */
static int32_t pulse(uint32_t *phase, uint32_t inc, int32_t *carry)
{
    uint32_t ph = *phase + inc;
    int32_t late;
    *phase = ph & 0x7fffffffu;
    if (!(ph & 0x80000000u)) return 0;
    late = xd_div((int32_t)*phase, (int32_t)inc, 24);
    *carry += E.amp - mx(E.amp, late);
    return mx(E.amp, late) | 1;                         /* | 1: it happened */
}

static int32_t tick(void)                               /* Q26 */
{
    int32_t e, s, c = 0, d;
    int i;
    if (--E.ticks_left <= 0) next_frame();
    E.g += E.dg;
    for (i = 0; i < XL_ORDER; i++) E.k[i] += E.dk[i];
    e = E.carry;
    E.carry = 0;
    if (E.voiced) {
        d = pulse(&E.phase, E.inc, &c);
        if (d) {
            int32_t ph;
            e += d & ~1;
            ph = (int32_t)E.phase + mx(E.rough, xd_rand()) * 128;      /* an uneven period */
            E.phase = ph < 0 ? 0 : (uint32_t)ph;
        }
        if (E.inc2) {
            d = pulse(&E.phase2, E.inc2, &c);
            if (d) e += d & ~1;
        }
        E.carry = c;
        E.lp = e + mx(E.pole, E.lp);
        e = mx(E.pole_gain, E.lp);
        e += mx(E.breath, mx(XF(1.732), xd_rand()) - e);
    } else e += mx(XF(1.732), xd_rand());
    s = m31(e, E.g) * 8;
    return xl_lattice_next(&E.lat, E.k, s);
}

static void render(int16_t *out, int n);

static void say(int word, int note)
{
    E.note = note * X1;
    E.pending = &WORD_DATA[WORD_AT[word]];
}
static int speaking(void) { return E.active || E.pending; }

/* ---- the sentences ---- */
typedef struct { uint8_t word, note; } slot_t;
typedef struct { slot_t s[SENTENCE_MAX]; uint8_t length, pad[3]; } sentence_t;
static sentence_t book[SENTENCES];
static int cur_s, cursor = -1;
#define S (book[cur_s])

static int find(const char *name)
{
    int w;
    for (w = 0; w < WORD_COUNT; w++)
        if (!strcmp(WORD_NAMES[w], name)) return w;
    return 0;
}

static void insert(int word, int note)
{
    int i;
    if (S.length >= SENTENCE_MAX) return;
    for (i = S.length; i > cursor + 1; i--) S.s[i] = S.s[i - 1];
    S.s[++cursor].word = (uint8_t)word;
    S.s[cursor].note = (uint8_t)note;
    S.length++;
}

static void backspace(void)
{
    int i;
    if (cursor < 0) return;
    for (i = cursor; i < S.length - 1; i++) S.s[i] = S.s[i + 1];
    S.length--;
    cursor--;
}

/* ---- playback: the SDK's main loop, every 8 ms ---- */
static volatile uint8_t playing, loop_on;
static volatile int play = -1;
static uint32_t wait_until, blocks;

static void control(void)
{
    uint32_t t = blocks * 2;
    if (!playing || speaking() || t < wait_until) return;
    play++;
    if (play >= S.length) {
        play = -1;
        if (loop_on && S.length) wait_until = t + (uint32_t)(mx(260 << 16, E.speed) >> 16);
        else playing = 0;
    } else if (S.s[play].word == REST) {
        wait_until = t + (uint32_t)(mx(220 << 16, E.speed) >> 16);
    } else {
        say(S.s[play].word, S.s[play].note);
        wait_until = t + (uint32_t)(mx(40 << 16, E.speed) >> 16);
    }
}

static void render(int16_t *out, int n)
{
    int32_t step, through, semis, amp_q;
    int i, two;
    if ((blocks++ & 3) == 0) control();
    step = E.ratio / 4;
    through = E.frames ? X1 - xd_div(E.frames_left, E.frames, 24) : 0;
    E.lfo += 64 * xd_hz_inc((int32_t)(5.5 * 65536));
    semis = 12 * X1 * setting[OCTAVE] + mx(XF(0.07) * setting[VIBRATO], xd_sin(E.lfo))
          + mx(XF(0.7) * setting[BEND], through - X1 / 2);
    E.inc = (uint32_t)xd_div(xd_note_hz(E.note + semis), mx(8000 << 16, E.ratio), 31);
    if (E.inc > (uint32_t)C31(0.45)) E.inc = (uint32_t)C31(0.45);
    if (E.inc < (uint32_t)C31(0.002)) E.inc = (uint32_t)C31(0.002);
    two = setting[DOUBLE] > 0;
    E.inc2 = two ? E.inc + dsp_umulh(E.inc, (uint32_t)(0.004 * 4294967296.0) * (uint32_t)setting[DOUBLE]) : 0;
    amp_q = xd_div((two ? 1 : 2) << 19, (int32_t)(E.inc >> 11), 20);          /* (0.5 or 1) / inc, Q20 */
    E.amp = xd_sqrtq(amp_q, 20) << 4;
    E.pole = XF(0.085) * setting[TONE];
    E.pole_gain = xd_sqrt(X1 - mx(E.pole, E.pole));
    E.breath = XF(0.1) * setting[BREATH];
    E.rough = XF(0.012) * setting[ROUGH];
    for (i = 0; i < n; i++) {
        int32_t y;
        E.acc += step;
        if (E.acc >= X1) { E.acc -= X1; E.prev = E.cur; E.cur = tick(); }
        y = (E.prev + mx(E.cur - E.prev, E.acc)) >> 2;
        out[i] = (int16_t)m31(xd_softclip(mx(y, XF(2.2))), 30000 << 7);
    }
}

/* ---- the host's calls ---- */
static void sp_apply(void)
{
    int i;
    for (i = 0; i < SETTINGS; i++) setting[i] = (int8_t)V[V_OCT + i];
    E.speed = xd_exp2(X1 - 2 * xpct(V[V_SPEED]));             /* 2 = half speed .. 0.5 = double */
    E.ratio = xd_exp2(mx(xpct(V[V_SIZE]) - X1 / 2, XF(1.2)));   /* 0.66 giant .. 1.5 child */
    loop_on = (uint8_t)V[V_LOOP];
    if (V[PRESET_V] != cur_s) {
        playing = 0;
        play = -1;
        cur_s = xclamp(V[PRESET_V], 0, SENTENCES - 1);
        cursor = S.length - 1;
    }
}

static void sp_preset(int n) { V[PRESET_V] = (int16_t)xclamp(n, 0, SENTENCES - 1); sp_apply(); }

static void sp_play(void)
{
    playing = !playing && S.length > 0;
    play = -1;
    wait_until = blocks * 2;
}

/* the pads (and MIDI notes) away from SENTENCE: add the word at that note, say it;
 * while the sentence plays, re-pitch the word being spoken */
static void sp_key(int note, int vel)
{
    if (!vel) return;
    if (playing && play >= 0 && play < S.length) { S.s[play].note = (uint8_t)note; E.note = note * X1; return; }
    insert(V[V_WORD], note);
    say(V[V_WORD], note);
}

static void sp_stop(void) { playing = 0; play = -1; }
static void sp_control(int c, int v) { (void)v; if (c == XC_PLAY) sp_play(); }

static void sp_reset(void)
{
    static const struct { const char *name; uint8_t note; } HELLO[] = {
        {"HELLO", 52}, {"I", 54}, {"AM", 52}, {"A", 50}, {"SYNTHESIZER", 49}, {0, 0},
        {"RUNNING", 52}, {"CUSTOM", 54}, {"FIRMWARE", 47},
    };
    unsigned i;
    for (i = 0; i < WORD_COUNT; i++) NAMES[i] = WORD_NAMES[i];
    memset(&E, 0, sizeof E);
    E.note = 45 * X1;                                    /* 110 Hz */
    E.ratio = E.speed = X1;
    memset(book, 0, sizeof book);
    cur_s = 0;
    cursor = -1;
    for (i = 0; i < sizeof HELLO / sizeof HELLO[0]; i++) insert(HELLO[i].name ? find(HELLO[i].name) : REST, HELLO[i].note);
    memset(V, 0, sizeof V);
    V[V_SPEED] = 50;
    V[V_SIZE] = 50;
    V[V_WORD] = (int16_t)find("HELLO");
    blocks = 0;
    sp_apply();
    playing = 1;                                         /* says hello at power on, as the SDK */
    play = -1;
    wait_until = 0;
}

static const struct xsdk SDK = { sp_reset, sp_preset, sp_apply, sp_key, sp_stop, render, sp_control, 0, 0, 1 };   /* dry: no analog filter */
static void sp_init(uint32_t rate) { (void)rate; xh_start(&SDK); }
static int sp_busy(void) { return playing; }

static int sp_save(uint8_t *b, int max)
{
    if (max < (int)sizeof book) return 0;
    memcpy(b, book, sizeof book);
    return (int)sizeof book;
}

static void sp_load(const uint8_t *b, int n)
{
    int i, j;
    if (n < (int)sizeof book) return;
    memcpy(book, b, sizeof book);
    for (i = 0; i < SENTENCES; i++) {                    /* nothing out of range */
        if (book[i].length > SENTENCE_MAX) book[i].length = 0;
        for (j = 0; j < book[i].length; j++)
            if (book[i].s[j].word != REST && book[i].s[j].word >= WORD_COUNT) book[i].s[j].word = REST;
    }
    playing = 0;
    cursor = S.length - 1;
}

#ifndef __mcoldfire__
void speak_test_say(int word, int note) { playing = 0; play = -1; say(word, note); }
#endif

/* ---- pages ---- */
static const struct xeng_item WORD_I[] = {
    { "word", V_WORD, 0, WORD_COUNT - 1, NAMES }, { "sentence", PRESET_V, 0, SENTENCES - 1, SENT_NAMES },
    { "loop", V_LOOP, 0, 1, X_ONOFF },
};
static const struct xeng_item VOICE_I[] = {
    { "speed", V_SPEED, 0, 100, 0 }, { "mouth size", V_SIZE, 0, 100, 0 }, { "octave", V_OCT, -2, 2, 0 },
    { "tone", V_TONE, 0, 10, 0 }, { "breath", V_BREATH, 0, 10, 0 }, { "rough", V_ROUGH, 0, 10, 0 },
    { "vibrato", V_VIB, 0, 10, 0 }, { "bend", V_BEND, -10, 10, 0 }, { "double", V_DOUBLE, 0, 10, 0 },
};

#if XUI
#include <stdio.h>
#include "kernel.h"
#include "uikit.h"

/* SENTENCE: the words in rows, the cursor inverted, each word's note as a bar */
static void sent_draw(void)
{
    int i, x = 0, row = 0, first = 0, mark = cursor;
    /* scroll by rows of words so the marked one shows: lay out once to find its row */
    for (i = 0; i < S.length; i++) {
        int w = (S.s[i].word == REST ? 1 : (int)strlen(WORD_NAMES[S.s[i].word])) * 6 + 6;
        if (x + w > LCD_W) { x = 0; row++; }
        if (i == mark && row > 4) first = row - 4;
        x += w;
    }
    x = 0; row = 0;
    if (cursor < 0) gfx_fill(0, 9, 2, 7, 1);
    for (i = 0; i < S.length; i++) {
        const char *s = S.s[i].word == REST ? "_" : WORD_NAMES[S.s[i].word];
        int w = (int)strlen(s) * 6 + 6, y;
        if (x + w > LCD_W) { x = 0; row++; }
        y = 8 + (row - first) * 9;
        if (row >= first && row - first < 5) {
            gfx_text(x + 2, y, s);
            if (S.s[i].word != REST) {                        /* the note: a line as long as it is high */
                gfx_fill(x + 1, y + 8, xclamp((S.s[i].note - KEY_LOW + 4) / 2, 1, w - 2), 1, 1);
            }
            if (i == mark) gfx_invert(x + 1, y, w - 2, 8);
        }
        x += w;
    }
}

static int sent_event(const struct panel_event *e)
{
    if (e->type == EV_JOG && e->value) {
        cursor = xclamp(cursor + e->value, -1, S.length - 1);
        if (cursor >= 0 && S.s[cursor].word != REST && !playing) say(S.s[cursor].word, S.s[cursor].note);
        return 0;
    }
    if (e->type == EV_PRESS && e->code == K_REC) {
        if (cursor >= 0 && S.s[cursor].word != REST) say(S.s[cursor].word, S.s[cursor].note);
        return 0;
    }
    if (ui_pressed_rep(e, K_IO)) { backspace(); return 1; }
    if (e->type == EV_PRESS && e->code == K_UNREDO) { insert(REST, KEY_LOW + 2); return 1; }
    if (e->code >= K_REC1 && e->code <= K_REC8) {             /* the pads: this word's note (value: the pad's note) */
        if (e->type != EV_PRESS || playing || cursor < 0 || S.s[cursor].word == REST) return 0;
        S.s[cursor].note = (uint8_t)e->value;
        say(S.s[cursor].word, S.s[cursor].note);
        return 1;
    }
    return 0;
}

static void sp_status(char *b, int n)
{
    snprintf(b, (size_t)n, "%d words %s%s", S.length, playing ? "play" : "stop", loop_on ? " loop" : "");
}

static void sp_draw(int y0, int y1)                          /* the word on the knob */
{
    (void)y1;
    gfx_text(0, y0, NAMES[V[V_WORD]]);
}
#define SP_UI sp_status, sp_draw
#define SENT_PAGE { "SENTENCE", 0, 0, sent_draw, sent_event }
#else
#define SP_UI 0, 0
#define SENT_PAGE { "SENTENCE", 0, 0, 0, 0 }
#endif

static const struct xeng_page PAGES[] = { XPAGE("WORD", WORD_I), SENT_PAGE, XPAGE("VOICE", VOICE_I) };

const struct xeng xeng_speak = {
    "SPEAK", PAGES, XNPAGES(PAGES), SENT_NAMES, SENTENCES, V, NV + 1,
    sp_init, xh_preset, xh_apply, xh_post, xh_render, sp_busy, 0, SP_UI, sp_save, sp_load, 0,
    0, 0, 0, 0, XENG_NO_FILTER, 0, 0, 0, 0,
};
