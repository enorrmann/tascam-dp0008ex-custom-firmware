/* Tracker pattern files (see patfile.h). */
#include <string.h>
#include "patfile.h"
#include "ini.h"
#include "dmio.h"

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int trkpat_save(const char *path, const struct trk_song *s)
{
    int st, t;
    char nm[4];
    dmfile *f = dmf_open(path, DMF_WRITE);
    if (!f) return -1;
    dmf_printf(f, "; drum machine pattern (TRACK EDIT)\r\n");
    dmf_printf(f, "[pattern]\r\nformat = dmtrk 1\r\nlength = %d\r\nbpm = %d\r\nspb = %d\r\nswing = %d\r\nmute =",
               s->length, s->bpm, s->spb, s->swing < TRK_SWING_MIN ? TRK_SWING_MIN : s->swing);
    for (t = 0; t < TRK_TRACKS; t++)
        if (s->mute & (1u << t)) dmf_printf(f, " %d", t + 1);
    dmf_printf(f, "\r\n\r\n[events]\r\n");
    dmf_printf(f, "; step track = note inst vel gate [chord phrase]  (hex; gate 06 = 1 step, 00 = until\r\n"
                  ";   the track's next event; chord = set 01..64, phrase = style 1-9 + variation 1-C;\r\n"
                  ";   a phrase runs until the track's next event, gate = each hit, 00 = to the next hit)\r\n");
    for (st = 0; st < s->length && st < TRK_MAX_STEPS; st++)
        for (t = 0; t < TRK_TRACKS; t++) {
            const struct trk_ev *e = &s->ev[st][t];
            if (e->note == TRK_NOTE_EMPTY) continue;
            trk_note_name(e->note, nm);
            if (e->chord || e->phr)
                dmf_printf(f, "%02d T%d = %s %02X %02X %02X %02X %02X\r\n", st, t + 1, nm, e->inst, e->vel,
                           e->gate, e->chord, e->phr);
            else
                dmf_printf(f, "%02d T%d = %s %02X %02X %02X\r\n", st, t + 1, nm, e->inst, e->vel, e->gate);
        }
    dmf_close(f);
    return 0;
}

/* "C-4", "D#4", also lower case and "Db4" */
static const char *parse_note(const char *v, int *note)
{
    static const signed char base[7] = { 9, 11, 0, 2, 4, 5, 7 };    /* A..G */
    int c, n;
    while (*v == ' ' || *v == '\t') v++;
    c = *v | 32;
    if (c < 'a' || c > 'g') return 0;
    n = base[c - 'a'];
    v++;
    if (*v == '#') { n++; v++; }
    else if (*v == 'b') { n--; v++; }
    else if (*v == '-') v++;
    if (*v < '0' || *v > '9') return 0;
    n += (*v - '0') * 12;
    v++;
    if (n < 0 || n > TRK_NOTE_MAX) return 0;
    *note = n;
    return v;
}

static const char *parse_hex(const char *v, int *out)
{
    int n = 0, any = 0;
    while (*v == ' ' || *v == '\t') v++;
    for (;; v++) {
        int c = *v, d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if ((c | 32) >= 'a' && (c | 32) <= 'f') d = (c | 32) - 'a' + 10;
        else break;
        n = n * 16 + d;
        any = 1;
        if (n > 0xffff) return 0;
    }
    if (!any) return 0;
    *out = n;
    return v;
}

static void pat_key(void *ctx, const char *sect, const char *key, const char *v)
{
    struct trk_song *s = (struct trk_song *)ctx;
    if (!strcmp(sect, "pattern")) {
        if (!strcmp(key, "length"))   s->length = (uint8_t)clampi(ini_int(v), 1, TRK_MAX_STEPS);
        else if (!strcmp(key, "bpm")) s->bpm = (uint16_t)clampi(ini_int(v), 20, 300);
        else if (!strcmp(key, "spb")) s->spb = (uint8_t)clampi(ini_int(v), 1, 8);
        else if (!strcmp(key, "swing")) s->swing = (uint8_t)clampi(ini_int(v), TRK_SWING_MIN, TRK_SWING_MAX);
        else if (!strcmp(key, "mute")) {
            int t;
            const char *q = v;
            s->mute = 0;
            while ((q = ini_next_int(q, &t)))
                if (t >= 1 && t <= TRK_TRACKS) s->mute |= (uint16_t)(1u << (t - 1));
        }
        return;
    }
    if (!strcmp(sect, "events")) {
        int st, t, note, inst, vel, gate, chord = 0, phr = 0;
        const char *q = ini_next_int(key, &st);
        if (!q) return;
        while (*q == ' ' || *q == '\t') q++;
        if ((*q | 32) != 't') return;
        if (!ini_next_int(q + 1, &t)) return;
        if (st < 0 || st >= TRK_MAX_STEPS || t < 1 || t > TRK_TRACKS) return;
        if (!(q = parse_note(v, &note))) return;
        if (!(q = parse_hex(q, &inst))) return;
        vel = 0x64;
        gate = TRK_TPS;
        if ((q = parse_hex(q, &vel)) &&        /* vel, gate, chord, phrase may be left out */
            (q = parse_hex(q, &gate)) && (q = parse_hex(q, &chord)))
            parse_hex(q, &phr);
        s->ev[st][t - 1].note = (uint8_t)note;
        s->ev[st][t - 1].inst = (uint8_t)clampi(inst, 0, 255);
        s->ev[st][t - 1].vel = (uint8_t)clampi(vel, 1, 0x7f);
        s->ev[st][t - 1].gate = (uint8_t)clampi(gate, 0, 0xff);
        s->ev[st][t - 1].chord = (uint8_t)clampi(chord, 0, trk_nchords);
        s->ev[st][t - 1].phr = trk_phr_valid((uint8_t)clampi(phr, 0, 0xff)) ? (uint8_t)phr : 0;
    }
}

int trkpat_load(const char *path, struct trk_song *s)
{
    trk_song_init(s);
    return ini_parse(path, pat_key, s);
}
