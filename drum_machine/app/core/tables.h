/* Lookup tables (generated, see tables.c). */
#ifndef DM_TABLES_H
#define DM_TABLES_H
#include <stdint.h>
extern const uint16_t tab_pan_l[128], tab_pan_r[128];   /* constant power, side = 1.0, centre = 0.707 (Q15) */
extern const uint32_t tab_cents[100];                   /* 2^(c/1200), Q16 */
extern const uint32_t tab_semi[12];                     /* 2^(s/12), Q16 */
extern const uint16_t tab_time_ms[128];                 /* envelope time, 0 / 1 ms .. 10 s */
extern const uint16_t tab_vol[128];                     /* fader law, Q15, 127 = 0 dB */
#endif
