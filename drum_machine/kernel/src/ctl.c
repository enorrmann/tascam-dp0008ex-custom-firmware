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

void ctl_sync(struct ctl_state *s)
{
    int i;
    for (i = 0; i < CTL_N; i++) s->last[i] = ctl_value(i);
}

uint32_t ctl_poll(struct ctl_state *s)
{
    uint32_t m = 0;
    int i;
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
