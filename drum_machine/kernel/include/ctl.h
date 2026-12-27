/*
 * Panel controls service (kernel/src/ctl.c): the 25 continuous controls of
 * the mixer as one numbered set, with change detection, for applications
 * that map them to parameters.
 *
 *   CTL_FADER(t)  channel fader t (0..7)
 *   CTL_PAN(t)    PAN knob t
 *   CTL_REV(t)    REVERB knob t
 *   CTL_MASTER    MASTER fader
 *
 * Values 0..127 (the kernel already filters the ADC noise).  "Jump" mode:
 * a control reports a change only when it moves, so a parameter set by a
 * preset is not overwritten by a control nobody touched.

 */
#ifndef CTL_H
#define CTL_H

#include <stdint.h>

#define CTL_N         25
#define CTL_FADER(t)  (t)
#define CTL_PAN(t)    (8 + (t))
#define CTL_REV(t)    (16 + (t))
#define CTL_MASTER    24

struct ctl_state { uint8_t last[CTL_N]; uint32_t seen; };   /* seen: (k2.1) panel_fader_gen at the last look */

uint8_t  ctl_value(int id);                          /* current position */
void     ctl_sync(struct ctl_state *s);              /* take the current positions as seen */
uint32_t ctl_poll(struct ctl_state *s);              /* bit id = moved since the last call (nothing moved: one read) */
const char *ctl_name(int id, char *buf, int n);      /* "Fader 3", "Pan 1", "Rev 8", "Master" */

#endif
