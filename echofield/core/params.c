/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Philip Bos (ECHOFIELD), DP-008EX port.
 *
 * The parameters' table (FM-1 app/params.c: same ids, ranges, defaults),
 * the factory presets (the R36S's, FM-1 app/presets.c) and the constrained
 * RANDOM, all in Q16 (efmath.h: no FPU).  Labels in lower case, 10
 * characters at most (the 128x64 LCD: "label     value"). */
#include <stdio.h>
#include <string.h>
#include "params.h"
#include "efmath.h"

const char *const MODE_NAME[MODE_COUNT] = {"CLOUD", "DUST", "TAPE", "BLOOM", "PULSE", "DRIFT"};
const char *const MODE_BLURB[MODE_COUNT] = {
    "grains melt to a pad", "specks strewn in space", "3 loops, 3 speeds",
    "slow swells, overtones", "notes on a slow clock", "everything wanders"};
const char *const NOTE_NAME[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
const char *const SCALE_NAME[12] = {"major", "minor", "dorian", "phrygian", "lydian", "mixolyd",
                                    "pent maj", "pent min", "hirajoshi", "in-sen", "whole", "glass"};
const char *const PUNCH_NAME[PUNCH_COUNT] = {"FREEZE", "REVERSE", "OCTAVE UP", "OCTAVE DOWN", "STUTTER", "HUSH",
                                             "BLOOM", "SHIMMER", "TAPE STOP", "SWEEP", "THROW"};
const int8_t SCALE_DEG[12][8] = {
    {7, 0, 2, 4, 5, 7, 9, 11}, {7, 0, 2, 3, 5, 7, 8, 10}, {7, 0, 2, 3, 5, 7, 9, 10},
    {7, 0, 1, 3, 5, 7, 8, 10}, {7, 0, 2, 4, 6, 7, 9, 11}, {7, 0, 2, 4, 5, 7, 9, 10},
    {5, 0, 2, 4, 7, 9},        {5, 0, 3, 5, 7, 10},       {5, 0, 2, 3, 7, 8},
    {5, 0, 1, 5, 7, 10},       {6, 0, 2, 4, 6, 8, 10},    {6, 0, 2, 4, 7, 9, 11},
};
static const char *const WIN_NAME[6] = {"auto", "hann", "tukey", "perc", "swell", "gauss"};
static const char *const FILTER_NAME[3] = {"low", "band", "high"};
static const char *const ONOFF[2] = {"off", "on"};
static const char *const KEYMODE_NAME[2] = {"gate", "latch"};

#define C(k, l, mn, mx, d, st, r) {k, l, PK_CONT, r, F16(mn), F16(mx), F16(d), F16(st), 0}
#define I(k, l, mn, mx, d, st, r) {k, l, PK_INT, r, F16(mn), F16(mx), F16(d), F16(st), 0}
#define E(k, l, mx, d, nm, r) {k, l, PK_ENUM, r, 0, F16(mx), F16(d), 65536, nm}
#define B(k, l, d) {k, l, PK_BOOL, 0, 0, 65536, F16(d), 65536, ONOFF}

const pinfo_t PI[P_COUNT] = {
    [P_POSITION] = C("position", "position", 0, 1, 0.35, 0.005, 1),
    [P_TEXTURE] = C("texture", "texture", 0, 1, 0.72, 0.01, 1),
    [P_SCATTER] = C("scatter", "scatter", 0, 1, 0.45, 0.01, 1),
    [P_DRIFT] = C("drift", "drift", 0, 1, 0.35, 0.01, 1),
    [P_MOTION] = C("motion", "evolve", 0, 1, 0.35, 0.01, 1),
    [P_PITCH] = I("pitch", "pitch", -24, 24, 0, 1, 1),
    [P_SPACE] = C("space", "reverb", 0, 1, 0.65, 0.01, 1),
    [P_TAPE] = C("tape", "tape", 0, 1, 0.12, 0.01, 1),
    [P_WIDTH] = C("width", "width", 0, 1, 0.85, 0.01, 1),
    [P_LEVEL] = C("level", "level", 0, 1, 0.75, 0.01, 0),
    [P_HARMONY] = C("harmony", "harmony", 0, 1, 0.30, 0.01, 1),
    [P_SIZE_MUL] = C("size_mul", "size", -2, 2, 0, 0.05, 1),
    [P_DENS_MUL] = C("dens_mul", "density", -2, 2, 0, 0.05, 1),
    [P_SCAN] = C("scan", "scan", -1, 1, 0, 0.02, 1),
    [P_REVERSE] = C("reverse", "reverse", 0, 1, 0.10, 0.01, 1),
    [P_PITCH_RAND] = C("pitch_rand", "pitch rnd", 0, 12, 0, 0.1, 1),
    [P_SIZE_RAND] = C("size_rand", "size rnd", 0, 1, 0.3, 0.01, 1),
    [P_WINDOW] = E("window", "envelope", 5, 0, WIN_NAME, 1),
    [P_GRAIN_TONE] = C("grain_tone", "tone", -1, 1, -0.1, 0.02, 1),
    [P_FILTER_TYPE] = E("filter_type", "filter", 2, 0, FILTER_NAME, 0),
    [P_CUTOFF] = C("cutoff", "cutoff", 0, 1, 0.82, 0.01, 1),
    [P_RESO] = C("reso", "resonance", 0, 1, 0.10, 0.01, 1),
    [P_DRIVE] = C("drive", "drive", 0, 1, 0.05, 0.01, 1),
    [P_DLY_TIME] = I("dly_time", "time", 20, 1000, 520, 10, 1),
    [P_DLY_FB] = C("dly_fb", "feedback", 0, 0.92, 0.45, 0.01, 1),
    [P_DLY_MIX] = C("dly_mix", "echo", 0, 1, 0.18, 0.01, 1),
    [P_DLY_PINGPONG] = B("dly_pingpong", "pingpong", 1),
    [P_REV_SIZE] = C("rev_size", "rev size", 0, 1, 0.78, 0.01, 1),
    [P_REV_DAMP] = C("rev_damp", "damp", 0, 1, 0.50, 0.01, 1),
    [P_SHIMMER] = C("shimmer", "shimmer", 0, 1, 0.22, 0.01, 1),
    [P_TAPE_WOW] = C("tape_wow", "wow", 0, 1, 0.4, 0.01, 1),
    [P_TAPE_FLUTTER] = C("tape_flutter", "flutter", 0, 1, 0.25, 0.01, 1),
    [P_TAPE_AGE] = C("tape_age", "age", 0, 1, 0.25, 0.01, 1),
    [P_TAPE_NOISE] = C("tape_noise", "hiss", 0, 1, 0, 0.01, 0),
    [P_OR_ON] = B("oracle_on", "oracle", 0),
    [P_OR_ROOT] = E("oracle_root", "root", 11, 0, NOTE_NAME, 0),
    [P_OR_SCALE] = E("oracle_scale", "scale", 11, 1, SCALE_NAME, 0),
    [P_OR_ACTIVITY] = C("oracle_activity", "activity", 0, 1, 0.35, 0.01, 1),
    [P_OR_AMBIG] = C("oracle_ambig", "ambiguity", 0, 1, 0.2, 0.01, 1),
    [P_OR_RANGE] = I("oracle_range", "range", 0, 2, 1, 1, 0),
    [P_OR_GLIDE] = C("oracle_glide", "glide", 0, 1, 0.4, 0.01, 1),
    [P_OR_DRONE] = B("oracle_drone", "drone", 0),
    [P_OR_HOLD] = B("oracle_hold", "hold", 0),
    [P_ATTACK] = C("attack", "attack", 0, 1, 0.15, 0.01, 0),
    [P_RELEASE] = C("release", "release", 0, 1, 0.45, 0.01, 0),
    [P_KEYMODE] = E("keymode", "keys", 1, 0, KEYMODE_NAME, 0),
    [P_VELO] = C("velo", "velocity", 0, 1, 0.5, 0.01, 0),
    [P_START] = C("start", "start", 0, 1, 0, 0.002, 0),
    [P_END] = C("end", "end", 0, 1, 1, 0.002, 0),
    [P_MODE] = E("mode", "mode", MODE_COUNT - 1, 0, MODE_NAME, 0),
    [P_TAPE_CRACKLE] = C("tape_crackle", "crackle", 0, 1, 0, 0.01, 0),
};

int32_t pclamp(int id, int32_t v)
{
    const pinfo_t *p = &PI[id];
    v = v < p->min ? p->min : v > p->max ? p->max : v;
    if (p->kind != PK_CONT)
        v = (v + 32768) & ~0xffff;        /* whole numbers */
    return v;
}

int32_t pstep(int id, int32_t v, int d)
{
    return pclamp(id, v + PI[id].step * d);
}

int32_t pfrom127(int id, int v)
{
    const pinfo_t *p = &PI[id];
    int32_t span = p->max - p->min;
    if (p->kind != PK_CONT)               /* steps of the range, evenly over the travel */
        return pclamp(id, p->min + (int32_t)(((uint32_t)(span >> 16) * (uint32_t)v * 2u + 127u) / 254u) * 65536);
    return pclamp(id, p->min + smul(span, (v * 65536 + 63) / 127, 16));
}

/* v with one decimal ("12.5"), v Q16, x mul */
static void dec1(char *b, int n, int32_t v)
{
    int32_t t = (smul(absi(v), 20, 16) + 1) >> 1;   /* tenths, rounded */
    snprintf(b, (size_t)n, "%s%d.%d", v < 0 ? "-" : "", (int)(t / 10), (int)(t % 10));
}

void pformat(int id, int32_t v, char *out, int n)
{
    const pinfo_t *p = &PI[id];
    char t[16];
    v = pclamp(id, v);
    if (p->names) {
        int i = v >> 16;
        snprintf(out, (size_t)n, "%s", p->names[i < 0 ? 0 : i]);
        return;
    }
    switch (id) {
    case P_PITCH:
        snprintf(out, (size_t)n, "%+d st", (int)(v >> 16));
        break;
    case P_PITCH_RAND:
        dec1(t, sizeof t, v);
        snprintf(out, (size_t)n, "%s st", t);
        break;
    case P_SIZE_MUL:
    case P_DENS_MUL: {
        int32_t m = ex2(v), h = (smul(m, 200, 16) + 1) >> 1;   /* hundredths */
        if (h < 95) snprintf(out, (size_t)n, "x0.%02d", (int)h);
        else { dec1(t, sizeof t, m); snprintf(out, (size_t)n, "x%s", t); }
        break;
    }
    case P_SCAN:
        dec1(t, sizeof t, v);
        snprintf(out, (size_t)n, "%s%sx", v > 0 ? "+" : "", t);
        break;
    case P_GRAIN_TONE: {
        int pc = (int)((smul(absi(v), 200, 16) + 1) >> 1);
        if (v < -F16(0.02)) snprintf(out, (size_t)n, "dark %d", pc);
        else if (v > F16(0.02)) snprintf(out, (size_t)n, "airy %d", pc);
        else snprintf(out, (size_t)n, "pure");
        break;
    }
    case P_CUTOFF: {
        int32_t hz = M16(30, powb(L2_600, v));
        if (hz >= 1000) { dec1(t, sizeof t, (int32_t)(((uint32_t)hz << 16) / 1000u)); snprintf(out, (size_t)n, "%sk", t); }
        else snprintf(out, (size_t)n, "%dHz", (int)hz);
        break;
    }
    case P_DLY_TIME:
        snprintf(out, (size_t)n, "%dms", (int)(v >> 16));
        break;
    case P_OR_RANGE:
        snprintf(out, (size_t)n, "%d oct", (int)(v >> 16));
        break;
    case P_ATTACK:
    case P_RELEASE: {
        int32_t s = M16(id == P_ATTACK ? F16(0.005) : F16(0.01), powb(L2_800, v));   /* Q16 s */
        if (s < 65536) snprintf(out, (size_t)n, "%dms", (int)(smul(s, 1000, 16)));
        else { dec1(t, sizeof t, s); snprintf(out, (size_t)n, "%ss", t); }
        break;
    }
    case P_START:
    case P_END:
    case P_POSITION:
        dec1(t, sizeof t, v * 100);
        snprintf(out, (size_t)n, "%s%%", t);
        break;
    default:
        snprintf(out, (size_t)n, "%d%%", (int)((smul(v, 200, 16) + 1) >> 1));
        break;
    }
}

void pdefaults(int32_t *v)
{
    int i;
    for (i = 0; i < P_COUNT; i++)
        v[i] = PI[i].def;
}

/* ---------------------------------------------------------------- factory presets (the R36S's) */
#define PV(i, x) {i, F16(x)}
#define END_PV {255, 0}
const factory_t FACTORY[] = {
    {"FELT CLOUDS", "FELT PIANO", {PV(P_MODE, 0), PV(P_TEXTURE, 0.78), PV(P_SCATTER, 0.50), PV(P_DRIFT, 0.35), PV(P_MOTION, 0.30),
                                   PV(P_SPACE, 0.72), PV(P_HARMONY, 0.35), PV(P_SHIMMER, 0.25), PV(P_DLY_MIX, 0.20),
                                   PV(P_CUTOFF, 0.80), PV(P_WIDTH, 0.90), END_PV}},
    {"GLASS CHOIR", "BOWED GLASS", {PV(P_MODE, 3), PV(P_TEXTURE, 0.70), PV(P_SCATTER, 0.40), PV(P_DRIFT, 0.30), PV(P_MOTION, 0.35),
                                    PV(P_SPACE, 0.80), PV(P_HARMONY, 0.50), PV(P_SHIMMER, 0.45), PV(P_REV_SIZE, 0.90),
                                    PV(P_WIDTH, 1.00), PV(P_CUTOFF, 0.78), END_PV}},
    {"DUST LIGHTS", "MUSIC BOX", {PV(P_MODE, 1), PV(P_TEXTURE, 0.45), PV(P_SCATTER, 0.70), PV(P_DRIFT, 0.30), PV(P_MOTION, 0.40),
                                  PV(P_SPACE, 0.80), PV(P_HARMONY, 0.30), PV(P_SHIMMER, 0.30), PV(P_DLY_MIX, 0.32),
                                  PV(P_DLY_TIME, 640), PV(P_WIDTH, 1.00), END_PV}},
    {"WARM TIDE", "WARM PAD", {PV(P_MODE, 5), PV(P_TEXTURE, 0.70), PV(P_SCATTER, 0.45), PV(P_DRIFT, 0.55), PV(P_MOTION, 0.40),
                               PV(P_SPACE, 0.70), PV(P_TAPE, 0.25), PV(P_CUTOFF, 0.70), PV(P_HARMONY, 0.25), END_PV}},
    {"SLOW TAPES", "STRINGS", {PV(P_MODE, 2), PV(P_TEXTURE, 0.60), PV(P_SCATTER, 0.25), PV(P_DRIFT, 0.40), PV(P_MOTION, 0.35),
                               PV(P_SPACE, 0.62), PV(P_TAPE, 0.50), PV(P_HARMONY, 0.15), PV(P_TAPE_WOW, 0.6), PV(P_CUTOFF, 0.75),
                               END_PV}},
    {"DEEP WATER", "SUB BLOOM", {PV(P_MODE, 0), PV(P_TEXTURE, 0.85), PV(P_SCATTER, 0.40), PV(P_DRIFT, 0.40), PV(P_MOTION, 0.25),
                                 PV(P_SPACE, 0.80), PV(P_TAPE, 0.30), PV(P_CUTOFF, 0.55), PV(P_HARMONY, 0.40), PV(P_SHIMMER, 0.15),
                                 END_PV}},
    {"RAIN CATHEDRAL", "RAIN FIELD", {PV(P_MODE, 0), PV(P_TEXTURE, 0.88), PV(P_SCATTER, 0.60), PV(P_DRIFT, 0.40), PV(P_MOTION, 0.30),
                                      PV(P_SPACE, 0.90), PV(P_HARMONY, 0.45), PV(P_SHIMMER, 0.50), PV(P_REV_SIZE, 0.95),
                                      PV(P_CUTOFF, 0.72), END_PV}},
    {"KALIMBA STEPS", "KALIMBA", {PV(P_MODE, 4), PV(P_TEXTURE, 0.40), PV(P_SCATTER, 0.60), PV(P_DRIFT, 0.30), PV(P_MOTION, 0.30),
                                  PV(P_SPACE, 0.62), PV(P_DLY_MIX, 0.35), PV(P_DLY_TIME, 750), PV(P_DLY_FB, 0.55),
                                  PV(P_HARMONY, 0.20), END_PV}},
    {"HYMN", "VOX CHOIR", {PV(P_MODE, 0), PV(P_TEXTURE, 0.85), PV(P_SCATTER, 0.45), PV(P_DRIFT, 0.35), PV(P_MOTION, 0.30),
                           PV(P_SPACE, 0.78), PV(P_HARMONY, 0.40), PV(P_SHIMMER, 0.32), PV(P_WIDTH, 0.95), END_PV}},
    {"BREATH CHOIR", "BREATH", {PV(P_MODE, 3), PV(P_TEXTURE, 0.75), PV(P_SCATTER, 0.50), PV(P_DRIFT, 0.40), PV(P_MOTION, 0.40),
                                PV(P_SPACE, 0.75), PV(P_HARMONY, 0.35), PV(P_SHIMMER, 0.25), END_PV}},
    {"NIGHT CURRENT", "LOW DRONE", {PV(P_MODE, 5), PV(P_TEXTURE, 0.65), PV(P_SCATTER, 0.40), PV(P_DRIFT, 0.60), PV(P_MOTION, 0.40),
                                    PV(P_PITCH, -12), PV(P_SPACE, 0.60), PV(P_TAPE, 0.30), PV(P_WIDTH, 0.70), PV(P_OR_ON, 1),
                                    PV(P_OR_SCALE, 1), PV(P_OR_ACTIVITY, 0.30), PV(P_OR_DRONE, 1), PV(P_OR_GLIDE, 0.7), END_PV}},
    {"GLASS RAIN", "GLASS TINES", {PV(P_MODE, 1), PV(P_TEXTURE, 0.35), PV(P_SCATTER, 0.55), PV(P_DRIFT, 0.20), PV(P_MOTION, 0.50),
                                   PV(P_PITCH, 12), PV(P_SPACE, 0.70), PV(P_WIDTH, 0.95), PV(P_REVERSE, 0.20), PV(P_SHIMMER, 0.35),
                                   PV(P_DLY_MIX, 0.25), PV(P_DLY_FB, 0.45), PV(P_DLY_TIME, 280), PV(P_GRAIN_TONE, 0.40), END_PV}},
    {"BROKEN STARS", "WIRE PLUCKS", {PV(P_MODE, 3), PV(P_TEXTURE, 0.60), PV(P_SCATTER, 0.70), PV(P_DRIFT, 0.50), PV(P_MOTION, 0.50),
                                     PV(P_SPACE, 0.75), PV(P_TAPE, 0.10), PV(P_WIDTH, 1.00), PV(P_SHIMMER, 0.50), PV(P_OR_ON, 1),
                                     PV(P_OR_SCALE, 4), PV(P_OR_ACTIVITY, 0.40), PV(P_OR_AMBIG, 0.35), END_PV}},
    {"FAR BROADCAST", "DUST RHYTHM", {PV(P_MODE, 2), PV(P_TEXTURE, 0.50), PV(P_SCATTER, 0.20), PV(P_DRIFT, 0.40), PV(P_MOTION, 0.40),
                                      PV(P_SPACE, 0.55), PV(P_TAPE, 0.80), PV(P_WIDTH, 0.60), PV(P_CUTOFF, 0.70), PV(P_RESO, 0.30),
                                      PV(P_TAPE_AGE, 0.70), PV(P_TAPE_NOISE, 0.35), PV(P_TAPE_WOW, 0.70), END_PV}},
    {"INIT", "", {END_PV}},
};
const int NFACTORY = (int)(sizeof FACTORY / sizeof FACTORY[0]);

/* every parameter of a factory preset (the rest at their defaults; START,
 * END and POSITION kept: they belong to the sample more than to the sound) */
void factory_values(int i, const int32_t *now, int32_t *v)
{
    const pv_t *p;
    int32_t st = now ? now[P_START] : 0, en = now ? now[P_END] : 0;   /* now may be v */
    pdefaults(v);
    if (now) {
        v[P_START] = st;
        v[P_END] = en;
    }
    for (p = FACTORY[i].v; p->id != 255u; p++)
        v[p->id] = pclamp(p->id, p->v);
}

/* ---------------------------------------------------------------- RANDOM */
static uint32_t *rs;
static int32_t rnd01(void) { return (int32_t)(dsp_rand(rs) >> 16); }   /* Q16 */
static int32_t rr(int32_t a, int32_t b) { return a + M16(b - a, rnd01()); }
static int32_t skew_low(int32_t a, int32_t b)
{
    int32_t u = rnd01();
    return a + M16(b - a, M16(u, u));
}
static int32_t tri(int32_t mean, int32_t width, int32_t lo, int32_t hi)
{
    int32_t v = mean + M16(rnd01() - rnd01(), width);
    return v < lo ? lo : v > hi ? hi : v;
}

static int bit(const uint8_t *b, int id) { return (b[id >> 3] >> (id & 7)) & 1; }

void randomize(int32_t *p, const uint8_t *only, const uint8_t *locks, uint32_t *seed)
{
    static const int8_t PITCHES[15] = {0, 0, 0, 0, -12, -12, 12, 12, -5, 7, 7, -7, 5, 19, -24};
    int32_t v[P_COUNT];
    int i;
    rs = seed;
    for (i = 0; i < P_COUNT; i++)
        v[i] = p[i];
    v[P_POSITION] = rr(F16(0.05), F16(0.95));
    v[P_TEXTURE] = tri(F16(0.65), F16(0.4), F16(0.15), F16(1.0));
    v[P_SCATTER] = tri(F16(0.35), F16(0.4), F16(0.03), F16(0.85));
    v[P_DRIFT] = skew_low(0, F16(0.75));
    v[P_MOTION] = skew_low(0, F16(0.85));
    v[P_PITCH] = PITCHES[((uint32_t)rnd01() * 15u) >> 16] << 16;
    v[P_SPACE] = rr(F16(0.45), F16(0.9));
    v[P_TAPE] = skew_low(0, F16(0.75));
    v[P_WIDTH] = rr(F16(0.6), F16(1.0));
    v[P_HARMONY] = skew_low(0, F16(0.7));
    v[P_SIZE_MUL] = tri(0, F16(1.0), F16(-1.5), F16(1.5));
    v[P_DENS_MUL] = tri(0, F16(1.0), F16(-1.5), F16(1.5));
    v[P_SCAN] = rnd01() < F16(0.7) ? 0 : tri(0, F16(0.35), F16(-0.5), F16(0.5));
    v[P_REVERSE] = skew_low(0, F16(0.45));
    v[P_PITCH_RAND] = rnd01() < F16(0.7) ? 0 : skew_low(F16(0.1), F16(3.0));
    v[P_SIZE_RAND] = rr(0, F16(0.6));
    v[P_WINDOW] = rnd01() < F16(0.6) ? 0 : (int32_t)(1u + (((uint32_t)rnd01() * 5u) >> 16)) << 16;
    v[P_GRAIN_TONE] = tri(0, F16(0.5), F16(-0.7), F16(0.7));
    v[P_CUTOFF] = F16(0.95) - skew_low(0, F16(0.4));
    v[P_RESO] = skew_low(0, F16(0.6));
    v[P_DRIVE] = skew_low(0, F16(0.5));
    v[P_DLY_TIME] = rr(F16(120), F16(900));
    v[P_DLY_FB] = rr(F16(0.1), F16(0.6));
    v[P_DLY_MIX] = skew_low(0, F16(0.4));
    v[P_REV_SIZE] = rr(F16(0.3), F16(1.0));
    v[P_REV_DAMP] = rr(F16(0.2), F16(0.8));
    v[P_SHIMMER] = rnd01() < F16(0.4) ? 0 : rr(F16(0.1), F16(0.55));
    v[P_TAPE_WOW] = rr(F16(0.1), F16(0.9));
    v[P_TAPE_FLUTTER] = rr(0, F16(0.7));
    v[P_TAPE_AGE] = rr(0, F16(0.8));
    v[P_OR_ACTIVITY] = rr(F16(0.1), F16(0.7));
    v[P_OR_AMBIG] = skew_low(0, F16(0.6));
    v[P_OR_GLIDE] = rr(F16(0.1), F16(0.8));
    for (i = 0; i < P_COUNT; i++)
        if (PI[i].rnd && !(locks && bit(locks, i)) && (!only || bit(only, i)))
            p[i] = pclamp(i, v[i]);
    /* musical constraints, on the result: never near-silence or mud */
#define LK(id) (locks && bit(locks, id))
    if ((p[P_FILTER_TYPE] >> 16) == 0 && p[P_CUTOFF] < F16(0.45) && !LK(P_CUTOFF))
        p[P_CUTOFF] = F16(0.45);
    if (p[P_SIZE_MUL] + p[P_DENS_MUL] < F16(-1.8) && !LK(P_DENS_MUL))
        p[P_DENS_MUL] = pclamp(P_DENS_MUL, F16(-1.8) - p[P_SIZE_MUL]);
    if (p[P_DLY_FB] > F16(0.5) && p[P_DLY_MIX] > F16(0.3) && !LK(P_DLY_FB))
        p[P_DLY_FB] = F16(0.5);
}

void random_name(char *out, int n, uint32_t *seed)
{
    static const char *const A[12] = {"AMBER", "HOLLOW", "QUIET", "VELVET", "PAPER", "SALT", "SILVER", "ASH", "LUNAR",
                                      "OPAL", "COLD", "SLOW"};
    static const char *const N[12] = {"TIDE", "CHOIR", "WIRE", "FIELD", "SHORE", "RELAY", "COMET", "LANTERN", "GARDEN",
                                      "ARCHIVE", "SIGNAL", "HARBOR"};
    uint32_t a = ((dsp_rand(seed) >> 16) * 12u) >> 16, b = ((dsp_rand(seed) >> 16) * 12u) >> 16;
    snprintf(out, (size_t)n, "%s %s", A[a], N[b]);
}
