/* SPDX-License-Identifier: MIT
 * PADLOOP: the effects' tables and the words mfxcf.c gets (mfx.h).
 */
#include <stdio.h>
#include <string.h>
#include "mfx.h"
#include "cfint.h"                        /* (no 64-bit type: PORTING rule 17) */

/* ---------------------------------------------------------------- lists: their texts and what they stand for */
/* note lengths, ticks (96 a quarter note) */
static const char T16S[] = "1/32|1/16T|1/32D|1/16|1/8T|1/16D|1/8|1/4T|1/8D|1/4|1/2T|1/4D|1/2|1/1T|1/2D|1/1";
static const int16_t T16[] = { 12, 16, 18, 24, 32, 36, 48, 64, 72, 96, 128, 144, 192, 256, 288, 384 };
static const char R22S[] = "2/1|1/1D|2/1T|1/1|1/2D|1/1T|1/2|1/4D|1/2T|1/4|1/8D|1/4T|1/8|1/16D|1/8T|1/16|1/32D|1/16T|1/32|"
                           "1/32T|1/64|1/64T";
static const int16_t R22[] = { 768, 576, 512, 384, 288, 256, 192, 144, 128, 96, 72, 64, 48, 36, 32, 24, 18, 16, 12, 8, 6, 4 };
/* 4/1 .. 1/128: Downer, To-Gu-Ro, Stopper take their part of it */
static const int16_t R9[] = { 1536, 768, 384, 192, 96, 48, 24, 12, 6, 3 };
static const char LCS[] = "FLAT|20|25|31|40|50|63|80|100|125|160|200|250|315|400|500|630|800";
static const int16_t LC[] = { 0, 20, 25, 31, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800 };
static const char LDS[] = "FLAT|80|100|125|160|200|250|315|400|500|630|800";
static const char HDS[] = "630|800|1000|1250|1600|2000|2500|3150|4000|5000|6300|8000|10000|12500|FLAT";
static const int16_t HD[] = { 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 0 };
static const char ZHS[] = "200|250|315|400|500|630|800|1000|1250|1600|2000|2500|3150|4000|5000|6300|8000|OFF";
static const char MFS[] = "200|250|315|400|500|630|800|1000|1250|1600|2000|2500|3150|4000|5000|6300|8000";
static const int16_t MF[] = { 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 0 };
static const char LFS[] = "20|25|31|40|50|63|80|100|125|160|200|250|315|400";
static const char HFS[] = "2000|2500|3150|4000|5000|6300|8000|10000|12500|16000";
static const int16_t HF[] = { 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000 };
static const char SW[] = "OFF|ON";
static const char CHS[] = "Root|Oct|UpDn|P5|m3|m5|m7|m7oct|m0|m11|M3|M5|M7|M7oct|M9|M11";
static const char SCS[] = "C Maj|Db Maj|D Maj|Eb Maj|E Maj|F Maj|Gb Maj|G Maj|Ab Maj|A Maj|Bb Maj|B Maj|"
                          "C min|Db min|D min|Eb min|E min|F min|Gb min|G min|Ab min|A min|Bb min|B min";
static const char KYS[] = "CHROMA|A|Bb|B|C|Db|D|Eb|E|F|Gb|G|Ab";
static const char HAS[] = "Root|P5|Oct|UpDn|UpDnP5|3rd|5thUp|5thDn|7thUp|7thDn";
static const char VCS[] = "Root|P5|Oct|UpDn|UpDnP5|3rd|5thUp|5thDn|7thUp|7thDn";

/* ---------------------------------------------------------------- the parameters */
enum {
    K_INT, K_PCT, K_BAL, K_DB, K_MS, K_LIST, K_HZ /* 0..200: 20 Hz .. 16 kHz */, K_CHZ /* 0..100: 331 .. 15392 Hz */,
    K_ISO /* 0 -INF, 1..108: -41.87 .. +12 dB */, K_SBG /* 0 -INF, 1..125: -52.3 .. +10.0 dB */, K_LEN /* 0..109: 0.230 ..
    0.012 s */, K_SPD /* chorus RATE 0..100: 0.33 .. 2.30 s */, K_NOTE, K_PAN, K_C10, K_SKIP0 /* -17..-1, 1..18 */, K_YR,
    K_FROM1 /* 0.. shown from 1 */, K_X10 /* 1..10 shown x 10 */, K_HZL /* a list of Hz */,
    K_BAR4, K_BAR1,                       /* (synced) 4.000 .. 0.016, 1.000 .. 0.010 bar */
};
struct par {
    const char *name;
    uint8_t kind;
    int16_t min, max, def;
    const char *list;
    uint8_t sk;                           /* with SYNC ON: this kind and list instead (its range: the list's, 0..100) */
    const char *sl;
};
struct eff { const char *name; struct par p[MFX_NPAR]; };

#define I100(n, d)  { n, K_INT, 0, 100, d, 0, 0, 0 }
#define FB(d)       { "FEEDBACK", K_PCT, 0, 99, d, 0, 0, 0 }
#define BAL(d)      { "BALANCE", K_BAL, 0, 100, d, 0, 0, 0 }
#define DBP(n, m)   { n, K_DB, -(m), m, 0, 0, 0, 0 }
#define LI(n, l, c, d) { n, K_LIST, 0, (c) - 1, d, l, 0, 0 }
#define HZL(n, l, c, d) { n, K_HZL, 0, (c) - 1, d, l, 0, 0 }
#define SWP(n, d)   { n, K_LIST, 0, 1, d, SW, 0, 0 }
#define TIM(k, m, d) { "TIME", k, 0, m, d, 0, K_LIST, T16S }
#define RAT(d, l)   { "RATE", K_INT, 0, 100, d, 0, K_LIST, l }
#define BRT(n, d, k) { n, K_INT, 0, 100, d, 0, k, 0 }
#define TONE(d)     { "TONE", K_INT, -100, 100, d, 0, 0, 0 }

static const struct eff E[MFX_N] = {
    [MFX_BYPASS] = { "Bypass", { { 0 } } },
    [MFX_FILTDRV] = { "Filter+Drive", { { "CUTOFF", K_HZ, 0, 200, 200, 0, 0, 0 }, I100("RESONANCE", 20), I100("DRIVE", 0),
        LI("FLT TYPE", "HPF|LPF", 2, 1), { "LOW FREQ", K_HZ, 0, 200, 45, 0, 0, 0 }, DBP("LOW GAIN", 24) } },
    [MFX_RESO] = { "Resonator", { { "ROOT", K_NOTE, 0, 127, 48, 0, 0, 0 }, I100("BRIGHT", 60), FB(80), LI("CHORD", CHS, 16, 0),
        I100("PANNING", 50), I100("ENV MOD", 0) } },
    [MFX_SYNCDLY] = { "Sync Delay", { LI("TIME", T16S, 16, 9), FB(40), I100("LEVEL", 60), HZL("L DAMP F", LDS, 12, 0),
        HZL("H DAMP F", HDS, 15, 14) } },
    [MFX_ISO] = { "Isolator", { { "LOW", K_ISO, 0, 108, 84, 0, 0, 0 }, { "MID", K_ISO, 0, 108, 84, 0, 0, 0 },
        { "HIGH", K_ISO, 0, 108, 84, 0, 0, 0 } } },
    [MFX_LOOPER] = { "DJFX Looper", { { "LENGTH", K_LEN, 0, 109, 0, 0, 0, 0 }, { "SPEED", K_INT, -100, 100, 100, 0, 0, 0 },
        SWP("LOOP SW", 1) } },
    [MFX_SCATTER] = { "Scatter", { { "TYPE", K_FROM1, 0, 9, 0, 0, 0, 0 }, { "DEPTH", K_X10, 1, 10, 5, 0, 0, 0 }, SWP("SCATTER", 1),
        LI("SPEED", "SINGLE|DOUBLE", 2, 0) } },
    [MFX_DOWNER] = { "Downer", { I100("DEPTH", 50), LI("RATE", "2/1|1/1|1/2|1/4|1/8|1/16|1/32", 7, 2), I100("FILTER", 0),
        SWP("PITCH", 0), I100("RESONANCE", 0) } },
    [MFX_HADOU] = { "Ha-Dou", { I100("MOD DEPTH", 50), I100("TIME", 50), I100("LEVEL", 60), HZL("LOW CUT", LCS, 18, 0),
        HZL("HIGH CUT", HDS, 15, 14), { "PRE DELAY", K_MS, 0, 100, 0, 0, 0, 0 } } },
    [MFX_KODAMA] = { "Ko-Da-Ma", { LI("TIME", T16S, 16, 9), FB(50), I100("SEND", 60), HZL("L DAMP F", LDS, 12, 0),
        HZL("H DAMP F", HDS, 15, 8), LI("MODE", "SINGLE|PAN", 2, 1) } },
    [MFX_ZANZOU] = { "Zan-Zou", { TIM(K_INT, 100, 50), { "FEEDBACK", K_INT, 0, 99, 40, 0, 0, 0 }, HZL("HF DAMP", ZHS, 18, 17),
        I100("LEVEL", 70), LI("MODE", "2TAP|3TAP|4TAP", 3, 0), SWP("SYNC", 0) } },
    [MFX_TOGURO] = { "To-Gu-Ro", { I100("DEPTH", 50), { "RATE", K_INT, 0, 100, 2, 0, K_LIST,
        "2/1|1/1|1/2|1/4|1/8|1/16|1/32|1/64|1/128" }, I100("RESONANCE", 0), I100("FLT MOD", 40), I100("AMP MOD", 0),
        SWP("SYNC", 1) } },
    [MFX_SBF] = { "SBF", { I100("INTERVAL", 50), I100("WIDTH", 60), BAL(100), LI("TYPE", "SBF1|SBF2|SBF3|SBF4|SBF5|SBF6", 6, 0),
        { "GAIN", K_SBG, 0, 125, 105, 0, 0, 0 } } },
    [MFX_STOPPER] = { "Stopper", { I100("DEPTH", 100), LI("RATE", "4/1|2/1|1/1|1/2|1/4|1/8|1/16|1/32|1/64", 9, 2),
        I100("RESONANCE", 0), I100("FLT MOD", 30), I100("AMP MOD", 50) } },
    [MFX_TAPE] = { "Tape Echo", { { "TIME", K_MS, 10, 800, 350, 0, 0, 0 }, FB(45), I100("LEVEL", 60),
        LI("MODE", "S|M|L|S+M|S+L|M+L|S+M+L", 7, 2), I100("W/F RATE", 40), I100("W/F DEPTH", 30) } },
    [MFX_TCDLY] = { "TimeCtrlDly", { TIM(K_MS, 100, 50), FB(50), I100("LEVEL", 60), HZL("L DAMP F", LDS, 12, 0),
        HZL("H DAMP F", HDS, 15, 14), SWP("SYNC", 0) } },
    [MFX_SUPER] = { "Super Filter", { I100("CUTOFF", 60), I100("RESONANCE", 40), LI("FLT TYPE", "LPF|BPF|HPF", 3, 0),
        I100("DEPTH", 0), RAT(40, R22S), SWP("SYNC", 0) } },
    [MFX_WARM] = { "WrmSaturator", { { "DRIVE", K_DB, 0, 48, 12, 0, 0, 0 }, DBP("EQ LOW", 24), DBP("EQ HIGH", 24),
        I100("LEVEL", 50) } },
    [MFX_V303] = { "303 VinylSim", { I100("COMP", 50), I100("NOISE", 30), I100("WOW FLUT", 30), I100("LEVEL", 80) } },
    [MFX_V404] = { "404 VinylSim", { I100("FREQUENCY", 50), I100("NOISE", 30), I100("WOW FLUT", 30) } },
    [MFX_CASS] = { "Cassette Sim", { I100("TONE", 50), I100("HISS", 30), { "AGE", K_YR, 0, 60, 20, 0, 0, 0 }, I100("DRIVE", 30),
        I100("WOW FLUT", 40), I100("CATCH", 0) } },
    [MFX_LOFI] = { "Lo-fi", { { "PRE FILT", K_FROM1, 0, 5, 0, 0, 0, 0 }, { "LOFI TYPE", K_FROM1, 0, 8, 3, 0, 0, 0 }, TONE(0),
        HZL("CUTOFF", MFS, 17, 16), BAL(100), I100("LEVEL", 80) } },
    [MFX_REVERB] = { "Reverb", { LI("TYPE", "AMBI|ROOM|HALL1|HALL2", 4, 2), I100("TIME", 50), I100("LEVEL", 50),
        HZL("LOW CUT", LCS, 18, 0), HZL("HIGH CUT", HDS, 15, 14), { "PRE DELAY", K_MS, 0, 100, 10, 0, 0, 0 } } },
    [MFX_CHORUS] = { "Chorus", { I100("DEPTH", 50), { "RATE", K_SPD, 0, 100, 50, 0, 0, 0 }, BAL(50), DBP("EQ LOW", 15),
        DBP("EQ HIGH", 15), I100("LEVEL", 100) } },
    [MFX_JUNO] = { "JUNO Chorus", { LI("MODE", "JUNO 1|JUNO 2|JUNO12|JX-1 1|JX-1 2", 5, 0), I100("NOISE", 0), BAL(50) } },
    [MFX_FLANGER] = { "Flanger", { I100("DEPTH", 60), BRT("RATE", 30, K_BAR4), I100("MANUAL", 40), I100("RESONANCE", 60), BAL(50),
        SWP("SYNC", 0) } },
    [MFX_PHASER] = { "Phaser", { I100("DEPTH", 60), BRT("RATE", 30, K_BAR4), I100("MANUAL", 50), I100("RESONANCE", 50), BAL(50),
        SWP("SYNC", 0) } },
    [MFX_WAH] = { "Wah", { I100("PEAK", 60), BRT("RATE", 45, K_BAR1), I100("MANUAL", 50), I100("DEPTH", 60),
        LI("FLT TYPE", "LPF|BPF", 2, 0), SWP("SYNC", 0) } },
    [MFX_SLICER] = { "Slicer", { { "PATTERN", K_FROM1, 0, 31, 0, 0, 0, 0 }, { "SPEED", K_INT, 0, 100, 3, 0, K_LIST, R22S },
        I100("DEPTH", 100), I100("SHUFFLE", 0), LI("MODE", "LEGATO|SLASH", 2, 0), SWP("SYNC", 1) } },
    [MFX_TREM] = { "Tremolo/Pan", { I100("DEPTH", 80), BRT("RATE", 45, K_BAR1), LI("TYPE", "TRE|PAN", 2, 0),
        LI("WAVE", "TRI|SQR|SIN|SAW1|SAW2|TRP", 6, 2), SWP("SYNC", 0) } },
    [MFX_CHROMPS] = { "Chromatic PS", { { "PITCH1", K_INT, -24, 12, 7, 0, 0, 0 }, { "PITCH2", K_INT, -24, 12, -12, 0, 0, 0 }, BAL(50),
        { "PAN1", K_PAN, -50, 50, 0, 0, 0, 0 }, { "PAN2", K_PAN, -50, 50, 0, 0, 0, 0 } } },
    [MFX_HYPER] = { "Hyper-Reso", { { "NOTE", K_SKIP0, 0, 34, 17, 0, 0, 0 }, LI("SPREAD", "UNISON|TINY|SMALL|MEDIUM|HUGE", 5, 2),
        I100("CHARACTER", 50), LI("SCALE", SCS, 24, 0), FB(80), I100("ENV MOD", 0) } },
    [MFX_RING] = { "Ring Mod", { I100("FREQUENCY", 50), I100("SENS", 0), BAL(50), SWP("POLARITY", 0), DBP("EQ LOW", 15),
        DBP("EQ HIGH", 15) } },
    [MFX_CRUSH] = { "Crusher", { { "FILTER", K_CHZ, 0, 100, 100, 0, 0, 0 }, I100("RATE", 50), BAL(100) } },
    [MFX_OD] = { "Overdrive", { I100("DRIVE", 50), TONE(0), BAL(100), I100("LEVEL", 50) } },
    [MFX_DIST] = { "Distortion", { I100("DRIVE", 60), TONE(0), BAL(100), I100("LEVEL", 40) } },
    [MFX_EQ] = { "Equalizer", { DBP("LOW GAIN", 15), DBP("MID GAIN", 15), DBP("HIGH GAIN", 15), HZL("LOW FREQ", LFS, 14, 10),
        HZL("MID FREQ", MFS, 17, 7), HZL("HIGH FREQ", HFS, 10, 5) } },
    [MFX_COMP] = { "Compressor", { I100("SUSTAIN", 40), I100("ATTACK", 30), I100("RATIO", 50), I100("LEVEL", 50) } },
    [MFX_SXREV] = { "SX Reverb", { I100("TIME", 50), TONE(0), BAL(30) } },
    [MFX_SXDLY] = { "SX Delay", { LI("TIME", T16S, 16, 9), FB(40), BAL(40) } },
    [MFX_CLOUD] = { "Cloud Delay", { I100("WINDOW", 50), { "PITCH", K_C10, -120, 120, 0, 0, 0, 0 }, BAL(50),
        { "FEEDBACK", K_INT, -100, 100, 40, 0, 0, 0 }, I100("CLOUDY", 50), SWP("LOFI", 0) } },
    [MFX_SPIN] = { "Back Spin", { LI("LENGTH", "1/1|1/2|1/4|1/8|1/16", 5, 1), I100("SPEED", 50), SWP("BACK SW", 0) } },
    [MFX_DJDLY] = { "DJFX Delay", { { "LENGTH", K_LEN, 0, 109, 0, 0, 0, 0 }, TIM(K_MS, 100, 50), SWP("LOOP SW", 1),
        { "FEEDBACK", K_INT, 0, 99, 40, 0, 0, 0 }, I100("LEVEL", 50), SWP("SYNC", 0) } },
    [MFX_AUTOP] = { "Auto Pitch", { { "PITCH", K_INT, -100, 100, 0, 0, 0, 0 }, { "FORMANT", K_INT, -100, 100, 0, 0, 0, 0 }, BAL(100),
        I100("AT PITCH", 100), LI("KEY", KYS, 13, 0), SWP("ROBOT", 0) } },
    [MFX_VOCODER] = { "Vocoder", { { "NOTE", K_SKIP0, 0, 34, 17, 0, 0, 0 }, { "FORMANT", K_INT, -100, 100, 0, 0, 0, 0 }, TONE(0),
        LI("SCALE", SCS, 24, 0), LI("CHORD", VCS, 10, 0), BAL(100) } },
    [MFX_HARMONY] = { "Harmony", { { "PITCH", K_INT, -100, 100, 0, 0, 0, 0 }, { "FORMANT", K_INT, -100, 100, 0, 0, 0, 0 }, BAL(50),
        I100("AT PITCH", 0), LI("KEY", KYS, 13, 4), LI("HARMONY", HAS, 10, 5) } },
    [MFX_AMP] = { "Gt Amp Sim", { LI("AMP TYPE", "JC|TWIN|BG|MATCH|MS|SLDN", 6, 0), I100("DRIVE", 50), I100("LEVEL", 50),
        { "BASS", K_INT, -100, 100, 0, 0, 0, 0 }, { "MIDDLE", K_INT, -100, 100, 0, 0, 0, 0 },
        { "TREBLE", K_INT, -100, 100, 0, 0, 0, 0 } } },
};

/* the manual's lists (p. 141-143) */
static const uint8_t L_DIRECT[] = {
    MFX_FILTDRV, MFX_RESO, MFX_SYNCDLY, MFX_ISO, MFX_LOOPER, MFX_SCATTER, MFX_DOWNER, MFX_HADOU, MFX_KODAMA, MFX_ZANZOU,
    MFX_TOGURO, MFX_SBF, MFX_STOPPER, MFX_TAPE, MFX_TCDLY, MFX_SUPER, MFX_WARM, MFX_V303, MFX_V404, MFX_CASS, MFX_LOFI,
    MFX_REVERB, MFX_CHORUS, MFX_JUNO, MFX_FLANGER, MFX_PHASER, MFX_WAH, MFX_SLICER, MFX_TREM, MFX_CHROMPS, MFX_HYPER,
    MFX_RING, MFX_CRUSH, MFX_OD, MFX_DIST, MFX_EQ, MFX_COMP, MFX_SXREV, MFX_SXDLY, MFX_CLOUD, MFX_SPIN, MFX_DJDLY };
static const uint8_t L_BUS[] = {
    MFX_BYPASS, MFX_V303, MFX_V404, MFX_CASS, MFX_LOFI, MFX_DOWNER, MFX_COMP, MFX_EQ, MFX_ISO, MFX_SUPER, MFX_FILTDRV,
    MFX_WARM, MFX_OD, MFX_DIST, MFX_CRUSH, MFX_RING, MFX_SBF, MFX_RESO, MFX_HYPER, MFX_CHROMPS, MFX_REVERB, MFX_HADOU,
    MFX_ZANZOU, MFX_SYNCDLY, MFX_TCDLY, MFX_KODAMA, MFX_TAPE, MFX_CHORUS, MFX_JUNO, MFX_FLANGER, MFX_PHASER, MFX_WAH,
    MFX_SLICER, MFX_TREM, MFX_TOGURO, MFX_LOOPER, MFX_SCATTER, MFX_SXREV, MFX_SXDLY, MFX_CLOUD };
static const uint8_t L_INPUT[] = {
    MFX_BYPASS, MFX_AUTOP, MFX_VOCODER, MFX_HARMONY, MFX_AMP, MFX_CHORUS, MFX_JUNO, MFX_REVERB, MFX_TCDLY, MFX_CHROMPS,
    MFX_DOWNER, MFX_WARM, MFX_V303, MFX_V404, MFX_CASS, MFX_LOFI, MFX_EQ, MFX_COMP };
const uint8_t *mfx_list_bus(int *n) { *n = (int)sizeof L_BUS; return L_BUS; }
const uint8_t *mfx_list_direct(int *n) { *n = (int)sizeof L_DIRECT; return L_DIRECT; }
const uint8_t *mfx_list_input(int *n) { *n = (int)sizeof L_INPUT; return L_INPUT; }

/* ---------------------------------------------------------------- values */
static int ck(int t) { return t < 0 || t >= MFX_N ? 0 : t; }
const char *mfx_name(int t) { return E[ck(t)].name; }
int mfx_np(int t)
{
    int n = 0;
    while (n < MFX_NPAR && E[ck(t)].p[n].name) n++;
    return n;
}
static const struct par *par(int t, int i) { return i >= 0 && i < mfx_np(t) ? &E[t].p[i] : 0; }
const char *mfx_pname(int t, int i) { const struct par *p = par(ck(t), i); return p ? p->name : "-"; }
int mfx_def(int t, int i) { const struct par *p = par(ck(t), i); return p ? p->def : 0; }

static int list_n(const char *l) { int n = 1; for (; *l; l++) n += *l == '|'; return n; }
static void list_txt(const char *l, int k, char *b, int n)
{
    int j = 0;
    while (k > 0 && *l) if (*l++ == '|') k--;
    while (*l && *l != '|' && j < n - 1) b[j++] = *l++;
    b[j] = 0;
}
static int sync_at(int t)                 /* its SYNC's place, -1 none */
{
    int i, n = mfx_np(t);
    for (i = 0; i < n; i++) if (!strcmp(E[t].p[i].name, "SYNC")) return i;
    return -1;
}
/* parameter i as it is now: its kind, list and range */
static const struct par *now(int t, int i, const int16_t *v, int *kind, const char **list, int *min, int *max)
{
    const struct par *p = par(ck(t), i);
    int s;
    if (!p) { *kind = K_INT; *list = 0; *min = *max = 0; return 0; }
    *kind = p->kind;
    *list = p->list;
    *min = p->min;
    *max = p->max;
    if (p->sk && (s = sync_at(t)) >= 0 && v[s]) {
        *kind = p->sk;
        *list = p->sl;
        *min = 0;
        *max = p->sl ? list_n(p->sl) - 1 : 100;
    }
    return p;
}
void mfx_range(int t, int i, const int16_t *v, int *min, int *max)
{
    int k;
    const char *l;
    (void)now(t, i, v, &k, &l, min, max);
}
void mfx_check(int t, int16_t *v)
{
    int i, a, b, s = sync_at(ck(t));
    if (s >= 0) v[s] = v[s] != 0;
    for (i = 0; i < MFX_NPAR; i++) {
        mfx_range(t, i, v, &a, &b);
        if (v[i] < a) v[i] = (int16_t)a;
        if (v[i] > b) v[i] = (int16_t)b;
    }
}
void mfx_pset(int t, int i, int16_t *v, int x)
{
    int a, b, k, c, d;
    if (!par(ck(t), i)) return;
    mfx_range(t, i, v, &a, &b);
    x = x < a ? a : x > b ? b : x;
    if (i == sync_at(t) && x != v[i]) {   /* the rate stays about where it was in the other range */
        for (k = 0; k < mfx_np(t); k++) {
            if (!E[t].p[k].sk) continue;
            mfx_range(t, k, v, &a, &b);
            v[i] = (int16_t)x;
            mfx_range(t, k, v, &c, &d);
            v[k] = (int16_t)(c + (v[k] - a) * (d - c) / (b - a));
            v[i] = (int16_t)!x;
        }
    }
    v[i] = (int16_t)x;
}
int mfx_jog(int t, int i, const int16_t *v, int d)
{
    int a, b, x;
    mfx_range(t, i, v, &a, &b);
    if (b - a > 40 && (d > 2 || d < -2)) d *= 4;    /* fast turns: further */
    x = v[i] + d;
    return x < a ? a : x > b ? b : x;
}

/* ---- numbers ---- */
static uint32_t ex2q(int32_t x)           /* 2^(x / 65536), Q16 (a cubic) */
{
    int32_t ip = x >> 16, f = (int32_t)((uint32_t)x & 0xffffu), p = 84508279;
    uint32_t m;
    p = 242880480 + cf_smulsh(p, f, 16);
    p = 746366337 + cf_smulsh(p, f, 16);
    m = 1073741824u + (uint32_t)cf_smulsh(p, f, 16);
    return ip >= 16 ? 0xffffffffu : ip >= 14 ? m << (ip - 14) : ip <= -18 ? 0 : m >> (14 - ip);
}
static int hz_of(int v) { return (int)((20u * (ex2q(v * 3161) >> 4)) >> 12); }        /* 0..200: 20 .. 16000 */
static int chz_of(int v) { return (int)((331u * (ex2q(v * 3630) >> 4)) >> 12); }      /* 0..100: 331 .. 15392 */
static int db100_iso(int v) { return v >= 84 ? (v - 84) * 50 : -4187 + (v - 1) * 4187 / 83; }
static int db100_sbf(int v) { return v >= 105 ? (v - 105) * 50 : -5230 + (v - 1) * 5230 / 104; }
static int g12(int db100) { return (int)(ex2q(db100 * 109) >> 4); }     /* dB x 100 -> Q12 */
static int len_of(int v) { return 2300 - v * 20; }                      /* DJFX LENGTH, 0.1 ms */
static int spd_of(int v) { return 33 + v * 197 / 100; }                 /* chorus RATE, 0.01 s */
static int bar1000(int kind, int v)                                     /* bars x 1000 */
{
    return kind == K_BAR4 ? (int)((4000u * (ex2q(-v * 5221) >> 4)) >> 12) : (int)((1000u * (ex2q(-v * 4354) >> 4)) >> 12);
}

void mfx_pval(int t, int i, const int16_t *v, char *b, int n)
{
    int kind, a, z, x;
    const char *l;
    static const char *const NN[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (!now(t, i, v, &kind, &l, &a, &z)) { snprintf(b, (size_t)n, "-"); return; }
    x = v[i];
    switch (kind) {
    case K_PCT: snprintf(b, (size_t)n, "%d%%", x); return;
    case K_BAL: snprintf(b, (size_t)n, "%d-%d%%", 100 - x, x); return;
    case K_DB: snprintf(b, (size_t)n, "%+ddB", x); return;
    case K_MS: snprintf(b, (size_t)n, "%dms", x); return;
    case K_LIST: list_txt(l, x, b, n); return;
    case K_HZL:
        list_txt(l, x, b, n);
        if (b[0] >= '0' && b[0] <= '9') snprintf(b + strlen(b), (size_t)n - strlen(b), "Hz");
        return;
    case K_HZ: snprintf(b, (size_t)n, "%dHz", x == 200 ? 16000 : hz_of(x)); return;
    case K_CHZ: snprintf(b, (size_t)n, "%dHz", x == 100 ? 15392 : chz_of(x)); return;
    case K_ISO:
    case K_SBG:
        if (!x) { snprintf(b, (size_t)n, "-INF"); return; }
        x = kind == K_ISO ? db100_iso(x) : db100_sbf(x);
        snprintf(b, (size_t)n, "%c%d.%02ddB", x < 0 ? '-' : '+', (x < 0 ? -x : x) / 100, (x < 0 ? -x : x) % 100);
        return;
    case K_LEN: snprintf(b, (size_t)n, "0.%03ds", len_of(x) / 10); return;
    case K_SPD: x = spd_of(x); snprintf(b, (size_t)n, "%d.%02ds", x / 100, x % 100); return;
    case K_NOTE: snprintf(b, (size_t)n, "%s%d", NN[x % 12], x / 12 - 1); return;
    case K_PAN:
        if (x) snprintf(b, (size_t)n, "%c%d", x < 0 ? 'L' : 'R', x < 0 ? -x : x);
        else snprintf(b, (size_t)n, "CENTER");
        return;
    case K_C10: snprintf(b, (size_t)n, "%c%d.%d", x < 0 ? '-' : '+', (x < 0 ? -x : x) / 10, (x < 0 ? -x : x) % 10); return;
    case K_SKIP0: x = x < 17 ? x - 17 : x - 16; snprintf(b, (size_t)n, "%d", x); return;
    case K_YR: snprintf(b, (size_t)n, "%d years", x); return;
    case K_FROM1: snprintf(b, (size_t)n, "%d", x + 1); return;
    case K_X10: snprintf(b, (size_t)n, "%d", x * 10); return;
    case K_BAR4:
    case K_BAR1: x = bar1000(kind, x); snprintf(b, (size_t)n, "%d.%03dbar", x / 1000, x % 1000); return;
    }
    snprintf(b, (size_t)n, "%d", x);
}

/* ---------------------------------------------------------------- the words */
static const int8_t CHORDS[16][6] = {     /* semitones from the root, 99 none */
    { 0, 99, 99, 99, 99, 99 }, { 0, 12, 99, 99, 99, 99 }, { 0, 12, -12, 99, 99, 99 }, { 0, 7, 99, 99, 99, 99 },
    { 0, 3, 99, 99, 99, 99 }, { 0, 3, 7, 99, 99, 99 }, { 0, 3, 7, 10, 99, 99 }, { 0, 3, 7, 10, 12, -12 },
    { 0, 3, 7, 10, 14, 99 }, { 0, 3, 7, 10, 14, 17 }, { 0, 4, 99, 99, 99, 99 }, { 0, 4, 7, 99, 99, 99 },
    { 0, 4, 7, 11, 99, 99 }, { 0, 4, 7, 11, 12, -12 }, { 0, 4, 7, 11, 14, 99 }, { 0, 4, 7, 11, 14, 18 } };
static const int8_t SPREAD[5][6] = {      /* (Hyper-Reso: the chord's root, third, fifth by octaves) */
    { 0, 0, 0, 0, 0, 0 }, { 0, 1, 2, 0, 1, 2 }, { 0, 1, 2, 12, 13, 14 }, { -12, 1, 2, 12, 13, 14 }, { -12, 2, 13, 24, 25, 14 } };
static const int8_t MAJ[7] = { 0, 2, 4, 5, 7, 9, 11 }, MIN[7] = { 0, 2, 3, 5, 7, 8, 10 };
/* harmony voices: 1..127 semitones + 64; steps of the scale + 192 */
static const uint8_t HARM[10][2] = { { 64, 0 }, { 71, 0 }, { 76, 0 }, { 76, 52 }, { 71, 59 }, { 194, 0 }, { 196, 0 },
                                     { 189, 0 }, { 198, 0 }, { 191, 0 } };
static const uint16_t SLICES[32] = {
    0xaaaa, 0x8888, 0xcccc, 0xeeee, 0xdddd, 0xb6db, 0x9249, 0xf0f0, 0xa5a5, 0xedb6, 0xfafa, 0xb5ad, 0xe4e4, 0x9696, 0xfeee, 0xff00,
    0xa8a8, 0x9292, 0xd6d6, 0xb0b0, 0xe8e8, 0xaaa8, 0xaaff, 0x88aa, 0x8aea, 0xdb6d, 0x9494, 0xf8f8, 0x8080, 0xc0f0, 0xbbbb, 0xf7de };
static const uint8_t RATES100[5] = { 50, 83, 160, 70, 130 };              /* JUNO 1, 2, 12, JX-1 1, 2: Hz x 100 */

static int note8(int n) { return n < 0 ? n + 12 * ((11 - n) / 12) : n > 127 ? n - 12 * ((n - 116) / 12) : n; }
static uint16_t b2(int lo, int hi) { return (uint16_t)((lo & 255) | (hi & 255) << 8); }
static int mhz(int v) { return (int)((50u * (ex2q(v * 5009) >> 8)) >> 8); }                /* 0..100: 0.05 .. 10 Hz */
static int chz(int v) { return hz_of(20 + v * 9 / 5); }                                   /* 0..100: ~52 Hz .. 16 kHz */

/* a NOTE of Hyper-Reso and the Vocoder: semitones from the SCALE's root (its third octave), then `step` steps of a
 * major or minor scale on it: the chord's notes */
static int scale_note(int v, int scale, int step)
{
    int o = step >= 0 ? step / 7 : -((6 - step) / 7);
    return 48 + scale % 12 + v - 17 + 12 * o + (scale >= 12 ? MIN : MAJ)[step - 7 * o];
}

void mfx_wire(int t, int on, const int16_t *v, uint32_t *w)
{
    int a[6] = { 0 }, alg = A_NONE, var = 0, dry = 0, wet = 4096, kind, lo, hi, i;
    const char *l;
    t = ck(t);
#define LEVEL(x)   (wet = (x) * 4096 / 100)
#define LEVEL2(x)  (wet = (x) * 8192 / 100)
#define BALANCE(x) (dry = (x) <= 50 ? 4096 : (100 - (x)) * 4096 / 50, wet = wet * ((x) >= 50 ? 50 : (x)) / 50)
#define SYNCED(i)  (now(t, i, v, &kind, &l, &lo, &hi), kind == K_LIST || kind >= K_BAR4)
    switch (t) {
    case MFX_FILTDRV:
        alg = A_FILT; a[0] = hz_of(v[0]); a[1] = v[1]; a[2] = v[2]; a[3] = v[3]; a[4] = hz_of(v[4]); a[5] = v[5];
        break;
    case MFX_RESO: case MFX_HYPER: {
        int n[6];
        alg = A_RESO;
        if (t == MFX_RESO) {
            for (i = 0; i < 6; i++) n[i] = CHORDS[v[3]][i] == 99 ? 255 : note8(v[0] + CHORDS[v[3]][i]);
            a[0] = b2(v[1], v[2]);
            a[1] = b2(v[4], v[5]);
            a[5] = 0;
        } else {
            for (i = 0; i < 6; i++) {     /* SPREAD: octave x 12 + which of the chord's three */
                int s = SPREAD[v[1]][i], o = (s + 12) / 12 - 1, k = s - o * 12;
                n[i] = note8(scale_note(v[0], v[3], k * 2) + o * 12);
            }
            a[0] = b2(20 + v[2] * 8 / 10, v[4]);
            a[1] = b2(60, v[5]);
            a[5] = v[2] / 5;              /* (the detuning, cents) */
        }
        for (i = 0; i < 3; i++) a[2 + i] = b2(n[2 * i], n[2 * i + 1]);
        dry = 2048;
        break;
    }
    case MFX_SYNCDLY: case MFX_KODAMA: case MFX_SXDLY:
        alg = A_DLY; a[0] = -T16[v[0]]; a[1] = v[1]; a[5] = 100; dry = 4096;
        if (t == MFX_SXDLY) { BALANCE(v[2]); break; }
        a[2] = v[3] ? LC[v[3] + 6] : 0;
        a[3] = HD[v[4]];
        if (t == MFX_KODAMA) { a[4] = v[5]; a[5] = v[2]; } else LEVEL(v[2]);
        break;
    case MFX_TCDLY:
        alg = A_DLY; var = 1; a[0] = SYNCED(0) ? -T16[v[0]] : v[0]; a[1] = v[1]; a[2] = v[3] ? LC[v[3] + 6] : 0; a[3] = HD[v[4]];
        a[5] = 100; dry = 4096; LEVEL(v[2]);
        break;
    case MFX_ZANZOU:
        alg = A_DLY; var = 2; a[0] = SYNCED(0) ? -T16[v[0]] : 5 + v[0] * 5; a[1] = v[1]; a[3] = MF[v[2]]; a[4] = v[4] + 2;
        a[5] = 100; dry = 4096; LEVEL(v[3]);
        break;
    case MFX_ISO:
        alg = A_ISO;
        for (i = 0; i < 3; i++) a[i] = v[i] ? g12(db100_iso(v[i])) : 0;
        break;
    case MFX_LOOPER: alg = A_LOOP; a[0] = len_of(v[0]); a[1] = v[1]; a[2] = v[2]; break;
    case MFX_DJDLY:
        alg = A_LOOP; var = 1; a[0] = len_of(v[0]); a[1] = 100; a[2] = v[2]; a[3] = SYNCED(1) ? -T16[v[1]] : v[1]; a[4] = v[3]; a[5] = v[4];
        break;
    case MFX_SCATTER: alg = A_SCAT; a[0] = v[0]; a[1] = v[1]; a[2] = v[2]; a[3] = v[3]; break;
    case MFX_DOWNER: alg = A_DOWN; a[0] = v[0]; a[1] = -R9[v[1] + 1]; a[2] = v[4]; a[3] = v[2]; a[5] = v[3]; break;
    case MFX_TOGURO:
        alg = A_DOWN; var = 1; a[0] = v[0]; a[1] = SYNCED(1) ? -R9[v[1] + 1] : mhz(v[1]); a[2] = v[2]; a[3] = v[3]; a[4] = v[4];
        break;
    case MFX_STOPPER: alg = A_DOWN; var = 2; a[0] = v[0]; a[1] = -R9[v[1]]; a[2] = v[2]; a[3] = v[3]; a[4] = v[4]; break;
    case MFX_HADOU:
        alg = A_REV; var = 1; a[0] = 80; a[1] = 500 + v[1] * v[1] * 2; a[2] = LC[v[3]]; a[3] = HD[v[4]]; a[4] = v[5]; a[5] = v[0];
        dry = 4096; LEVEL(v[2]);
        break;
    case MFX_REVERB: {
        static const uint8_t SZ[4] = { 0, 30, 65, 100 };
        static const int16_t TM[4] = { 60, 120, 260, 420 };      /* T60 at TIME 50, x 10 ms */
        alg = A_REV; a[0] = SZ[v[0]]; a[1] = 100 + TM[v[0]] * v[1] * v[1] / 250; a[2] = LC[v[3]]; a[3] = HD[v[4]]; a[4] = v[5];
        dry = 4096; LEVEL(v[2]);
        break;
    }
    case MFX_SXREV:
        alg = A_REV; a[0] = 55; a[1] = 200 + v[0] * v[0]; a[2] = v[1] > 0 ? 60 + v[1] * 6 : 0;
        a[3] = v[1] < 0 ? hz_of(180 + v[1]) : 11000; a[4] = 5; BALANCE(v[2]);
        break;
    case MFX_SBF: alg = A_SBF; a[0] = v[0]; a[1] = v[1]; a[2] = v[3]; wet = v[4] ? g12(db100_sbf(v[4])) : 0; BALANCE(v[2]); break;
    case MFX_TAPE: {
        static const uint8_t H[7] = { 1, 2, 4, 3, 5, 6, 7 };
        alg = A_TAPE; a[0] = v[0]; a[1] = v[1]; a[2] = H[v[3]]; a[3] = v[4]; a[4] = v[5]; dry = 4096; LEVEL(v[2]);
        break;
    }
    case MFX_SUPER: alg = A_SUPER; a[0] = chz(v[0]); a[1] = v[1]; a[2] = v[2]; a[3] = v[3]; a[4] = SYNCED(4) ? -R22[v[4]] : mhz(v[4]); break;
    case MFX_WAH:
        alg = A_SUPER; var = 1; a[0] = hz_of(60 + v[2]); a[1] = v[0]; a[2] = v[4]; a[3] = v[3];
        a[4] = SYNCED(1) ? -(bar1000(K_BAR1, v[1]) * 384 / 1000) : mhz(v[1]);
        break;
    case MFX_WARM: alg = A_SAT; a[0] = v[0] * 10; a[1] = v[1]; a[2] = v[2]; LEVEL2(v[3]); break;
    case MFX_OD: case MFX_DIST:
        alg = A_SAT; var = t == MFX_OD ? 1 : 2; a[0] = (t == MFX_OD ? 40 : 120) + v[0] * 36 / 10; a[1] = -v[1] / 9; a[2] = v[1] / 9;
        a[4] = 9000; LEVEL2(v[3]); BALANCE(v[2]);
        break;
    case MFX_AMP: {                       /* the drive at 0 and what 100 adds (dB x 10), mid, treble, the speaker's top */
        static const int16_t AM[6][5] = { { 0, 180, -2, 3, 6500 }, { 40, 220, -4, 4, 5600 }, { 60, 260, -3, 3, 5000 },
                                          { 80, 280, 1, 2, 5200 }, { 140, 300, 4, 2, 4600 }, { 220, 320, 2, 1, 4300 } };
        const int16_t *m = AM[v[0]];
        alg = A_SAT; var = 3; a[0] = m[0] + v[1] * m[1] / 100; a[1] = v[3] * 12 / 100; a[2] = m[3] + v[5] * 12 / 100;
        a[3] = m[2] + v[4] * 12 / 100; a[4] = m[4]; LEVEL2(v[2]);
        break;
    }
    case MFX_V303: alg = A_VINYL; a[0] = v[0]; a[1] = v[1]; a[2] = v[2]; a[3] = 60; a[4] = 11000; LEVEL(v[3]); break;
    case MFX_V404: alg = A_VINYL; var = 1; a[1] = v[1]; a[2] = v[2]; a[3] = 20 + v[0] * 4; a[4] = hz_of(200 - v[0] * 6 / 10); break;
    case MFX_CASS:
        alg = A_VINYL; var = 2; a[0] = v[3]; a[1] = v[1]; a[2] = v[4]; a[3] = 40 + v[2]; a[4] = hz_of(150 + v[0] * 40 / 100 - v[2] * 5 / 10);
        a[5] = v[5];
        break;
    case MFX_LOFI: {
        static const int16_t PL[6] = { 0, 80, 200, 0, 0, 400 }, PH[6] = { 0, 9000, 6000, 4000, 2500, 3500 };
        static const int16_t RT[9] = { 300, 400, 512, 700, 900, 1200, 1700, 2400, 3500 }, BT[9] = { 14, 12, 12, 10, 9, 8, 7, 6, 5 };
        alg = A_LOFI; a[0] = PH[v[0]]; a[5] = PL[v[0]]; a[1] = RT[v[1]]; a[2] = BT[v[1]]; a[3] = v[2] * 12 / 100; a[4] = MF[v[3]];
        LEVEL(v[5]); BALANCE(v[4]);
        break;
    }
    case MFX_CRUSH: alg = A_LOFI; a[0] = chz_of(v[0]); a[1] = 256 + v[1] * v[1] * 9 / 10; a[2] = 24; BALANCE(v[2]); break;
    case MFX_CHORUS: alg = A_CHO; a[0] = v[0]; a[1] = 100000 / spd_of(v[1]); a[2] = 1200; a[3] = v[3]; a[4] = v[4]; LEVEL(v[5]);
        BALANCE(v[2]); dry = dry * v[5] / 100; break;
    case MFX_JUNO: alg = A_CHO; var = 2; a[0] = v[0] == 2 ? 12 : v[0] >= 3 ? 70 : 55; a[1] = RATES100[v[0]] * 10 * (v[0] == 2 ? 5 : 1);
        a[2] = 340; a[5] = v[1]; BALANCE(v[2]); break;
    case MFX_FLANGER: alg = A_CHO; var = 1; a[0] = v[0]; a[1] = SYNCED(1) ? -(bar1000(K_BAR4, v[1]) * 384 / 1000) : mhz(v[1]);
        a[2] = 40 + (100 - v[2]) * 7; a[5] = v[3]; BALANCE(v[4]); break;
    case MFX_PHASER: alg = A_PHA; a[0] = v[0]; a[1] = SYNCED(1) ? -(bar1000(K_BAR4, v[1]) * 384 / 1000) : mhz(v[1]);
        a[2] = v[2]; a[3] = v[3]; BALANCE(v[4]); break;
    case MFX_SLICER: alg = A_SLICE; a[0] = SLICES[v[0]]; a[1] = SYNCED(1) ? -R22[v[1]] : mhz(v[1]); a[2] = v[2]; a[3] = v[3]; a[4] = v[4]; break;
    case MFX_TREM: alg = A_TREM; a[0] = v[0]; a[1] = SYNCED(1) ? -(bar1000(K_BAR1, v[1]) * 384 / 1000) : mhz(v[1]); a[2] = v[2]; a[3] = v[3]; break;
    case MFX_CHROMPS: alg = A_PS; a[0] = v[0] * 100; a[1] = v[1] * 100; a[2] = v[3]; a[3] = v[4]; BALANCE(v[2]); break;
    case MFX_RING: alg = A_RING; a[0] = (int)((200u * (ex2q(v[0] * 4588) >> 8)) >> 8); a[1] = v[1]; a[2] = v[3]; a[3] = v[4]; a[4] = v[5];
        BALANCE(v[2]); break;
    case MFX_EQ: alg = A_EQ; a[0] = v[0]; a[1] = v[1]; a[2] = v[2]; a[3] = LC[v[3] + 1]; a[4] = MF[v[4]]; a[5] = HF[v[5]]; break;
    case MFX_COMP: alg = A_COMP; a[0] = v[0]; a[1] = v[1]; a[2] = v[2]; LEVEL2(v[3]); break;
    case MFX_CLOUD: alg = A_CLOUD; a[0] = v[0]; a[1] = v[1]; a[2] = v[3]; a[3] = v[4]; a[4] = v[5]; BALANCE(v[2]); break;
    case MFX_SPIN: alg = A_SPIN; a[0] = -(384 >> v[0]); a[1] = v[1]; a[2] = v[2]; break;
    case MFX_AUTOP: case MFX_HARMONY:
        alg = A_VOICE; a[0] = v[0] * 12; a[1] = v[1] * 12; a[2] = v[3]; a[3] = v[4] ? (v[4] + 8) % 12 + 1 : 0; BALANCE(v[2]);
        if (t == MFX_AUTOP) a[4] = v[5]; else a[5] = b2(HARM[v[5]][0], HARM[v[5]][1]);
        break;
    case MFX_VOCODER: {
        int n[4] = { 255, 255, 255, 255 }, k;
        alg = A_VOCO;
        n[0] = scale_note(v[0], v[3], 0);
        for (k = 0; k < 2; k++) {
            int h = HARM[v[4]][k];
            if (h && h < 128) n[1 + k] = n[0] + h - 64;
            else if (h) n[1 + k] = scale_note(v[0], v[3], h - 192);
        }
        a[0] = b2(note8(n[0]), v[4] ? note8(n[1]) : 255); a[1] = b2(n[2] == 255 ? 255 : note8(n[2]), 255);
        a[2] = v[1]; a[3] = v[2]; BALANCE(v[5]);
        break;
    }
    }
    w[0] = (uint32_t)alg | (uint32_t)var << 8 | (uint32_t)(on && alg) << 16 | (uint32_t)t << 24;
    w[1] = (uint32_t)(dry > 32767 ? 32767 : dry) | (uint32_t)(wet > 32767 ? 32767 : wet) << 16;
    for (i = 0; i < 3; i++) w[2 + i] = (uint32_t)(uint16_t)a[2 * i] | (uint32_t)(uint16_t)a[2 * i + 1] << 16;
}
