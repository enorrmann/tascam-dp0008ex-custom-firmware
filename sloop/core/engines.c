/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Engine table: order = PRESETS browsing order (and the engine numbers of the editor protocol). */
#include "dsp.c"
/* SLOOP 2.5: the big per-part state of GRAIN, FM6 and PHYS shares one arena per synth part (a part plays one
 * engine at a time: on a switch the old engine fades out, its voices end, then the new one starts, voice.c
 * engine_block). The first engine to ask for it after another one gets it cleared, as at power-on. */
static void *eng_arena_of(const track_t *t, uint32_t eng);
static inline int32_t voice_amp(int32_t s, const vmod_t *m, uint32_t i) { return mulq15(mulq15(s, amp_at(m, i)), VOICE_FS); }
static inline int32_t voice_amp_r(int32_t s, amp_ramp_t *r) { return mulq15(mulq15(s, amp_ramp_next(r)), VOICE_FS); }
static inline int32_t soft_knee(int32_t y, int32_t k)   /* linear up to k, then only the peaks saturate */
{
    int32_t a = y < 0 ? -y : y;
    if (a <= k)
        return y;
    a = k + (softclip((a - k) * 2) >> 1);
    return y < 0 ? -a : a;
}
/* (pitch_inc: felucca_tables.h, SLOOP 2.5: from the top octave) */
/* (after Clipper 1.2) UNISON's start-phase spread (voice.c unison_spread): r (Q32: a turn of the note at pitch p16,
 * 1/16 semitone) in turns of an oscillator d16 (1/16 semitone) above it, the share of the same time; per note */
static uint32_t uni_turns(uint32_t r, int32_t p16, int32_t d16)
{
    uint32_t b = pitch_inc((uint32_t)clamp(p16, 0, 2047));
    return b ? (uint32_t)(((uint64_t)r * pitch_inc((uint32_t)clamp(p16 + d16, 0, 2047))) / b) : r;
}

#include "eng_analog.c"
#include "eng_digital.c"
#include "eng_phase.c"
#include "eng_lofi.c"
#include "eng_sample.c"
#include "eng_formant.c"
#include "eng_trio.c"
#include "eng_drawbar.c"
#include "eng_grain.c"
#include "eng_fm6.c"            /* FM6: 6-operator FM, msfa ported (fm6_core.c, Apache-2.0); SLOOP 2.4 */
#include "eng_phys.c"           /* PHYS: physical models, from Felucca 1.0 (DaisySP, Rings: MIT); SLOOP 2.5 */
#include "eng_noise.c"          /* NOISE: from Felucca 1.0; SLOOP 2.5 */

typedef union {
    gr_part_t grain;
    drw_part_t drawbar;                  /* eng_drawbar.c: the part's wheels, percussion and rotary (sloop-lab) */
    fm6_part_t fm6;                      /* eng_fm6.c: six notes and the operator buses */
    uint32_t phys[PHYS_ARENA / 4u];      /* eng_phys.c: two SYMP slots or three small ones */
} eng_arena_t;
/* (DP-008EX: no data cache, a 16-bit SDRAM bus: each part's arena in SRAM, parts 1, 2 in SRAM1, part 3 in SRAM1's
 * high area; NOLOAD, zeroed when claimed) */
static eng_arena_t eng_arena0 SL_S1, eng_arena1 SL_S1, eng_arena2 SL_S1H;
static eng_arena_t *const eng_arena_p[NPART] = {&eng_arena0, &eng_arena1, &eng_arena2};
static uint8_t eng_arena_own[NPART];            /* the engine + 1 whose state is in it, 0 = none */
#ifdef ARENA_STATS
static uint32_t eng_arena_claims, eng_arena_bad;   /* host tests: claims, accesses by an engine the part does not play */
#endif
static void *eng_arena_of(const track_t *t, uint32_t eng)
{
    uint32_t p = (uint32_t)(t - trk);
    if (p >= NPART)
        return 0;
#ifdef ARENA_STATS
    if (t->engine != eng)
        eng_arena_bad++;
#endif
    if (eng_arena_own[p] != eng + 1u) {
        memset(eng_arena_p[p], 0, sizeof(eng_arena_t));   /* (its code area too: eng_code's header zeroed, empty) */
        eng_arena_own[p] = (uint8_t)(eng + 1u);
        phys_lay[p] = 0;                                /* (PHYS's slots: none, whatever it left) */
#ifdef ARENA_STATS
        eng_arena_claims++;
#endif
    }
    return eng_arena_p[p];
}

/* (DP-008EX) the engines' code in SRAM (PORTING.md rule 24). The code runs from SDRAM through the 8 KB I-cache; SRAM
 * is full. A part's arena holds its engine's state at its start, and most engines use little of it (ANALOG,
 * DIGITAL ... none, PHYS MODAL ~1.5 KB of 8.4): eng_code copies the engine's per-sample function into the rest, from
 * the arena's end down, and returns the copy to call. The functions are position independent (relative branches,
 * PC-relative switch tables; calls out go to absolute addresses, which stay valid): tools/ovl.py checks each one at
 * the build and gives its size (OVL_SZ: a weak symbol, 0 when unknown -> the SDRAM function). A new owner of the arena
 * (eng_arena_of's memset) empties it; so does PHYS's change of layout (eng_code_reset). The PC and the bench run the
 * functions where they are (no SRAM, no executable .bss): the arena is claimed all the same */
#if defined(__mcoldfire__) && !defined(SL_NO_OVL)
#define ENG_CODE_ON 1
#else
#define ENG_CODE_ON 0
#endif
#define OVL_DECL(fn) extern const char ovl_sz_##fn[] __attribute__((weak))
#define OVL_SZ(fn) ((uint32_t)(uintptr_t)ovl_sz_##fn)
#define ENG_CODE_N 4u
typedef struct {
    uint32_t n;                          /* copies */
    uint8_t *low;                        /* the lowest, 0 = none */
    const void *fn[ENG_CODE_N];          /* the function in SDRAM */
    void *at[ENG_CODE_N];                /* its copy */
} eng_code_hdr_t;
static eng_code_hdr_t *eng_code_hdr(uint32_t p)
{
    return (eng_code_hdr_t *)((uint8_t *)eng_arena_p[p] + sizeof(eng_arena_t) - sizeof(eng_code_hdr_t));
}
static void eng_code_reset(const track_t *t)
{
    uint32_t p = (uint32_t)(t - trk);
    if (p < NPART)
        memset(eng_code_hdr(p), 0, sizeof(eng_code_hdr_t));
}
/* fn of size bytes (OVL_SZ) for t's engine eng, whose state takes the arena's first used bytes: its copy in SRAM, or
 * fn when it does not fit (or is not known) */
static __attribute__((noinline)) const void *eng_code(const track_t *t, uint32_t eng, const void *fn, uint32_t size, uint32_t used)
{
    uint32_t p = (uint32_t)(t - trk), i;
    eng_code_hdr_t *h;
    uint8_t *a, *at;
    if (p >= NPART || !(a = (uint8_t *)eng_arena_of(t, eng)))
        return fn;
    if (used > sizeof(eng_arena_t) - sizeof(eng_code_hdr_t))
        return fn;                                      /* (the state reaches the header: PHYS SYMP, STRNG) */
    h = eng_code_hdr(p);
    for (i = 0; i < h->n && i < ENG_CODE_N; i++)
        if (h->fn[i] == fn)
            return h->at[i];
    if (!ENG_CODE_ON || !size || h->n >= ENG_CODE_N)
        return fn;
    at = (uint8_t *)((uintptr_t)((h->low ? h->low : (uint8_t *)h) - size) & ~(uintptr_t)3);
    if (at < a + used)
        return fn;
    memcpy(at, fn, size);
    h->fn[h->n] = fn, h->at[h->n] = at, h->low = at, h->n++;
    return at;
}
#define ENG_CODE(t, eng, fn, used) ((__typeof__(&fn))eng_code((t), (eng), (const void *)&fn, OVL_SZ(fn), (used)))
OVL_DECL(analog_render_f);
OVL_DECL(analog_lp_saw);
OVL_DECL(analog_lp_pulse);
OVL_DECL(analog_lp_tri);
OVL_DECL(analog_lp_sine);
OVL_DECL(analog_lp_pwm);
OVL_DECL(digital_render);
OVL_DECL(phase_render);
OVL_DECL(lofi_render);
OVL_DECL(sample_render);
OVL_DECL(formant_render);
OVL_DECL(trio_render);
OVL_DECL(drawbar_render);
OVL_DECL(noise_render);
OVL_DECL(px_modal_run);
typedef void (*eng_render_t)(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m);
/* the render voice.c calls for t this block: the engine's own, or its per-sample function's copy in SRAM */
static __attribute__((noinline)) eng_render_t eng_render_of(track_t *t, const engine_t *e)
{
    switch (t->engine) {
    case 0:                                             /* ANALOG: analog_render's choice, made here */
        if (t->p[P_FTYPE])
            return ENG_CODE(t, 0, analog_render_f, 0);
        switch ((uint32_t)t->p[P_E0]) {
        case 1: return ENG_CODE(t, 0, analog_lp_pulse, 0);
        case 2: return ENG_CODE(t, 0, analog_lp_tri, 0);
        case 3: return ENG_CODE(t, 0, analog_lp_sine, 0);
        case 4: return ENG_CODE(t, 0, analog_lp_pwm, 0);
        default: return ENG_CODE(t, 0, analog_lp_saw, 0);
        }
    case 1: return ENG_CODE(t, 1, digital_render, 0);
    case 2: return ENG_CODE(t, 2, phase_render, 0);
    case 3: return ENG_CODE(t, 3, lofi_render, 0);
    case 4: return ENG_CODE(t, 4, sample_render, 0);
    case 5: return ENG_CODE(t, 5, formant_render, 0);
    case 6: return ENG_CODE(t, 6, trio_render, 0);
    case 7: return ENG_CODE(t, 7, drawbar_render, sizeof(drw_part_t));
    case 11: return ENG_CODE(t, 11, noise_render, 0);
    default: return e->render;                          /* GRAIN (its grain loop: eng_grain.c GR_RUN), FM6 (in SRAM1
                                                         * already), PHYS (phys_render: its own, by MODEL) */
    }
}

/* fx.c units_split: rendering t this block would draw rng() (libc.c), so t stays on core 0, where the draws
 * keep their order: a sounding voice's slot is not on the part's MODEL (phys_render resets it with a draw).
 * When the arena or the layout is not PHYS's yet, every slot starts over (phys_slot_of): taken as a draw */
static int phys_render_draws(const track_t *t, int32_t model)   /* model: the MODEL this block renders with (fx.c) */
{
    uint32_t p = (uint32_t)(t - trk), md = (uint32_t)model % PM_COUNT, lay = phys_layout(md), i;
    uint32_t sz = phys_slot_size(lay);
    const uint8_t *a = (const uint8_t *)eng_arena_p[p % NPART];
    if (p >= NPART)
        return 0;
    if (eng_arena_own[p] != ENGI_PHYS + 1u || phys_lay[p] != lay + 1u)
        return 1;
    for (i = 0; i < phys_poly(t); i++)
        if (t->v[i].active && ((const phys_slot_t *)(a + i * sz))->model != md)
            return 1;
    return 0;
}
#if FELUCCA_SLICE
#include "eng_slice.c"
#endif

static const engine_t *const ENGINES[NENGINES] = {&ENG_ANALOG, &ENG_DIGITAL, &ENG_PHASE, &ENG_LOFI, &ENG_SAMPLE,
                                                    &ENG_FORMANT, &ENG_TRIO, &ENG_DRAWBAR,   /* 7: ENGI_DRAWBAR (eng_drawbar.c) */
                                                    &ENG_GRAIN,
                                                    &ENG_FM6,    /* 9 (ENGI_FM6): always; SLICE after it (core.h) */
                                                    &ENG_PHYS, &ENG_NOISE,
#if FELUCCA_SLICE
                                                    &ENG_SLICE,
#endif
};
_Static_assert(ENGI_FM6 == 9u, "ENGINES[ENGI_FM6] is FM6");
_Static_assert(ENGI_GRAIN == 8u && ENGI_PHYS == 10u && ENGI_NOISE == 11u && ENGI_SLICE == 12u, "ENGINES[] order");

/* every factory sound as loud as the others: a level trim per preset, 1/2 dB, measured on a phrase
 * that fits the sound (tools/level_presets.py writes preset_trim.h); a track keeps it in P_ED_FX */
#include "preset_trim.h"
static int16_t preset_trim(uint32_t e, uint32_t pi)
{
    return e < PT_ENGINES && pi < PT_MAX ? PRESET_TRIM[e][pi] : 0;
}
