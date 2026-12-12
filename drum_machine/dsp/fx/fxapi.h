/*
 * DSP effects: the common interface of an effect module (shared by the DSP
 * runtime, the modules and the main CPU, all big-endian m68k: one layout).
 *
 * A module is plain C linked at FX_SLOT (dsp/fx/mod.ld) and starts with a
 * struct fx_module.  The main CPU sends the binary image (FX_SLOT ..
 * image_end) to the runtime (dsp/fx/rt.c), which zeroes the bss up to
 * bss_end, calls init() and then process() for every frame at the
 * processing rate (44100 / div).  Parameter descriptions live in the
 * header, so the main CPU builds the FX menu from the image alone.
 *
 * Rules for module code: no libc (memset etc. from fxlib.h), no division
 * (the 5253's divide is not verified: shifts / FX_DIVD), no 64-bit
 * arithmetic (no libgcc), memory only from host->alloc.
 */
#ifndef FXAPI_H
#define FXAPI_H
#include <stdint.h>

#define FX_MAGIC      0x44465831UL        /* "DFX1" */
#define FX_API        5                   /* 2: list; 3: hflags, min_div, avail; 4: 20 params; 5: 32, insert, sync */
#define FX_SLOT       0x700400UL          /* module image + bss (DSP SRAM0) */
#define FX_SLOT_END   0x703C00UL          /* 14 KB (1.52; 8 until 1.50, 10 in 1.51) */
#define FX_NPARAM     32
#define FX_DIV_MAX    4                   /* rate = 44100 / div: 44.1k 22.05k 14.7k 11.025k */

/* parameter units (display) and flags */
enum { FXU_NONE, FXU_MS, FXU_PCT, FXU_LIST, FXU_HZ,
       FXU_ST,                            /* semitones, +-n */
       FXU_BITS,                          /* bits, max = off */
       FXU_DIV };                         /* sample-and-hold factor, 1 = off */
#define FXF_TIMECOMP  1                   /* ms: the main CPU subtracts the send/return latency */
#define FXF_SYNC      2                   /* list "off|1/1|..." (FX_SYNC_LIST): when not off the main
                                           * CPU sets the module's FXF_TIMECOMP parameter from the BPM */
#define FX_SYNC_LIST  "off|1/1|1/2|1/4.|1/4|1/4t|1/8.|1/8|1/8t|1/16.|1/16|1/16t|1/32"
/* quarter notes x 24 for each FX_SYNC_LIST value (index 0 = off):
 * ms = 2500 * q24 / BPM */
#define FX_SYNC_Q24   { 0, 96, 48, 36, 24, 16, 18, 12, 8, 9, 6, 4, 3 }

struct fx_param {                         /* 20 bytes */
    char     name[8];                     /* not 0-terminated when 8 long */
    int16_t  min, max, def;
    uint8_t  unit, flags;
    const char *list;                     /* FXU_LIST: "a|b|c" (value min = a), DSP address; 0 = none */
};

struct fx_host {
    uint32_t fs;                          /* processing rate, Hz */
    uint32_t div;                         /* 44100 / fs: 1..FX_DIV_MAX */
    void   *(*alloc)(uint32_t bytes);     /* zeroed, 4-aligned; 0 = no room (smaller pool first) */
    uint32_t (*avail)(void);              /* largest block alloc() can still give */
    uint32_t pool_a;                      /* bytes of the largest pool (contiguous) */
    uint32_t pool_b;                      /* bytes of the second pool */
};

struct fx_module {
    uint32_t magic, api;
    char     name[12];
    uint32_t image_end, bss_end;          /* DSP addresses */
    uint32_t nparams;
    uint32_t hflags;                      /* FXH_*: which send(s) it takes */
    uint32_t min_div;                     /* lowest rate divider it fits in (1 = any) */
    struct fx_param p[FX_NPARAM];
    int  (*init)(const struct fx_host *h);            /* 0 = ok; params at their defaults */
    void (*set_param)(uint32_t id, int32_t v);
    /* n frames, interleaved L R, 16-bit range in int32; out may be in */
    void (*process)(const int32_t *in, int32_t *out, uint32_t n);
};

/* what the send link carries for a module (fx_module.hflags):
 *   FXH_SEND_A   stereo send = each sample's "Rev send" (reverb)
 *   FXH_SEND_B   stereo send = each sample's "Dly send" (delay)
 *   both         dual: L = mono sum x Rev send, R = mono sum x Dly send */
#define FXH_SEND_A    1
#define FXH_SEND_B    2
#define FXH_INSERT    4                   /* the whole mix goes through it, the dry output is muted */

/* x / div for div 1..4, x < 2^16 * 3 (no divide instruction) */
#define FX_DIVD(x, d) ((d) == 1 ? (uint32_t)(x) : (d) == 2 ? (uint32_t)(x) >> 1 : (d) == 4 ? (uint32_t)(x) >> 2 \
                       : (uint32_t)(((uint32_t)(x) * 21846u) >> 16))

/* UART link main CPU -> runtime: A5 5A 46 cmd lenH lenL payload sumH sumL,
 * sum = 16-bit sum of cmd, lenH, lenL and the payload */
enum { FXC_LOAD = 1, FXC_PARAM, FXC_RATE, FXC_MODE };
enum { FXM_RUN, FXM_MUTE, FXM_THRU };     /* FXC_MODE: effect, silence, input straight back */

/* runtime -> main CPU, about once a second: 'D' 'S' 16 words (BE) sum8 */
#define FXS_WORDS 16
enum { FXS_VER, FXS_STATE, FXS_FRAMES, FXS_BUSY, FXS_TICKS, FXS_MAXBUSY, FXS_OVR, FXS_UND,
       FXS_INPK, FXS_OUTPK, FXS_CMDS, FXS_EXCFMT, FXS_EXCPC, FXS_NAME, FXS_POOL, FXS_STALL };

#endif
