/* Drum machine core: defaults and small helpers. */
#include <string.h>
#include "dm.h"

void dm_strlcpy(char *d, const char *s, size_t n)
{
    size_t i;
    if (!n) return;
    for (i = 0; i + 1 < n && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}

void dm_basename_noext(char *d, const char *path, size_t n)
{
    const char *b = strrchr(path, '/'), *dot;
    size_t len;
    b = b ? b + 1 : path;
    dot = strrchr(b, '.');
    len = dot ? (size_t)(dot - b) : strlen(b);
    if (len >= n) len = n - 1;
    memcpy(d, b, len);
    d[len] = 0;
}

void sound_defaults(struct sound_params *p)
{
    memset(p, 0, sizeof *p);
    p->vol = 100;
    p->pan = 64;
    p->attack = 0;         /* envelope off in effect: full level at once, */
    p->decay = 0;          /* stays there while held (sustain 127), */
    p->sustain = 127;      /* note-off ends it at once */
    p->release = 0;
    p->f_sustain = 127;    /* filter envelope: the same (attack 0, decay 0, release 0) */
    p->vel_sens = 100;
    p->mode = PM_ONESHOT;
    p->amp_env = 127;
    p->cutoff = 127;
    p->pe_decay = 60;
    p->pe_release = 40;
    p->g_speed = 20;                   /* x1.00 */
    p->g_dens = 4;                     /* 2.0 */
    p->g_shape = 50;
    p->g_size = 70;                    /* ~90 ms */
    p->fz_len = FZ_LEN_DEF;
    p->uni_detune = 20;                /* unison off; detune ready for when it is on */
}

void kit_defaults(struct kit *k, const char *name)
{
    int i;
    memset(k, 0, sizeof *k);
    dm_strlcpy(k->name, name, sizeof k->name);
    k->size = DM_KIT_DEF;
    for (i = 0; i < DM_KIT_CAP; i++) {
        sound_defaults(&k->s[i].p);
        k->s[i].stream = 2;               /* not set: decided by the size when loaded */
    }
}
