/*
 * Effects on the DSP (kernel 1.44, dspfx.c): the runtime (dsp/fx/rt.c) is
 * sent at boot over dsp_own's loader, then effect modules (dsp/fx/reverb.c, delay.c,
 * fxapi.h) over the runtime's own protocol, while the audio runs.
 */
#ifndef DSPFX_H
#define DSPFX_H
#include <stdint.h>
#include <stddef.h>
#include "fxapi.h"

#define DSPFX_MAXMOD 12
struct dspfx_state {
    int up;                        /* runtime running (status or return seen) */
    int cur;                       /* built-in module loaded, -1 = none */
    int div;                       /* rate divider 1..FX_DIV_MAX */
    int ret;                       /* return level 0..127 */
    int32_t lat;                   /* wet latency, frames (-1 = unknown) */
    int16_t par[FX_NPARAM];        /* the loaded module's values as the user set them */
    int16_t mpar[DSPFX_MAXMOD][FX_NPARAM];   /* every module's values (kept when switching) */
    uint8_t mvalid[DSPFX_MAXMOD];  /* 0 = mpar[i] not set yet (the module's defaults) */
    uint32_t st[FXS_WORDS];        /* last status report */
    uint32_t st_n, rx_bytes, rx_bad;
    uint32_t load_ms, load_bytes;  /* last module load */
};
extern struct dspfx_state dspfx;

void dspfx_boot(void);                         /* audio_init: runtime + latency + reverb */
void dspfx_poll(void);                         /* audio task: the status bytes */
int  dspfx_count(void);                        /* modules: the built-in ones, then dspfx_add's */
int  dspfx_add(const uint8_t *b, const uint8_t *e);   /* an app's own module image: its index, -1 = no room */
const struct fx_module *dspfx_info(int i);     /* header of module i (0 = bad index) */
int  dspfx_load(int i);                        /* 0 = sent, with module i's last values */
void dspfx_param(int id, int v);               /* loaded module */
void dspfx_preset(int mod, int id, int v);     /* any module (sent if it is the loaded one) */
int  dspfx_get(int mod, int id);               /* value of module mod's parameter id */
void dspfx_presets_reset(void);                /* every module back to its defaults (new project) */
void dspfx_resend(void);                       /* all values of the loaded module again */
/* name of value v of a list parameter ("room"...), 0 = not a list */
const char *dspfx_value_name(int mod, int id, int v, char *buf, size_t n);
void dspfx_rate(int div);                      /* not below the loaded module's min_div */
void dspfx_mode(int m);                        /* FXM_* */
void dspfx_return(int level);                  /* 0..127 */
void dspfx_stats(char *b, size_t n);           /* one line for the CPU log */
void dspfx_set_bpm(int bpm);                   /* tempo for the synced delay times */
int  dspfx_synced(int mod, int id);            /* ms a FXF_TIMECOMP parameter gets from the tempo, 0 = not synced */
int  dspfx_send_mode(void);                    /* engine send bus for the loaded module: 1..3, 4 = insert */

#endif
