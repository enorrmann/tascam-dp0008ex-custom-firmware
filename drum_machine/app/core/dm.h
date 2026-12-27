/*
 * Drum machine core: shared types.
 *
 * Everything in app/core is portable C (no kernel, no FatFs): it builds for
 * the DP-008EX and for the PC (host/), where the engine and the files
 * are tested by rendering WAV files.
 */
#ifndef DM_H
#define DM_H

#include <stdint.h>
#include <stddef.h>

/* hot render path: on-chip SRAM on the device (kernel.ld .sram), nothing on the PC */
#if defined(__mcoldfire__)
#ifndef KSEC                          /* (k2.1) a section per object: --gc-sections drops the unused (board.h) */
#define KSEC_S2(x) #x
#define KSEC_S(x)  KSEC_S2(x)
#define KSEC(s)    s ".c" KSEC_S(__COUNTER__)
#endif
#define DM_FAST_CODE __attribute__((section(".sram.text")))
#define DM_FAST1_CODE __attribute__((section(".sram1.text")))   /* SRAM1's top 12 KB, copied at boot (kernel.ld .sram1x) */
#define DM_FAST_DATA __attribute__((section(KSEC(".sram.data")), aligned(4)))
#define DM_SRAM1_BSS __attribute__((section(KSEC(".sram1.bss")), aligned(4)))   /* on-chip, not cleared */
#define DM_SRAM1HI_BSS __attribute__((section(KSEC(".sram1hi.bss")), aligned(4)))   /* on-chip, not cleared, no DMA */
#define DM_INLINE    static inline __attribute__((always_inline))
#else
#define DM_FAST_CODE
#define DM_FAST1_CODE
#define DM_FAST_DATA
#define DM_SRAM1_BSS
#define DM_SRAM1HI_BSS
#define DM_INLINE    static inline
#endif

#define DM_TRACKS       8           /* tracker tracks, pads, faders */
#define DM_PADS         8           /* pads REC1..8: a bank = 8 samples of the kit */
#define DM_KIT_CAP      128         /* most samples a kit can hold */
#define DM_KIT_DEF      64          /* kit size unless the kit file says otherwise */
#define DM_PATH_MAX     256         /* FAT long names: deep sample folders */
#define DM_NAME_MAX     24
#define DM_MAX_VOICES   24          /* voice pool (polyphony + fading voices) */
#define DM_DEF_POLY     16          /* default polyphony limit */
#define DM_MAX_POLY     (DM_MAX_VOICES - 4)   /* the rest fade out stolen voices */

/* ---------------------------------------------------------------- */
/* sample in memory (int16, mono or interleaved stereo, native rate) */
struct sample {
    char     path[DM_PATH_MAX];     /* absolute file path (the cache key) */
    char     name[DM_NAME_MAX];     /* display name: file name, no extension */
    int16_t *data;
    uint32_t frames;                /* frames in the file */
    uint32_t loaded;                /* frames in memory (== frames unless streamed) */
    uint32_t rate;
    uint8_t  channels;              /* 1 or 2 (more are reduced to the first two) */
    uint8_t  src_bits;              /* 8, 16, 24, 32 */
    uint8_t  src_float;             /* 1 = IEEE float */
    uint8_t  has_loop;              /* WAV smpl chunk */
    uint32_t loop_start, loop_end;  /* frames, from the smpl chunk */
    uint32_t wt_frame;              /* wavetable frame size from the clm chunk, 0 = none */
    uint32_t data_off;              /* file offset of the sample data (streaming) */
    uint16_t src_channels;          /* channels in the file */
    uint16_t src_block;             /* bytes per frame in the file */
    struct dmfile *sf;              /* open while only the head is in memory: the
                                     * stream task reads the rest from it */
    uint32_t head_end;              /* streamed: file offset where the head ends (a
                                     * multiple of SS_RB: the first read is all new) */
    uint8_t  hcarry[8], hcarry_n;   /* bytes of the frame cut by head_end */
    int      refs;                  /* kit slots using it */
    int      ram_refs;              /* of those, slots that want it whole in RAM */
};

/* ---------------------------------------------------------------- */
/* kit: ONE flat list of samples 1..size, each with its own sound settings.
 * Banks only group them for the pads: bank b (0-based) = samples b*8+1..b*8+8. */
/* PM_WAVE: wavetable oscillator (sample whole in RAM): the play region is cut
 * into frames of wt_size samples, one frame loops as a single cycle (tune 0 =
 * C-4), the envelope picks the frame (no crossfade between frames: swept
 * tables); held like gate */
/* PM_GRAIN: granular (sample whole in RAM, like the P-6 granular pad): grains
 * of g_size cut around a play head that moves at g_speed, density g_dens,
 * window g_shape, random spread / direction / timing; held like gate */
enum { PM_ONESHOT, PM_GATE, PM_LOOP, PM_WAVE, PM_GRAIN, PM_COUNT };
#define PM_RAM_ONLY(m) ((m) == PM_WAVE || (m) == PM_GRAIN)   /* whole sample in RAM */
/* envelope modes (amp and pitch): ADSR; ADR = goes on to the release when
 * the decay reaches the sustain level, held or not; cyclic = A D A D ...
 * while held (the decay turns back to the attack at the sustain level) */
enum { EM_ADSR, EM_ADR, EM_CYCLIC, EM_COUNT };
/* filters: clean SVF (lpf bpf hpf peak) and analog-style ones, saturating:
 * ladder (24 dB, bass drops with reso), acid (18 dB, driven, squelchy),
 * warm (24 dB, bass kept), scream (12 dB SVF, saturated resonance) */
enum { FT_OFF, FT_LPF, FT_BPF, FT_HPF, FT_PEAK, FT_LADDER, FT_ACID, FT_WARM, FT_SCREAM, FT_COUNT };
#define FT_IS_LADDER(t) ((t) >= FT_LADDER && (t) <= FT_WARM)
enum { AP_OFF, AP_ALT, AP_SWING, AP_RND, AP_COUNT };   /* auto pan per note (per grain) */
#define CHOP_MAX 64
#define WT_SIZES 7                  /* wt_size: 0 = file (clm chunk, else 2048), k = 128 << (k - 1) */

struct sound_params {
    uint8_t vol;                    /* 0..127 */
    uint8_t pan;                    /* 0..127, 64 = centre */
    int8_t  tune;                   /* semitones -24..+24 */
    int8_t  fine;                   /* cents -50..+50 */
    uint8_t attack, decay;          /* 0..127 (tab_time_ms) */
    uint8_t sustain;                /* level 0..127 */
    uint8_t release;                /* 0..127 */
    uint8_t vel_sens;               /* 0 = ignore velocity .. 127 = full */
    uint8_t choke;                  /* 0 = none, 1..8 = group */
    uint8_t mode;                   /* PM_* */
    uint8_t reverse;
    /* wavetable (PM_WAVE) */
    uint8_t wt_size;                /* 0..WT_SIZES-1, see WT_SIZES */
    uint8_t wt_pos;                 /* 0..127: frame at envelope 0 (first..last) */
    int8_t  env_pos;                /* -127..127: envelope to position, 127 = full table */
    uint8_t wt_xfade;               /* 1 = real-time crossfade between neighbour frames (2x CPU) */
    uint8_t wt_frames;              /* in-between frames precalculated: 0 off, 1/2/3 = 64/128/256 frames */
    uint8_t wt_mip;                 /* 1 = band-limited copy per octave (no aliasing) */
    /* filter */
    uint8_t filter;                 /* 0 = off, 1 = resonant low-pass */
    uint8_t cutoff;                 /* 0..127 = 20 Hz .. 18 kHz */
    uint8_t reso;                   /* 0..127 */
    int8_t  env_flt;                /* -127..127: envelope to cutoff, 127 = +127 steps (~10 octaves) */
    uint8_t flt_key;                /* 0..127: cutoff follows the note (127 = 1:1) */
    uint8_t flt_vel;                /* 0..127: velocity moves the cutoff (+-flt_vel steps around vel 64) */
    uint8_t env_mode;               /* EM_*: amplitude envelope (also drives WT pos) */
    int8_t  amp_env;                /* Env>Amp -127..127: envelope to level; 127 = as is,
                                     * 0 = full level (the envelope only moves WT pos),
                                     * < 0 inverted (level rises as it falls) */
    /* filter envelope: its own ADSR + mode, moves the cutoff x env_flt */
    uint8_t f_mode;                 /* EM_* */
    uint8_t f_attack, f_decay;      /* 0..127 (tab_time_ms) */
    uint8_t f_sustain, f_release;   /* level 0..127, time 0..127 */
    /* pitch envelope (own ADSR; the sustain level is the note's own pitch) */
    uint8_t pe_mode;                /* EM_* */
    uint8_t pe_attack, pe_decay;    /* 0..127 (tab_time_ms) */
    uint8_t pe_sustain;             /* 0..127 */
    uint8_t pe_release;             /* 0..127 */
    int8_t  pe_depth;               /* -48..48 semitones at the envelope peak, 0 = off */
    uint8_t pe_vel;                 /* 0..127: velocity scales the depth */
    /* per note (per grain in grain mode) randomness, P-6 style */
    uint8_t detune;                 /* 0..100 cents, random +- */
    uint8_t auto_pan;               /* AP_* */
    uint8_t lvl_jit;                /* 0..100: random level drop, % */
    uint8_t chop;                   /* 0 = off, 2..64 equal slices, the note picks one (C-4 = 1st) */
    /* granular (PM_GRAIN) */
    uint8_t g_pos;                  /* 0..127: head position in the play region */
    int8_t  g_speed;                /* -80..80: head speed x0.05 (+-4.00), 0 = frozen */
    uint8_t g_spread;               /* 0..100: random start after (speed < 0: before) the head, % of the region */
    uint8_t g_dens;                 /* 1..16: grains overlapping x0.5 (0.5..8.0) */
    uint8_t g_shape;                /* 0 = flat, 1..100: window peak position (1 fade out, 50 triangle, 100 fade in) */
    uint8_t g_size;                 /* 0..127: grain length 2 ms .. 2 s (exponential) */
    uint8_t g_rev;                  /* 0..100: % of grains played backwards */
    uint8_t g_jit;                  /* 0..100: random grain timing, % of the interval */
    uint8_t g_keyf;                 /* 0..127: 127 = grain length in samples fixed (shorter on high notes), 0 = fixed time */
    uint8_t g_hot;                  /* 0 = cold (grains build up), 1 = hot (full density at once) */
    /* freeze: the slot plays a copy rendered with these settings (cheap
     * voice); off = the sample and settings as always (nothing is lost) */
    uint8_t freeze;                 /* 0 / 1 */
    uint8_t fz_len;                 /* held modes: seconds rendered x0.5 (1..FZ_LEN_MAX) */
    uint8_t send;                   /* 0..127: reverb send ("Rev send", REVERB knob), post vol / pan */
    uint8_t send2;                  /* 0..127: delay send ("Dly send"), post vol / pan */
    /* keep last: fz_key hashes the fields before it */
    uint8_t rev_knob;               /* RK_*: what the REVERB knob moves (ASSIGN key) */
    /* unison: each note plays `unison` voices spread over +-uni_detune
     * cents and across the stereo field (supersaw): oscillators summed
     * inside one voice before its filter / envelopes (grain mode: voices,
     * counted in the polyphony).  Baked into the freeze / resample copy (one voice then);
     * after rev_knob so that fz_key adds them only when on (old keys hold) */
    uint8_t unison;                 /* 0 = off (one voice), 2..UNI_MAX voices */
    uint8_t uni_detune;             /* 0..100: cents of the outer voices, +- */
};
#define UNI_MAX 10
enum { RK_REV, RK_DLY, RK_BOTH, RK_CUT, RK_COUNT };   /* send, send2, both sends, filter cutoff */
#define FZ_LEN_MAX 32               /* 16 s */
#define FZ_LEN_DEF 4                /* 2 s */
struct wtable;                      /* wavetable.h */

struct kit_slot {
    char     file[DM_PATH_MAX];     /* "" = empty; relative to the project folder ("SAMPLES/x.wav") */
    struct sample *smp;             /* resolved at load time (NULL = missing) */
    uint32_t start, end;            /* play region in frames, end 0 = sample end */
    uint32_t loop_start, loop_end;  /* loop region, loop_end 0 = play region */
    uint8_t  stream;                /* 1 = only the head in RAM, the rest streamed
                                     * from the card, 0 = whole in RAM; set from the
                                     * size when the sample is assigned (2 = not set
                                     * yet), then the user's choice */
    struct sound_params p;
    struct wtable *wt;              /* wave mode with precalculated frames / mipmaps:
                                     * built by the app (UI task), NULL = none */
    struct sample *fz;              /* freeze on: the rendered copy (freeze.c), built
                                     * by the app (UI task), NULL = none (yet) */
};

struct kit {
    char    name[DM_NAME_MAX];
    uint8_t size;                   /* samples in use: 8..DM_KIT_CAP, multiple of 8 */
    struct kit_slot s[DM_KIT_CAP];  /* s[0] = sample 1 */
};

/* ---------------------------------------------------------------- */
/* a note for the engine, with its frame offset inside the render block */
struct dm_event {
    uint8_t  inst, vel;             /* inst = kit sample 0..size-1, vel 1..127 */
    int8_t   pitch;                 /* semitones */
    uint32_t gate;                  /* frames until note-off, 0 = none */
    uint8_t  chan;                  /* mono channel 1..: a new note cuts the
                                     * previous one of the same channel; 0 = none */
    uint8_t  nocut;                 /* 1 = joins the channel's notes (chord, strum) */
};
typedef void (*dm_emit_fn)(void *ctx, uint32_t offset, const struct dm_event *ev);

/* helpers (core/util.c) */
void kit_defaults(struct kit *k, const char *name);
void sound_defaults(struct sound_params *p);
void dm_strlcpy(char *d, const char *s, size_t n);
void dm_basename_noext(char *d, const char *path, size_t n);

#endif
