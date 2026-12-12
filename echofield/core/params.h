/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: the parameters' table, the factory presets and the
 * constrained RANDOM (FM-1 app/params.c, app/presets.c), in Q16. */
#ifndef PARAMS_H
#define PARAMS_H
#include <stdint.h>
#include "ef.h"

enum { PK_CONT, PK_INT, PK_ENUM, PK_BOOL };

typedef struct {
    const char *key;                      /* stable name (preset files) */
    const char *label;                    /* the screen: 10 characters at most */
    uint8_t kind;
    uint8_t rnd;                          /* RANDOM may change it */
    int32_t min, max, def, step;          /* Q16; step: one jog detent */
    const char *const *names;             /* PK_ENUM / PK_BOOL */
} pinfo_t;

extern const pinfo_t PI[P_COUNT];
extern const char *const MODE_NAME[MODE_COUNT];
extern const char *const MODE_BLURB[MODE_COUNT];
extern const char *const NOTE_NAME[12];
extern const char *const SCALE_NAME[12];
extern const char *const PUNCH_NAME[PUNCH_COUNT];
extern const int8_t SCALE_DEG[12][8];      /* degrees, [0] = count */

int32_t pclamp(int id, int32_t v);
int32_t pstep(int id, int32_t v, int d);  /* v moved d detents */
int32_t pfrom127(int id, int v);          /* a fader / knob 0..127 over the range */
void pformat(int id, int32_t v, char *out, int n);
void pdefaults(int32_t *v);

typedef struct {
    uint8_t id;
    int32_t v;
} pv_t;
typedef struct {
    const char *name, *sample;
    pv_t v[16];
} factory_t;
extern const factory_t FACTORY[];
extern const int NFACTORY;
void factory_values(int i, const int32_t *now, int32_t *v);   /* now: START / END kept (0: defaults); may be v */

/* RANDOM: only = bit per id it may touch (0: all the randomisable ones);
 * locked ones (bit per id) are left */
void randomize(int32_t *p, const uint8_t *only, const uint8_t *locks, uint32_t *seed);
void random_name(char *out, int n, uint32_t *seed);

#endif
