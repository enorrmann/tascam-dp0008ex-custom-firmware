/*
 * JT-4000 preset record: parameters, validation, factory bank, SysEx,
 * global settings.  Map of the record and the CC numbers: stock JT-4000
 * Micro firmware 1.1.5 (jt4000-sdk docs/FIRMWARE-MAP.md and SYSEX.md).
 */
#include <string.h>
#include <stdio.h>
#include "jt.h"

static const char *const n_w1[] = { "OFF", "TRIANG", "SQUARE", "PWM", "SAW", "SUPSAW", "FM", "NOISE" };
static const char *const n_w2[] = { "OFF", "TRIANG", "SQUARE", "PWM", "SAW", "NOISE" };
static const char *const n_lw[] = { "TRIANG", "SQUARE", "S&H" };
static const char *const n_l1d[] = { "PITCH", "VCF" };
static const char *const n_l2d[] = { "PWM/PRM", "PITCH", "VCF", "VCA" };
static const char *const n_off[] = { "OFF", "ON" };
static const char *const n_pm[] = { "PORT", "GLIS" };
static const char *const n_ft[] = { "LADDER", "ACID", "WARM" };

const char *const jt_page_name[PG_COUNT] = { "OSC", "LFO", "VCF", "VCA" };

/* name, offset, min, max, default (as the JT-4000 replaces a bad byte), CC, page, extra, names */
const struct jt_param jt_params[JP_COUNT] = {
    [JP_OSC1_WAVE]   = { "OSC1 Wave",  JO_OSC1_WAVE,   0, 7,   0,  24, PG_OSC, 0, n_w1 },
    [JP_OSC1_PARAM]  = { "OSC1 Param", JO_OSC1_PARAM,  0, 99,  0, 113, PG_OSC, 0, 0 },
    [JP_OSC1_COARSE] = { "OSC1 Tune",  JO_OSC1_COARSE, 0, 48, 24, 115, PG_OSC, 0, 0 },
    [JP_OSC1_FINE]   = { "OSC1 Fine",  JO_OSC1_FINE,   0, 100, 0, 111, PG_OSC, 0, 0 },
    [JP_OSC2_WAVE]   = { "OSC2 Wave",  JO_OSC2_WAVE,   0, 5,   0,  25, PG_OSC, 0, n_w2 },
    [JP_OSC2_PWM]    = { "OSC2 PWM",   JO_OSC2_PWM,    0, 99,  0, 114, PG_OSC, 0, 0 },
    [JP_OSC2_COARSE] = { "OSC2 Tune",  JO_OSC2_COARSE, 0, 48, 24, 116, PG_OSC, 0, 0 },
    [JP_OSC2_FINE]   = { "OSC2 Fine",  JO_OSC2_FINE,   0, 100, 0, 112, PG_OSC, 0, 0 },
    [JP_BALANCE]     = { "Balance",    JO_BALANCE,     0, 63, 31,  29, PG_OSC, 0, 0 },
    [JP_RING_SW]     = { "Ring Mod",   JO_RING_SW,     0, 1,   0,  96, PG_OSC, 0, n_off },
    [JP_RING_AMT]    = { "Ring Amt",   JO_RING_AMT,    0, 99,  0,  95, PG_OSC, 0, 0 },
    [JP_LFO1_WAVE]   = { "LFO1 Wave",  JO_LFO1_WAVE,   0, 2,   0,  54, PG_LFO, 0, n_lw },
    [JP_LFO1_DEST]   = { "LFO1 Dest",  JO_LFO1_DEST,   0, 1,   0,  56, PG_LFO, 0, n_l1d },
    [JP_LFO1_SPEED]  = { "LFO1 Speed", JO_LFO1_SPEED,  0, 99,  0,  72, PG_LFO, 0, 0 },
    [JP_LFO1_AMT]    = { "LFO1 Amt",   JO_LFO1_AMT,    0, 99,  0,  70, PG_LFO, 0, 0 },
    [JP_LFO2_WAVE]   = { "LFO2 Wave",  JO_LFO2_WAVE,   0, 2,   0,  55, PG_LFO, 0, n_lw },
    [JP_LFO2_DEST]   = { "LFO2 Dest",  JO_X_LFO2DST,   0, 3,   0,   0, PG_LFO, 1, n_l2d },
    [JP_LFO2_SPEED]  = { "LFO2 Speed", JO_LFO2_SPEED,  0, 99,  0,  73, PG_LFO, 0, 0 },
    [JP_LFO2_AMT]    = { "LFO2 Amt",   JO_LFO2_AMT,    0, 99,  0,  28, PG_LFO, 0, 0 },
    [JP_CUTOFF]      = { "Cutoff",     JO_CUTOFF,      0, 99, 99,  74, PG_VCF, 0, 0 },
    [JP_RESO]        = { "Resonance",  JO_RESO,        0, 99,  0,  71, PG_VCF, 0, 0 },
    [JP_FENV_AMT]    = { "Env Amt",    JO_FENV_AMT,    0, 99,  0,  47, PG_VCF, 0, 0 },
    [JP_FENV_INV]    = { "Env Invert", JO_X_FENVINV,   0, 1,   0,   0, PG_VCF, 1, n_off },
    [JP_FENV_A]      = { "F Attack",   JO_FENV_A,      0, 99,  0,  85, PG_VCF, 0, 0 },
    [JP_FENV_D]      = { "F Decay",    JO_FENV_D,      0, 99,  0,  86, PG_VCF, 0, 0 },
    [JP_FENV_S]      = { "F Sustain",  JO_FENV_S,      0, 99, 99,  87, PG_VCF, 0, 0 },
    [JP_FENV_R]      = { "F Release",  JO_FENV_R,      0, 99,  0,  88, PG_VCF, 0, 0 },
    [JP_FTYPE]       = { "Filt Type",  JO_X_FTYPE,     0, 2,   0,   0, PG_VCF, 1, n_ft },
    [JP_KEYTRK]      = { "Key Track",  JO_X_KEYTRK,    0, 99,  0,   0, PG_VCF, 1, 0 },
    [JP_AENV_A]      = { "Attack",     JO_AENV_A,      0, 99,  0,  81, PG_VCA, 0, 0 },
    [JP_AENV_D]      = { "Decay",      JO_AENV_D,      0, 99,  0,  82, PG_VCA, 0, 0 },
    [JP_AENV_S]      = { "Sustain",    JO_AENV_S,      0, 99, 99,  83, PG_VCA, 0, 0 },
    [JP_AENV_R]      = { "Release",    JO_AENV_R,      0, 99,  0,  84, PG_VCA, 0, 0 },
    [JP_PORTA_MODE]  = { "Porta Mode", JO_PORTA_MODE,  0, 1,   0,   0, PG_VCA, 0, n_pm },
    [JP_PORTA_AMT]   = { "Portamento", JO_PORTA_AMT,   0, 99,  0,   5, PG_VCA, 0, 0 },
    [JP_DRIFT]       = { "Drift",      JO_X_DRIFT,     0, 99,  0,   0, PG_VCA, 1, 0 },
    [JP_LEVEL]       = { "Level Trim", JO_X_LEVEL,     0, 24,  0,   0, PG_VCA, 1, 0 },
    [JP_REVSEND]     = { "FX Send A",  JO_X_REVSEND,   0, 99,  0,   0, PG_VCA, 1, 0 },
    [JP_DLYSEND]     = { "FX Send B",  JO_X_DLYSEND,   0, 99,  0,   0, PG_VCA, 1, 0 },
};

/* ---------------------------------------------------------------- */
int jt_get(const jt_patch *p, int id)
{
    const struct jt_param *d = &jt_params[id];
    int v = p->b[d->off];
    if (id == JP_BALANCE) {                 /* 0x40 + value; anything else = centre (factory 0) */
        if (v < 0x40 || v > 0x7f) return 31;
        return v - 0x40;
    }
    if (id == JP_OSC1_COARSE || id == JP_OSC2_COARSE) return jt_coarse_st((uint8_t)v) + 24;
    if (v < d->min || v > d->max) return d->def;
    return v;
}

void jt_set(jt_patch *p, int id, int v)
{
    const struct jt_param *d = &jt_params[id];
    if (v < d->min) v = d->min;
    if (v > d->max) v = d->max;
    if (id == JP_OSC1_COARSE || id == JP_OSC2_COARSE) v -= 12;     /* byte = st + 12 */
    p->b[d->off] = (uint8_t)(id == JP_BALANCE ? 0x40 + v : v);
}

void jt_from_cc(jt_patch *p, int id, int v127)
{
    const struct jt_param *d = &jt_params[id];
    int span = d->max - d->min;
    if (v127 < 0) v127 = 0;
    if (v127 > 127) v127 = 127;
    jt_set(p, id, d->min + (v127 * span + 63) / 127);
}

int jt_param_of_cc(int cc)
{
    int i;
    for (i = 0; i < JP_COUNT; i++)
        if (jt_params[i].cc == cc) return i;
    return -1;
}

void jt_fmt(const jt_patch *p, int id, char *b, size_t n)
{
    const struct jt_param *d = &jt_params[id];
    int v = jt_get(p, id), w;
    if (d->names) { snprintf(b, n, "%s", d->names[v - d->min]); return; }
    switch (id) {
    case JP_OSC1_COARSE: case JP_OSC2_COARSE:
        snprintf(b, n, "%+d st", v - 24); return;
    case JP_OSC1_FINE: case JP_OSC2_FINE:
        snprintf(b, n, "+%d ct", v); return;
    case JP_BALANCE:
        if (v == 31) snprintf(b, n, "CENTER");
        else snprintf(b, n, v < 31 ? "OSC1 %d" : "OSC2 %d", v < 31 ? 31 - v : v - 31);
        return;
    case JP_OSC1_PARAM:
        w = jt_get(p, JP_OSC1_WAVE);
        snprintf(b, n, "%d %s", v, w == W1_PWM ? "pw" : w == W1_SUPSAW ? "det" : w == W1_FM ? "fm" : "");
        return;
    case JP_LEVEL:
        snprintf(b, n, v ? "-%d dB" : "0 dB", v); return;
    default:
        snprintf(b, n, "%d", v);
    }
}

void jt_name_get(const jt_patch *p, char *b)
{
    int i, e = 0;
    for (i = 0; i < JT_NAME_LEN; i++) {
        char c = (char)p->b[JO_NAME + i];
        b[i] = c >= 32 && c < 127 ? c : ' ';
        if (b[i] != ' ') e = i + 1;
    }
    b[e] = 0;
}

void jt_name_set(jt_patch *p, const char *s)
{
    int i;
    for (i = 0; i < JT_NAME_LEN; i++) {
        char c = *s ? *s++ : ' ';
        if (c >= 'a' && c <= 'z') c -= 32;         /* the JT shows capitals */
        p->b[JO_NAME + i] = (uint8_t)(c >= 32 && c < 127 ? c : ' ');
    }
}

void jt_validate(jt_patch *p)
{
    int i;
    for (i = 0; i < JP_COUNT; i++) {
        const struct jt_param *d = &jt_params[i];
        int v = p->b[d->off];
        if (i == JP_BALANCE) continue;               /* jt_get reads a bad one as centre */
        if (i == JP_OSC1_COARSE || i == JP_OSC2_COARSE) {
            if ((int8_t)v < -12 || (int8_t)v > 36) p->b[d->off] = 12;
            continue;
        }
        if (v < d->min || v > d->max) p->b[d->off] = d->ext ? 0 : d->def;
    }
    for (i = 0; i < JT_NAME_LEN; i++)
        if (p->b[JO_NAME + i] < 32 || p->b[JO_NAME + i] > 126) p->b[JO_NAME + i] = ' ';
}

void jt_jt_compatible(jt_patch *p)
{
    int i;
    for (i = JO_X_FIRST; i <= JO_X_LAST; i++) p->b[i] = 0;
    for (i = 0; i < 2; i++) {                        /* Tune: the JT's +-12 */
        int o = i ? JO_OSC2_COARSE : JO_OSC1_COARSE, s = jt_coarse_st(p->b[o]);
        p->b[o] = (uint8_t)((s < -12 ? -12 : s > 12 ? 12 : s) + 12);
    }
}

void jt_init_patch(jt_patch *p)
{
    int i;
    memset(p->b, 0, sizeof p->b);
    for (i = 0; i < JP_COUNT; i++)
        jt_set(p, i, jt_params[i].ext ? 0 : jt_params[i].def);
    jt_set(p, JP_OSC1_WAVE, W1_SAW);
    jt_set(p, JP_BALANCE, 0);
    jt_set(p, JP_AENV_R, 20);
    jt_name_set(p, "INIT");
}

/* ---------------------------------------------------------------- */
/* Factory bank: the JT-4000's own 32 presets, taken from the stock firmware
 * image (core/factory.c, generated by tools/gen_factory.py). */
extern const uint8_t jt_factory_bank[JT_PRESETS * JT_PATCH_SIZE];

void jt_factory(jt_patch bank[JT_PRESETS])
{
    int i;
    for (i = 0; i < JT_PRESETS; i++) {
        memcpy(bank[i].b, jt_factory_bank + i * JT_PATCH_SIZE, JT_PATCH_SIZE);
        jt_validate(&bank[i]);
    }
}

/* ---------------------------------------------------------------- */
/* SysEx: F0 00 20 32 00 01 38 <cmd> <data> <checksum> F7, every byte after
 * F0 7-bit; checksum = (-sum) & 0x7f over cmd and data (the JT's own
 * replies: SYSEX.md).  cmd 10 = all 32 presets (2048 bytes), cmd 15 = one
 * preset (64 bytes + 00). */
static const uint8_t syx_hdr[7] = { 0xf0, 0x00, 0x20, 0x32, 0x00, 0x01, 0x38 };

static int syx_frame(uint8_t *o, int cmd, const uint8_t *d, int n, int extra0)
{
    int i, k = 0, s;
    memcpy(o, syx_hdr, 7);
    k = 7;
    o[k++] = (uint8_t)cmd;
    s = cmd;
    for (i = 0; i < n; i++) {
        o[k++] = d[i] & 0x7f;
        s += d[i] & 0x7f;
    }
    if (extra0) o[k++] = 0;
    o[k++] = (uint8_t)(-s & 0x7f);
    o[k++] = 0xf7;
    return k;
}

int jt_syx_bank(const jt_patch bank[JT_PRESETS], uint8_t *out)
{
    uint8_t d[JT_PRESETS * JT_PATCH_SIZE];
    int i;
    for (i = 0; i < JT_PRESETS; i++) memcpy(d + i * JT_PATCH_SIZE, bank[i].b, JT_PATCH_SIZE);
    return syx_frame(out, 0x10, d, sizeof d, 0);
}

int jt_syx_one(const jt_patch *p, uint8_t *out)
{
    return syx_frame(out, 0x15, p->b, JT_PATCH_SIZE, 1);
}

int jt_syx_parse(const uint8_t *d, uint32_t n, jt_patch bank[JT_PRESETS])
{
    uint32_t i;
    int got = 0;
    if (n == JT_PRESETS * JT_PATCH_SIZE && d[0] != 0xf0) {        /* raw 2048-byte bank */
        for (i = 0; i < JT_PRESETS; i++) {
            memcpy(bank[i].b, d + i * JT_PATCH_SIZE, JT_PATCH_SIZE);
            jt_validate(&bank[i]);
        }
        return JT_PRESETS;
    }
    for (i = 0; i + 9 <= n; i++) {
        uint32_t k;
        if (memcmp(d + i, syx_hdr, 7)) continue;
        k = i + 8;
        if (d[i + 7] == 0x10 && k + 2048 <= n) {
            int j;
            for (j = 0; j < JT_PRESETS; j++) {
                memcpy(bank[j].b, d + k + j * JT_PATCH_SIZE, JT_PATCH_SIZE);
                jt_validate(&bank[j]);
            }
            return JT_PRESETS;
        }
        if (d[i + 7] == 0x15 && k + 64 <= n && got < JT_PRESETS) {   /* singles, one after another */
            memcpy(bank[got].b, d + k, JT_PATCH_SIZE);
            jt_validate(&bank[got]);
            got++;
            i = k + 63;
        }
    }
    return got;
}

/* ---------------------------------------------------------------- */
void jt_global_defaults(struct jt_global *g)
{
    memset(g, 0, sizeof *g);
    g->voice_mode = VM_POLY;
    g->voices = 4;
    g->uni_detune = 30;
    g->spread = 30;
    g->legato = 1;
    g->arp_mode = AM_UP;
    g->arp_oct = 1;
    g->arp_rate = RT_16;
    g->arp_gate = 50;
    g->bpm = 120;
    g->swing = 50;
    g->root = 0;
    g->scale = SC_MAJOR;
    g->octave = 0;
    g->chord_n = 1;
    g->master = 100;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void jt_global_validate(struct jt_global *g)
{
    int i;
    g->voice_mode = (uint8_t)clampi(g->voice_mode, 0, VM_COUNT - 1);
    g->voices = (uint8_t)clampi(g->voices, 1, JT_MAXV);
    g->uni_detune = (uint8_t)clampi(g->uni_detune, 0, 99);
    g->spread = (uint8_t)clampi(g->spread, 0, 99);
    g->legato = g->legato ? 1 : 0;
    g->arp_on = g->arp_on ? 1 : 0;
    g->arp_mode = (uint8_t)clampi(g->arp_mode, 0, AM_COUNT - 1);
    g->arp_oct = (uint8_t)clampi(g->arp_oct, 1, 4);
    g->arp_rate = (uint8_t)clampi(g->arp_rate, 0, RT_COUNT - 1);
    g->arp_gate = (uint8_t)clampi(g->arp_gate, 5, 100);
    g->arp_latch = g->arp_latch ? 1 : 0;
    g->bpm = (uint8_t)clampi(g->bpm, 40, 240);
    g->swing = (uint8_t)clampi(g->swing, 50, 75);
    g->root = (uint8_t)clampi(g->root, 0, 11);
    g->scale = (uint8_t)clampi(g->scale, 0, SC_COUNT - 1);
    g->octave = (int8_t)clampi(g->octave, -3, 3);
    g->tune = (int8_t)clampi(g->tune, -50, 50);
    g->chord_on = g->chord_on ? 1 : 0;
    g->chord_n = (uint8_t)clampi(g->chord_n, 1, JT_CHORD_MAX);
    g->chord[0] = 0;
    for (i = 1; i < JT_CHORD_MAX; i++) g->chord[i] = (int8_t)clampi(g->chord[i], -24, 36);
    g->seq_transpose = g->seq_transpose ? 1 : 0;
    g->preset = (uint8_t)clampi(g->preset, 0, JT_PRESETS - 1);
    g->master = (uint8_t)clampi(g->master, 0, 127);
    g->seq_sel = (uint8_t)clampi(g->seq_sel, 0, JT_SEQS - 1);
}

void jt_seq_clear(struct jt_seq *s)
{
    memset(s, 0, sizeof *s);
    s->len = 16;
    s->rate = RT_16;
    s->gate = 60;
}
