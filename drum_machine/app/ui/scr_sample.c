/*
 * Sample settings (HOME -> F2 EDIT): every setting of the selected kit
 * sample in one list.
 *
 *   jog / <<| |>>   choose a setting (edit off)
 *   REC             edit on / off (REC LED on while on):
 *                   jog = change the value, <<| |>> = big steps
 *   F2 - / F3 +     change the value (also with edit off)
 *   F4 EDIT         edit on / off, like REC (label *EDIT while on)
 *   F1 BACK, HOME   back to the kit
 *   PLAY            hear the sample; REC1-8 play and select (the screen
 *                   follows the selected sample); faders work as on HOME
 *
 * Mode "wave" (wavetable, sample in RAM): the play region is cut into frames
 * of "WT size" samples (f = from the file's clm chunk, else 2048; x = frames),
 * one frame loops as a cycle (tune 0 = C-4); "WT pos" = frame at envelope 0,
 * "Env>Pos" = how far the ADSR moves it (+-127 = the whole table), "Env>Amp"
 * off = full level (the ADSR only moves the position).  Frames are switched,
 * not crossfaded, unless:
 *   WT xfade   real-time crossfade of the two frames around the position
 *              (the voice costs ~2x CPU)
 *   WT frames  in-between frames precalculated when the setting is chosen
 *              (64/128/256 frames, no CPU, RAM: "In RAM" includes it)
 *   WT mipmap  a band-limited copy per octave, no aliasing (no CPU, ~2x RAM;
 *              frame sizes that are powers of two, 32..4096)
 * "*" after frames / mipmap = no table (being built, no memory, or nothing
 * to add: the file already has that many frames).
 *
 * Mode "grain" (granular, sample in RAM, like the P-6 granular pad): grains
 * of "G size" (2 ms..2 s) are cut around a play head that starts at "G pos"
 * and moves at "G speed" (x0.05, +-4.00, 0 = frozen; back to G pos past
 * either end); "G dens" = grains overlapping (0.5..8.0), "G shape" = window
 * (flat, 1-49 fade out, 50 triangle, 51-100 fade in), "G spread" = random
 * start after the head (before it when the speed is negative, % of the
 * region), "G reverse" = % of grains played backwards, "G jitter" = random
 * timing, "G keyf" 127 = same source length on every note (shorter grains
 * on high notes), "G start" hot = full density at once, cold = builds up.
 * Grain settings follow live while the note sounds.
 *
 * Per note (per grain in grain mode): "Auto pan" alt / swing / rnd, "Lvl
 * jitter" (random level drop %), "Detune" (random +- cents).  "Chop" 2..64
 * cuts the region into equal slices, the note picks one (C-4 = the first,
 * wrapping), at the sample's own pitch.
 *
 * Envelopes: "Env mode" adsr; adr = the release starts when the decay
 * reaches the sustain level, held or not; cyclic = attack/decay repeat while
 * held (an LFO: moves WT pos, the filter and the level).  Pitch envelope
 * "P.depth" (+-48 st at the peak, the sustain level = the note's pitch) with
 * its own mode / times / sustain, "P.vel" = velocity scales the depth.
 *
 * Filter lpf / bpf / hpf / peak (+12 dB at the cutoff), resonant (Cutoff
 * 0..127 = 20 Hz..18 kHz, Reso), Env>Flt = how far the same ADSR moves the
 * cutoff (+-127 steps), "Flt key" = cutoff follows the note (127 = 1:1),
 * "Flt vel" = velocity moves it; cutoff, reso, type and amount follow live,
 * Filter on/off acts on the next note.
 *
 * Rows that do nothing in the current mode are hidden (wave / grain rows,
 * pitch envelope rows while P.depth is 0, filter rows while it is off).
 *
 * Changes act on the next note (volume and pan at once) and are saved with
 * the kit by the autosave.  Times of the play region and loop are shown in
 * samples (frames of the file) and changed by 1 sample (big: 1000); a fast
 * jog spin moves more (steps x speed).
 */
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "tables.h"
#include "wavetable.h"
extern const uint16_t flt_hz[128];

enum {
    P_MODE, P_WTSIZE, P_WTPOS, P_ENVPOS, P_ENVAMP, P_WTXF, P_WTFR, P_WTMIP,
    P_GPOS, P_GSPEED, P_GSIZE, P_GDENS, P_GSHAPE, P_GSPREAD, P_GREV, P_GJIT, P_GKEYF, P_GSTART,
    P_VOL, P_PAN, P_APAN, P_LJIT, P_TUNE, P_FINE, P_DETUNE, P_CHOP,
    P_EMODE, P_ATT, P_DEC, P_SUS, P_REL,
    P_PDEPTH, P_PMODE, P_PATT, P_PDEC, P_PSUS, P_PREL, P_PVEL,
    P_FLT, P_CUT, P_RES, P_ENVF, P_FKEY, P_FVEL, P_VEL,
    P_CHOKE, P_REV, P_START, P_END, P_LSTART, P_LEND, P_STREAM,
    P_FORMAT, P_LENGTH, P_USED,             /* read only: the file */
    P_COUNT
};
static const char *const pname[P_COUNT] = {
    "Mode", "WT size", "WT pos", "Env>Pos", "Env>Amp", "WT xfade", "WT frames", "WT mipmap",
    "G pos", "G speed", "G size", "G dens", "G shape", "G spread", "G reverse", "G jitter", "G keyf", "G start",
    "Volume", "Pan", "Auto pan", "Lvl jitter", "Tune", "Fine", "Detune", "Chop",
    "Env mode", "Attack", "Decay", "Sustain", "Release",
    "P.depth", "P.mode", "P.attack", "P.decay", "P.sustain", "P.release", "P.vel",
    "Filter", "Cutoff", "Reso", "Env>Flt", "Flt key", "Flt vel", "Vel sens",
    "Choke", "Reverse", "Start", "End", "Loop start", "Loop end", "Memory",
    "Format", "Length", "In RAM",
};

static int edit_on;

/* the rows shown for these settings: nothing that does nothing in this mode */
static int shown(const struct sound_params *sp, int p)
{
    if (p >= P_WTSIZE && p <= P_WTMIP) return sp->mode == PM_WAVE;
    if (p >= P_GPOS && p <= P_GSTART) return sp->mode == PM_GRAIN;
    if (p == P_CHOP || p == P_REV) return !PM_RAM_ONLY(sp->mode);
    if (p >= P_PMODE && p <= P_PVEL) return sp->pe_depth != 0;
    if (p >= P_CUT && p <= P_FVEL) return sp->filter != FT_OFF;
    if (p == P_LSTART || p == P_LEND) return sp->mode == PM_LOOP;
    return 1;
}

static int vis[P_COUNT], nvis;

static void make_rows(const struct sound_params *sp)
{
    int p;
    nvis = 0;
    for (p = 0; p < P_COUNT; p++)
        if (shown(sp, p)) vis[nvis++] = p;
}

static void fmt_ms(char *b, size_t n, uint32_t ms)
{
    if (ms < 1000) snprintf(b, n, "%ums", (unsigned)ms);
    else snprintf(b, n, "%u.%02us", (unsigned)(ms / 1000), (unsigned)(ms % 1000 / 10));
}

static void value_text(const struct kit_slot *ks, int p, char *b, size_t n)
{
    const struct sound_params *sp = &ks->p;
    const struct sample *s = ks->smp;
    switch (p) {
    case P_MODE:
        if (PM_RAM_ONLY(sp->mode) && s && s->sf) snprintf(b, n, "%s(strm!)", mode_name(sp->mode));
        else snprintf(b, n, "%s", mode_name(sp->mode));
        break;
    case P_GPOS:   snprintf(b, n, "%d", sp->g_pos); break;
    case P_GSPEED: {
        int v = sp->g_speed * 5, a = v < 0 ? -v : v;
        snprintf(b, n, "%c%d.%02d", v < 0 ? '-' : v > 0 ? '+' : ' ', a / 100, a % 100);
        break;
    }
    case P_GSIZE: {
        uint32_t t = engine_grain_ms10(sp->g_size);         /* tenths of ms */
        if (t < 1000) snprintf(b, n, "%u.%ums", (unsigned)(t / 10), (unsigned)(t % 10));
        else fmt_ms(b, n, (t + 5) / 10);
        break;
    }
    case P_GDENS:  snprintf(b, n, "x%d.%d", sp->g_dens / 2, sp->g_dens & 1 ? 5 : 0); break;
    case P_GSHAPE:
        if (!sp->g_shape) snprintf(b, n, "flat");
        else snprintf(b, n, "%d %s", sp->g_shape, sp->g_shape < 50 ? "out" : sp->g_shape == 50 ? "tri" : "in");
        break;
    case P_GSPREAD: snprintf(b, n, "%d%%", sp->g_spread); break;
    case P_GREV:   snprintf(b, n, "%d%%", sp->g_rev); break;
    case P_GJIT:   snprintf(b, n, "%d%%", sp->g_jit); break;
    case P_GKEYF:  snprintf(b, n, "%d", sp->g_keyf); break;
    case P_GSTART: snprintf(b, n, "%s", sp->g_hot ? "hot" : "cold"); break;
    case P_APAN:   snprintf(b, n, "%s", autopan_name(sp->auto_pan)); break;
    case P_LJIT:   snprintf(b, n, "%d%%", sp->lvl_jit); break;
    case P_DETUNE: snprintf(b, n, "%d ct", sp->detune); break;
    case P_CHOP:   if (sp->chop) snprintf(b, n, "%d", sp->chop); else snprintf(b, n, "off"); break;
    case P_EMODE:  snprintf(b, n, "%s", env_mode_name(sp->env_mode)); break;
    case P_PDEPTH: if (sp->pe_depth) snprintf(b, n, "%+d st", sp->pe_depth); else snprintf(b, n, "off"); break;
    case P_PMODE:  snprintf(b, n, "%s", env_mode_name(sp->pe_mode)); break;
    case P_PATT:   fmt_ms(b, n, tab_time_ms[sp->pe_attack]); break;
    case P_PDEC:   fmt_ms(b, n, tab_time_ms[sp->pe_decay]); break;
    case P_PSUS:   snprintf(b, n, "%d", sp->pe_sustain); break;
    case P_PREL:   fmt_ms(b, n, tab_time_ms[sp->pe_release]); break;
    case P_PVEL:   snprintf(b, n, "%d", sp->pe_vel); break;
    case P_FKEY:   snprintf(b, n, "%d", sp->flt_key); break;
    case P_FVEL:   snprintf(b, n, "%d", sp->flt_vel); break;
    case P_WTSIZE: {                    /* size and frames in the play region */
        uint32_t sz = sp->wt_size ? 128u << (sp->wt_size - 1) : (s && s->wt_frame ? s->wt_frame : 2048);
        uint32_t st = ks->start, en = s ? (ks->end && ks->end <= s->frames ? ks->end : s->frames) : 0;
        uint32_t len = en > st ? en - st : 0;
        if (sz > len) sz = len;
        snprintf(b, n, "%s%u x%u", sp->wt_size ? "" : "f", (unsigned)sz, (unsigned)(sz ? len / sz : 0));
        break;
    }
    case P_WTPOS:  snprintf(b, n, "%d", sp->wt_pos); break;
    case P_ENVPOS: snprintf(b, n, "%+d", sp->env_pos); break;
    case P_ENVAMP: snprintf(b, n, "%s", sp->env_amp ? "on" : "off"); break;
    case P_WTXF:   snprintf(b, n, "%s", sp->wt_xfade ? "on" : "off"); break;
    case P_WTFR:                        /* * = table not built (yet / no memory / nothing to add) */
        if (!sp->wt_frames) snprintf(b, n, "off");
        else snprintf(b, n, "%u%s", (unsigned)wt_want_frames(sp->wt_frames),
                      ks->wt && ks->wt->nf >= wt_want_frames(sp->wt_frames) ? "" : "*");
        break;
    case P_WTMIP:
        if (!sp->wt_mip) snprintf(b, n, "off");
        else snprintf(b, n, "%s", ks->wt && ks->wt->levels > 1 ? "on" : "on*");
        break;
    case P_VOL:   snprintf(b, n, "%d", sp->vol); break;
    case P_PAN:
        if (sp->pan == 64) snprintf(b, n, "C");
        else snprintf(b, n, "%c%d", sp->pan < 64 ? 'L' : 'R', sp->pan < 64 ? 64 - sp->pan : sp->pan - 64);
        break;
    case P_TUNE:  snprintf(b, n, "%+d st", sp->tune); break;
    case P_FINE:  snprintf(b, n, "%+d ct", sp->fine); break;
    case P_ATT:   fmt_ms(b, n, tab_time_ms[sp->attack]); break;
    case P_DEC:   fmt_ms(b, n, tab_time_ms[sp->decay]); break;
    case P_SUS:   snprintf(b, n, "%d", sp->sustain); break;
    case P_REL:   fmt_ms(b, n, tab_time_ms[sp->release]); break;
    case P_FLT:   snprintf(b, n, "%s", filter_name(sp->filter)); break;
    case P_CUT:
        if (flt_hz[sp->cutoff] < 1000) snprintf(b, n, "%d %uHz", sp->cutoff, flt_hz[sp->cutoff]);
        else snprintf(b, n, "%d %u.%uk", sp->cutoff, flt_hz[sp->cutoff] / 1000, flt_hz[sp->cutoff] % 1000 / 100);
        break;
    case P_RES:   snprintf(b, n, "%d", sp->reso); break;
    case P_ENVF:  snprintf(b, n, "%+d", sp->env_flt); break;
    case P_VEL:   snprintf(b, n, "%d", sp->vel_sens); break;
    case P_CHOKE: if (sp->choke) snprintf(b, n, "%d", sp->choke); else snprintf(b, n, "off"); break;
    case P_REV:   snprintf(b, n, "%s", !sp->reverse ? "off" : s && s->sf ? "on(RAM)" : "on"); break;
    case P_START: snprintf(b, n, "%u", (unsigned)ks->start); break;
    case P_END:   if (ks->end) snprintf(b, n, "%u", (unsigned)ks->end); else snprintf(b, n, "end"); break;
    case P_LSTART:
        if (ks->loop_start) snprintf(b, n, "%u", (unsigned)ks->loop_start);
        else snprintf(b, n, s && s->has_loop ? "file" : "start");
        break;
    case P_LEND:
        if (ks->loop_end) snprintf(b, n, "%u", (unsigned)ks->loop_end);
        else snprintf(b, n, s && s->has_loop ? "file" : "end");
        break;
    case P_STREAM:
        if (s && s->sf) snprintf(b, n, "stream");
        else snprintf(b, n, "RAM");
        break;
    case P_FORMAT:
        if (s) snprintf(b, n, "%u%s %s %uk", s->src_bits, s->src_float ? "f" : "b",
                        s->src_channels > 1 ? "st" : "mo", (unsigned)(s->rate / 1000));
        else b[0] = 0;
        break;
    case P_LENGTH: if (s) snprintf(b, n, "%u", (unsigned)s->frames); else b[0] = 0; break;
    case P_USED:   snprintf(b, n, "%uK", (unsigned)((smp_mem(s) + (ks->wt ? ks->wt->bytes : 0)) / 1024)); break;
    }
}

static void item(int i, char *b, void *ctx)
{
    char v[12];
    value_text((const struct kit_slot *)ctx, vis[i], v, sizeof v);
    snprintf(b, TEXT_COLS + 1, "%-10s%11s", pname[vis[i]], v);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static uint32_t clamp_fr(int32_t v, uint32_t max)
{
    return v < 0 ? 0 : v > (int32_t)max ? max : (uint32_t)v;
}

/* change setting p of sample i by d steps (big: coarse steps) */
static void change(int i, int p, int d, int big)
{
    struct kit_slot *ks = &A.kit.s[i];
    struct sound_params *sp = &ks->p;
    const struct sample *s = ks->smp;
    uint32_t frames = s ? s->frames : 0;
    int32_t unit = big ? 1000 : 1;                             /* samples */
    int k = big ? 10 : 1;
    if (!d) return;
    app_mark_kit();
    switch (p) {
    case P_MODE:
        sp->mode = (uint8_t)((sp->mode + PM_COUNT + (d > 0 ? 1 : -1)) % PM_COUNT);
        if (PM_RAM_ONLY(sp->mode) && ks->stream == 1) app_set_stream(i, 0);   /* wavetables / grains play from RAM */
        break;
    case P_GPOS:   sp->g_pos = (uint8_t)clampi(sp->g_pos + d * k, 0, 127); break;
    case P_GSPEED: sp->g_speed = (int8_t)clampi(sp->g_speed + d * k, -80, 80); break;
    case P_GSIZE:  sp->g_size = (uint8_t)clampi(sp->g_size + d * k, 0, 127); break;
    case P_GDENS:  sp->g_dens = (uint8_t)clampi(sp->g_dens + (d > 0 ? 1 : -1), 1, 16); break;
    case P_GSHAPE: sp->g_shape = (uint8_t)clampi(sp->g_shape + d * k, 0, 100); break;
    case P_GSPREAD: sp->g_spread = (uint8_t)clampi(sp->g_spread + d * k, 0, 100); break;
    case P_GREV:   sp->g_rev = (uint8_t)clampi(sp->g_rev + d * k, 0, 100); break;
    case P_GJIT:   sp->g_jit = (uint8_t)clampi(sp->g_jit + d * k, 0, 100); break;
    case P_GKEYF:  sp->g_keyf = (uint8_t)clampi(sp->g_keyf + d * k, 0, 127); break;
    case P_GSTART: sp->g_hot = d > 0; break;
    case P_APAN:   sp->auto_pan = (uint8_t)clampi(sp->auto_pan + (d > 0 ? 1 : -1), 0, AP_COUNT - 1); break;
    case P_LJIT:   sp->lvl_jit = (uint8_t)clampi(sp->lvl_jit + d * k, 0, 100); break;
    case P_DETUNE: sp->detune = (uint8_t)clampi(sp->detune + d * k, 0, 100); break;
    case P_CHOP: {                             /* off, 2..64 */
        int v = clampi((sp->chop ? sp->chop : 1) + d * k, 1, CHOP_MAX);
        sp->chop = (uint8_t)(v < 2 ? 0 : v);
        break;
    }
    case P_EMODE:  sp->env_mode = (uint8_t)clampi(sp->env_mode + (d > 0 ? 1 : -1), 0, EM_COUNT - 1); break;
    case P_PDEPTH: sp->pe_depth = (int8_t)clampi(sp->pe_depth + d * (big ? 12 : 1), -48, 48); break;
    case P_PMODE:  sp->pe_mode = (uint8_t)clampi(sp->pe_mode + (d > 0 ? 1 : -1), 0, EM_COUNT - 1); break;
    case P_PATT:   sp->pe_attack = (uint8_t)clampi(sp->pe_attack + d * k, 0, 127); break;
    case P_PDEC:   sp->pe_decay = (uint8_t)clampi(sp->pe_decay + d * k, 0, 127); break;
    case P_PSUS:   sp->pe_sustain = (uint8_t)clampi(sp->pe_sustain + d * k, 0, 127); break;
    case P_PREL:   sp->pe_release = (uint8_t)clampi(sp->pe_release + d * k, 0, 127); break;
    case P_PVEL:   sp->pe_vel = (uint8_t)clampi(sp->pe_vel + d * k, 0, 127); break;
    case P_FKEY:   sp->flt_key = (uint8_t)clampi(sp->flt_key + d * k, 0, 127); break;
    case P_FVEL:   sp->flt_vel = (uint8_t)clampi(sp->flt_vel + d * k, 0, 127); break;
    case P_WTSIZE: sp->wt_size = (uint8_t)clampi(sp->wt_size + (d > 0 ? 1 : -1), 0, WT_SIZES - 1); break;
    case P_WTPOS:  sp->wt_pos = (uint8_t)clampi(sp->wt_pos + d * k, 0, 127); break;
    case P_ENVPOS: sp->env_pos = (int8_t)clampi(sp->env_pos + d * k, -127, 127); break;
    case P_ENVAMP: sp->env_amp = d > 0; break;
    case P_WTXF:   sp->wt_xfade = d > 0; break;
    case P_WTFR:   sp->wt_frames = (uint8_t)clampi(sp->wt_frames + (d > 0 ? 1 : -1), 0, 3); break;
    case P_WTMIP:  sp->wt_mip = d > 0; break;
    case P_VOL:   sp->vol = (uint8_t)clampi(sp->vol + d * k, 0, 127); break;
    case P_PAN:   sp->pan = (uint8_t)clampi(sp->pan + d * k, 0, 127); break;
    case P_TUNE:  sp->tune = (int8_t)clampi(sp->tune + d * (big ? 12 : 1), -24, 24); break;
    case P_FINE:  sp->fine = (int8_t)clampi(sp->fine + d * k, -50, 50); break;
    case P_ATT:   sp->attack = (uint8_t)clampi(sp->attack + d * k, 0, 127); break;
    case P_DEC:   sp->decay = (uint8_t)clampi(sp->decay + d * k, 0, 127); break;
    case P_SUS:   sp->sustain = (uint8_t)clampi(sp->sustain + d * k, 0, 127); break;
    case P_REL:   sp->release = (uint8_t)clampi(sp->release + d * k, 0, 127); break;
    case P_FLT:   sp->filter = (uint8_t)clampi(sp->filter + (d > 0 ? 1 : -1), 0, FT_COUNT - 1); break;
    case P_CUT:   sp->cutoff = (uint8_t)clampi(sp->cutoff + d * k, 0, 127); break;
    case P_RES:   sp->reso = (uint8_t)clampi(sp->reso + d * k, 0, 127); break;
    case P_ENVF:  sp->env_flt = (int8_t)clampi(sp->env_flt + d * k, -127, 127); break;
    case P_VEL:   sp->vel_sens = (uint8_t)clampi(sp->vel_sens + d * k, 0, 127); break;
    case P_CHOKE: sp->choke = (uint8_t)clampi(sp->choke + (d > 0 ? 1 : -1), 0, 8); break;
    case P_REV:   sp->reverse = d > 0; break;
    case P_START: {
        uint32_t end = ks->end ? ks->end : frames;
        ks->start = clamp_fr((int32_t)ks->start + d * unit, end > 1 ? end - 1 : 0);
        break;
    }
    case P_END: {                              /* 0 = sample end; going past the end gives 0 */
        int32_t v = (ks->end ? ks->end : frames) + d * unit;
        if (v >= (int32_t)frames) ks->end = 0;
        else ks->end = clamp_fr(v, frames) > ks->start ? (uint32_t)v : ks->start + 1;
        break;
    }
    case P_LSTART: {
        uint32_t st = ks->loop_start ? ks->loop_start
                    : (s && s->has_loop ? s->loop_start : ks->start);
        uint32_t le = ks->loop_end ? ks->loop_end : (ks->end ? ks->end : frames);
        ks->loop_start = clamp_fr((int32_t)st + d * unit, le > 2 ? le - 2 : 0);
        break;
    }
    case P_LEND: {
        uint32_t en = ks->end ? ks->end : frames;
        uint32_t le = ks->loop_end ? ks->loop_end : (s && s->has_loop ? s->loop_end : en);
        int32_t v = (int32_t)le + d * unit;
        if (v >= (int32_t)en) ks->loop_end = 0;
        else ks->loop_end = clamp_fr(v, en) > ks->loop_start + 2 ? (uint32_t)v : ks->loop_start + 2;
        break;
    }
    case P_STREAM:
        app_set_stream(i, d > 0);
        break;
    }
}

void sample_settings(void)
{
    static struct ui_list l;
    static int inited;
    struct panel_event e;
    uint32_t last = 0;
    int redraw = 1;
    if (!inited) { ui_list_init(&l, P_COUNT, 6); inited = 1; }
    for (;;) {
        int i = A.sel, d;
        struct kit_slot *ks = &A.kit.s[i];
        if (!ks->file[0]) return;            /* the pads chose an empty one */
        app_where = 2;
        {   /* rows for this sample's settings now; the same setting stays selected */
            int cur = nvis ? vis[l.sel < nvis ? l.sel : nvis - 1] : 0, k;
            make_rows(&ks->p);
            l.n = nvis;
            for (k = nvis - 1; k > 0 && vis[k] > cur; k--) ;
            l.sel = k;
            if (l.top > l.sel) l.top = l.sel;
            if (l.sel >= l.top + l.rows) l.top = l.sel - l.rows + 1;
            if (l.top > nvis - l.rows) l.top = nvis > l.rows ? nvis - l.rows : 0;
        }
        if ((redraw && uptime_ms() - last >= UI_DRAW_MS) || uptime_ms() - last > 150) {   /* faders: volume / pan */
            char t[TEXT_COLS + 1];
            uint32_t t0 = cpu_us();
            app_draws++;
            gfx_clear();
            snprintf(t, sizeof t, "%02d %s%s", i + 1, ks->smp ? ks->smp->name : "!missing",
                     edit_on ? " *EDIT" : "");
            ui_title(t);
            ui_list_draw(&l, 1, item, ks);
            gfx_softkeys("BACK", "-", "+", edit_on ? "*EDIT" : "EDIT");
            lcd_flush();
            led_set(LED_RECKEY, edit_on ? LED_ON : LED_OFF);
            app_draw_us += cpu_us() - t0;
            last = uptime_ms();
            redraw = 0;
        }
        app_idle();
        if (!sys_get_event(&e, redraw ? 5 : 20))
            continue;
        app_events++;
        redraw = 1;
        if (e.code == K_HOME || e.code == K_MENU || e.code == K_TRACK_EDIT) {
            if (e.type != EV_PRESS) continue;
            led_set(LED_RECKEY, LED_OFF);
            app_common_event(&e);           /* HOME, the system menu, the tracker */
            return;
        }
        if ((e.code >= K_REC1 && e.code <= K_REC8) || e.code == K_STOP) {
            app_common_event(&e);           /* pads play and select, STOP silences */
            continue;
        }
        if (e.code == K_REC && e.type != EV_JOG) {
            if (e.type == EV_PRESS) edit_on = !edit_on;
            continue;
        }
        if (ui_pressed(&e, K_F1)) {
            led_set(LED_RECKEY, LED_OFF);
            return;
        }
        if (ui_pressed(&e, K_PLAY)) { engine_trigger(i, 110, 0); continue; }
        if (ui_pressed_rep(&e, K_F2)) { change(i, vis[l.sel], -1, 0); continue; }
        if (ui_pressed_rep(&e, K_F3)) { change(i, vis[l.sel], 1, 0); continue; }
        if (ui_pressed(&e, K_F4)) { edit_on = !edit_on; continue; }
        if (edit_on) {
            if (e.type == EV_JOG) {         /* sample positions: a fast spin moves more */
                int v = e.value;
                if (vis[l.sel] >= P_START && vis[l.sel] <= P_LEND) v *= v < 0 ? -v : v;
                change(i, vis[l.sel], v, 0);
            }
            else if (ui_pressed_rep(&e, K_REW)) change(i, vis[l.sel], -1, 1);
            else if (ui_pressed_rep(&e, K_FFWD)) change(i, vis[l.sel], 1, 1);
            continue;
        }
        if ((d = ui_nav_delta(&e))) ui_list_move(&l, d);
    }
}
