/* Panel controls as one numbered set with change detection (ctl.h). */
#include <stdio.h>
#include "kernel.h"
#include "ctl.h"

uint8_t ctl_value(int id)
{
    if (id < 0 || id >= CTL_N) return 0;
    if (id == CTL_MASTER) return panel_master();
    return panel_pot(id & 7, id < 8 ? POT_VOL : id < 16 ? POT_PAN : POT_REV);
}

/* (k2.1) seen: the panel's change count with the top bit set (a zeroed state never matches it), read before the
 * positions: a change during the look counts again at the next one */
#define CTL_GEN() (panel_fader_gen | 0x80000000UL)

void ctl_sync(struct ctl_state *s)
{
    int i;
    s->seen = CTL_GEN();
    for (i = 0; i < CTL_N; i++) s->last[i] = ctl_value(i);
}

uint32_t ctl_poll(struct ctl_state *s)
{
    uint32_t m = 0, g = CTL_GEN();
    int i;
    if (g == s->seen) return 0;           /* (k2.1) nothing moved: no 25 reads 50 times a second */
    s->seen = g;
    for (i = 0; i < CTL_N; i++) {
        uint8_t v = ctl_value(i);
        if (v != s->last[i]) {
            s->last[i] = v;
            m |= 1u << i;
        }
    }
    return m;
}

const char *ctl_name(int id, char *buf, int n)
{
    if (id == CTL_MASTER) snprintf(buf, n, "Master");
    else snprintf(buf, n, "%s %d", id < 8 ? "Fader" : id < 16 ? "Pan" : "Rev", (id & 7) + 1);
    return buf;
}
