/* PADLOOP: what the UI keeps (a project's settings) and what its files share (app.c, proj.c, ptn.c, smpedit.c, efx.c).
 *
 * Files, in the folder of the build's rate (its samples are at it):
 *   SESSION.BIN  the unit's settings and the project that was open     NAMES.BIN     the projects' names
 *   FAVORITE.BIN the effects' FAVORITES (efx.c)                        EXPORT/       pads and patterns as WAV
 *   Pnn/PROJECT.BIN    a project (proj.c)       Pnn/S0001.WAV..  its samples
 */
#ifndef APP_H
#define APP_H
#include <stdint.h>
#include "pl.h"
#include "cfint.h"

/* each rate's build its own folder (projects, session, exports): the samples are at the build's rate */
#if PL_SR_HZ == 22050
#define DIR      "/PADLOOP22"
#else
#define DIR      "/PADLOOP"
#endif
#define NPROJ    100

enum { PM_SAMPLE, PM_PATTERN, PM_CHROM };          /* what the pads do: samples, PATTERN SELECT, CHROMATIC */
enum { RS_INPUT, RS_RESAMPLE };                     /* a take's source: REC / RESAMPLE */
enum { IN_LINE_LOW, IN_LINE_MID, IN_LINE_HIGH, IN_MIC_LOW, IN_MIC_HIGH, IN_MODE_N };

/* a project's settings (PROJECT.BIN; the engine's copy is pushed from here: app.c push_all).  New fields go at the
 * end: an older file is shorter and they keep sess_defaults' values (proj_load) */
typedef struct {
    uint8_t bank, sel, pat, padmode;
    uint8_t scale, root;
    int8_t octave, chrom_ofs;                       /* CHROMATIC: ... the key range moved, in steps of the scale */
    uint8_t chrom;                                  /* CHROMATIC: PL_CH_LEGATO / MONO / POLY */
    uint8_t rec_ch, in_mode, rec_secs;              /* the input: PL_IN_*, IN_*; "rec max" */
    uint8_t rec_len, rec_tsig;                      /* sampling LENGTH: 1..32 measures, REC_INF; TIME SIGN: 1..7 (/4) */
    uint8_t rec_src;                                /* ROUTING: 0 Mix, 1 ExtIn */
    int8_t in_pan;                                  /* the input's PAN */
    uint8_t lp_bars, lp_gate, lp_src, lp_dub, lp_rec, lp_fb, lp_secs;
    uint8_t lp_bus;                                 /* the looper's BUS: 1 = LOOPER (the input dry), 0 = ext_bus */
    uint8_t qz;
    int8_t shuffle;                                 /* SHFL RATE -50..50 */
    uint8_t qstr;                                   /* RECORD SETTING STRENGTH 0..100 %, + 1 (0: 100) */
    uint8_t rec_tr;                                 /* REC MODE: 1 TR-REC */
    uint8_t mot_off;                                /* EFX MOTION PLAY off */
    uint8_t fxbus, route_b;
    uint8_t send, ret, ext_on, ext_bus, ext_lvl, max_voices, roll_div;
    uint8_t tempo_sel;                              /* TEMPO SEL: 0 PROJECT (bpm10), 1 BANK (bank_bpm10) */
    uint16_t bpm10;
    uint16_t lp_rate;                               /* the looper's PLAY-RATE x 10 % */
    uint16_t bank_bpm10[PL_BANKS];                  /* the banks' tempo */
    uint16_t protect;                               /* BANK PROTECT: bit b, bank b's pads and patterns */
    uint8_t plink[PL_BANKS][4];                     /* PAD LINK GROUPS A-J: up to 4 pads each (pad + 1, 0 = none) */
    uint8_t bank_vol[PL_BANKS];                     /* BANK VOLUME 0..127 */
    uint8_t chain[16][16];                          /* PATTERN CHAIN 1-16: patterns + 1, 0 ends */
    uint8_t chain_rep[16];                          /* REPEAT: 0 Off, 1 All, 2 Current */
    /* the SP's effects (MFX_* of core/mfx.h) */
    uint8_t fx_ver;                                 /* 1: these are set (0: a project of before, the defaults) */
    uint8_t et[3], eo[3];                           /* [0] INPUT FX, [1] BUS 1, [2] BUS 2: the effect, on */
    uint8_t dfx5[5], mfx2[2];                       /* DIRECT FX 1-5; MFX's effect, per bus */
    uint8_t fav;                                    /* FAVORITE: 0 Bypass, 1..16 (FAVORITE.BIN: BUS 3 and 4) */
    uint8_t dry_b3, mute_one;                       /* DRY Routing BUS3; Mute Bus: only BUS FX's bus */
    uint8_t sc_src, sc_tgt, sc_thr, sc_ratio, sc_rel, sc_gain;   /* SIDE CHAIN (pl_ctl_t's numbers; dB x 10) */
    int16_t fxm[3][MFX_N][3];                       /* each effect's CTRL 1-3 (BUS 1 / 2: as last saved) */
    int16_t fxs[MFX_N][3];                          /* its sub-parameters, one set for the three */
} sess_t;
#define REC_INF 33

/* a b / c with the product whole (no 64-bit C arithmetic on this chip: PORTING.md); over 32 bits: the top */
static inline uint32_t muldiv(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h, l;
    cf_umul64(a, b, &h, &l);
    return h >= c ? 0xffffffffu : cf_udiv64(h, l, c, 0);
}
#define PER_MIN10 (600u * PL_SR)                    /* frames a minute x 10: frames = beats PER_MIN10 / bpm10 */

/* proj.c: the samples (files of the project's folder, in memory whole or streamed), the pads, the project */
const char *app_dir(void);                         /* DIR */
int  smp_new_name(int proj, char *name, int n);    /* a free S0001.WAV name in the folder */
pl_smp_t *smp_load(int proj, const char *file, const char **err);   /* one of ours ("convert": import it first) */
void smp_unused(pl_smp_t *s);                      /* loaded, no pad took it: let go */
int  smp_streamed(const pl_smp_t *s);
void pad_set(int i, pl_smp_t *s);                  /* pad i plays s (the region all of it); 0 = empty */
void pad_clear(int i);
void pad_copy(int i, const pl_pad_t *src);         /* its parameters and sample (a head of its own) */
void pads_replace(pl_smp_t *s, pl_smp_t *n);       /* every pad on s plays n (regions kept inside it) */
void pads_swap(int i, int j);
void pad_region(int i, uint32_t a, uint32_t b, uint32_t l);   /* a chop's region (its head made again) */
int  pads_poll(int heads);                         /* UI loop: old heads freed; heads: one for a moved region; 1 = more */
void pad_defaults(pl_pad_t *p);
void proj_clear(void);                             /* every pad and pattern empty */
int  proj_save(int n, const sess_t *S);            /* PROJECT.BIN, then the folder's unused S*.WAV removed; 0 ok */
/* 0 ok, 1 none; not read (nothing changed): -2 a read error, -3 too short / no memory, -4 another build's; read:
 * -5 a pad's sample not loaded (pad_lost), -6 no memory for a pattern's events.  S holds the defaults first */
int  proj_load(int n, sess_t *S, void (*progress)(uint32_t, uint32_t));
const char *pad_lost(int i);                       /* the sample file pad i has on the card but not loaded; 0 none */
int  proj_load_wavs(int n, void (*progress)(uint32_t, uint32_t));   /* no PROJECT.BIN: Pnn/A1.WAV.. as pads */
int  proj_copy_files(int to, void (*progress)(uint32_t, uint32_t)); /* save as: the samples into folder `to` */
void proj_wipe(int n);                             /* its PROJECT.BIN and S*.WAV removed (after proj_clear) */
uint32_t proj_mem(uint32_t *streamed, uint32_t *rings);   /* bytes of whole samples; streamed ones, rings' bytes */
void proj_path(char *b, int n, int proj, const char *file);
/* into another project's file (made, empty, if there is none: its settings def's): pad `to` with file (in its folder)
 * and p's parameters; pattern `to`.  0 ok, -9 its bank is protected, else an error (the file as it was) */
int  proj_put_pad(int n, int to, const pl_pad_t *p, const char *file, const sess_t *def);
int  proj_put_pat(int n, int to, const pl_pat_t *p, const sess_t *def);

void prefetch_init(void);                 /* (prefetch.c) after pl_init, before audio_start (CHECK=1: tested first) */
#endif
