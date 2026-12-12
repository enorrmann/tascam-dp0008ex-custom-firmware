/* tracker: chords and phrases (see tracker.h, trk_phrase.h).  No libc.
 *
 * Phrases (PHR = style << 4 | variation), after the J-6 phrase list:
 *   1 Arp 8    arpeggio in 8ths (variations 7..12: 8th triplets)
 *   2 Arp 16   arpeggio in 16ths (7..12: 16th triplets)
 *              variation (1..6, 7..12 the same): up, up & down, down,
 *              down 2 octaves, up & down 2 octaves, up 2 octaves
 *   3 Beat     the chord again every 2 bars, bar, 1/2, 1/4, 1/8, 1/16
 *              (7..12: the triplet values)
 *   4 Rhythm   one-beat figures in 16ths (o___, _o__, ... _ooo)
 *   5 Rhy 16   two hits in four 16ths (oo__ ...), then 3-16th
 *              syncopations (o__, _o_, ...) that run across the beat
 *   6 Comp     simple comping: bass note + chord, one bar
 *   7 Comp Rh  rhythmic / syncopated comping
 *   8 Strum    strummed chords (down / up), simple
 *   9 Strum Rh strummed, rhythmic
 * Pattern slots (one per char): C chord, B bass (lowest note), U the
 * chord without the bass, D strum down (low -> high), P strum up, '-'
 * the previous hit goes on, '.' rest; upper case = accent (the event's
 * VEL), lower case = 3/4 of it.  Every phrase is locked to the beat grid
 * from the pattern start, so it grooves with the other tracks whatever
 * step the event is on. */
#include "trk_phrase.h"

static const char *const beat_pat[12] = {        /* style 4: one beat, 16ths */
    "C...", ".c..", "..c.", "...c", "C-c.", "C.c-", "C--c", ".c-c", "Ccc.", "Cc.c", "C.cc", ".ccc" };
static const char *const r16_pat[12] = {         /* style 5 */
    "Cc..", "C.c.", "C..c", ".cc.", ".c.c", "..cc", "C..", ".c.", "..c", "Cc.", "C.c", ".cc" };
static const char *const bar_pat[4][12] = {      /* styles 6..9: one bar of 16ths */
    {   /* 6 Comp */
        "B---C---B---C---", "C-------c-------", "B---u---u---u---", "C---.---c---.---",
        "B-----u-B-----u-", "C--c--c-C--c--c-", "B.u.B.u.B.u.B.u.", "C-----c---c-----",
        "B---U-u-B---U-u-", "C---c-c-C---c---", "B-u-.-u-B-u-.-u-", "C-------B---U---" },
    {   /* 7 Comp Rh */
        "C..c..c...c..c..", "C.c.C.c.C.c.C.c.", "B.u.b.u.B.u.b.u.", "C..C..C.C..C..C.",
        "B.uuB.uuB.uuB.uu", "C.cC.cC.C.cC.cC.", "Bu.uBu.uBu.uBu.u", "C.....c...C...c.",
        ".C..C..C.C..C..C", "B.Uu.uU.B.Uu.uU.", "C-.c-.c-C-.c-.c.", "B..u..u.B..U..u." },
    {   /* 8 Strum */
        "D---------------", "D-------D-------", "D---D---D---D---", "D---d-p-D---d-p-",
        "D-d-D-d-D-d-D-d-", "D---p---D---p---", "D-----p-D-----p-", "D-p-D-p-D-p-D-p-",
        "D---D-p-.-p-D-p-", "D-----D-----D---", "D-dp-pd-D-dp-pd-", "D---------p-D---" },
    {   /* 9 Strum Rh */
        "D-DpD-DpD-DpD-Dp", "D.pd.pd.D.pd.pD.", "D-p.p-D-D-p.p-D-", "D.dpD.dpD.dpD.dp",
        ".p.p.p.p.p.p.p.p", "D..D..D.D..D..D.", "DpdpDpdpDpdpDpdp", "D-.pD-.pD-.pD-.p",
        "D.pDp.pDD.pDp.pD", "D..p..D.D..p..D.", "Dp.pDp.pDp.pDp.p", "D-p-.pd-D-p-.pd-" },
};
/* style 3: 2 bars .. 1/16, then the triplet values */
static const uint16_t beat_rate[12] = { 384, 192, 96, 48, 24, 12, 256, 128, 64, 32, 16, 8 };

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }

int trk_phr_valid(uint8_t phr)
{
    int st = phr >> 4, v = phr & 15;
    return !phr || (st >= 1 && st <= TRK_PHR_STYLES && v >= 1 && v <= TRK_PHR_VARS);
}

uint8_t trk_phr_step(uint8_t phr, int d, int big)
{
    int k = trk_phr_valid(phr) && phr ? ((phr >> 4) - 1) * TRK_PHR_VARS + (phr & 15) : 0;   /* 0..108 */
    int n = TRK_PHR_STYLES * TRK_PHR_VARS;
    k += d * (big ? TRK_PHR_VARS : 1);
    if (k < 0) k = 0;
    if (k > n) k = n;
    return k ? (uint8_t)(((k - 1) / TRK_PHR_VARS + 1) << 4 | ((k - 1) % TRK_PHR_VARS + 1)) : 0;
}

int trk_phr_def(uint8_t phr, struct trk_phr_def *d)
{
    int st = phr >> 4, v = (phr & 15) - 1;
    if (!phr || !trk_phr_valid(phr)) return 0;
    d->kind = TRK_PK_PAT;
    d->mode = 0;
    d->rate = 0;
    d->pat = 0;
    d->plen = 0;
    d->slot = 12;
    switch (st) {
    case 1: case 2:
        d->kind = TRK_PK_ARP;
        d->mode = (uint8_t)(v % 6);
        d->rate = (uint16_t)(st == 1 ? (v < 6 ? 24 : 16) : (v < 6 ? 12 : 8));
        break;
    case 3:
        d->kind = TRK_PK_RATE;
        d->rate = beat_rate[v];
        break;
    case 4: d->pat = beat_pat[v]; break;
    case 5: d->pat = r16_pat[v]; break;
    default: d->pat = bar_pat[st - 6][v]; break;
    }
    if (d->pat) d->plen = (uint8_t)slen(d->pat);
    return 1;
}

uint32_t trk_phr_cycle(const struct trk_phr_def *d)
{
    return d->kind == TRK_PK_PAT ? (uint32_t)d->plen * d->slot : d->rate;
}

static int is_hit(char c) { return c != '-' && c != '.'; }

uint32_t trk_phr_next(const struct trk_phr_def *d, uint32_t pt, uint32_t *len, char *what)
{
    uint32_t cyc = trk_phr_cycle(d), base, i, k;
    if (d->kind != TRK_PK_PAT) {               /* a hit every rate */
        uint32_t at = (pt + d->rate - 1) / d->rate * d->rate;
        *len = d->rate;
        *what = d->kind == TRK_PK_ARP ? (at % TRK_PT_BEAT ? 'a' : 'A') : (at % TRK_PT_BEAT ? 'c' : 'C');
        return at;
    }
    base = pt / cyc * cyc;
    i = (pt - base + d->slot - 1) / d->slot;   /* first slot at or after pt */
    for (k = 0; k < 2u * d->plen; k++, i++) {  /* at most one cycle on */
        uint32_t s = i % d->plen, n = 1;
        if (!is_hit(d->pat[s])) continue;
        while (n < d->plen && d->pat[(s + n) % d->plen] == '-') n++;
        *len = n * d->slot;
        *what = d->pat[s];
        return base + i * d->slot;
    }
    *len = 0;                                   /* no hits (cannot happen) */
    *what = '.';
    return pt + cyc;
}

int trk_arp_note(const uint8_t *note, int n, int mode, uint32_t i)
{
    int two = mode == TRK_ARP_DN2 || mode == TRK_ARP_UPDN2 || mode == TRK_ARP_UP2;
    int m = two ? 2 * n : n, j;
    if (m < 1) return 0;
    switch (mode) {
    case TRK_ARP_DN1: case TRK_ARP_DN2: j = m - 1 - (int)(i % (uint32_t)m); break;
    case TRK_ARP_UPDN1: case TRK_ARP_UPDN2:
        if (m < 2) { j = 0; break; }
        j = (int)(i % (uint32_t)(2 * m - 2));
        if (j >= m) j = 2 * m - 2 - j;
        break;
    default: j = (int)(i % (uint32_t)m); break;
    }
    return j < n ? note[j] : note[j - n] + 12;
}

int trk_chord_notes(const struct trk_ev *e, uint8_t out[4])
{
    int n = 0, k, oct, key, v;
    if (!e->chord || e->chord > trk_nchords || e->note > TRK_NOTE_MAX) {
        out[0] = e->note;
        return 1;
    }
    key = e->note % 12;
    oct = e->note / 12 * 12 - TRK_NOTE_BASE;   /* C-4: as listed */
    for (k = 0; k < 4; k++) {
        int x = trk_chord_tab[e->chord - 1][key][k];
        if (x == 127) continue;
        v = TRK_NOTE_BASE + x + oct;
        while (v < 0) v += 12;
        while (v > TRK_NOTE_MAX) v -= 12;
        out[n++] = (uint8_t)v;
    }
    if (!n) { out[0] = e->note; n = 1; }
    return n;
}

/* ---------------------------------------------------------------- */
/* text */
struct sb { char *s; int n, max; };

static void put(struct sb *b, char c) { if (b->n < b->max) { b->s[b->n++] = c; b->s[b->n] = 0; } }
static void puts_(struct sb *b, const char *s) { while (*s) put(b, *s++); }
static void putd(struct sb *b, unsigned v)
{
    char t[6];
    int i = 0;
    do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v && i < 5);
    while (i) put(b, t[--i]);
}

void trk_phr_text(uint8_t phr, char *out, int max)
{
    static const char *const sn[TRK_PHR_STYLES] = {
        "Arp 8", "Arp 16", "Beat", "Rhythm", "Rhy 16", "Comp", "CmpR", "Strm", "StrR" };
    static const char *const arp[6] = { "Up", "Up&Dn", "Down", "Down 2oct", "Up&Dn 2oct", "Up 2oct" };
    static const char *const bt[6] = { "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/16" };
    struct sb b = { out, 0, max };
    struct trk_phr_def d;
    int v = (phr & 15) - 1;
    out[0] = 0;
    if (!trk_phr_def(phr, &d)) { puts_(&b, "Phrase off"); return; }
    puts_(&b, sn[(phr >> 4) - 1]);
    put(&b, ' ');
    if (d.kind == TRK_PK_ARP) { puts_(&b, arp[v % 6]); if (v >= 6) puts_(&b, " 3let"); }
    else if (d.kind == TRK_PK_RATE) { puts_(&b, bt[v % 6]); if (v >= 6) puts_(&b, " 3let"); }
    else puts_(&b, d.pat);
}

void trk_chord_text(const struct trk_ev *e, char *out, int max)
{
    static const char nm[] = "C-C#D-D#E-F-F#G-G#A-A#B-";
    struct sb b = { out, 0, max };
    char notes[16];
    struct sb nb = { notes, 0, 15 };
    uint8_t n[4];
    int k, c, room;
    const char *name;
    out[0] = notes[0] = 0;
    if (!e->chord || e->chord > trk_nchords) { puts_(&b, "Chord off"); return; }
    c = trk_chord_notes(e, n);
    for (k = 0; k < c; k++) {
        if (k) put(&nb, ' ');
        put(&nb, nm[2 * (n[k] % 12)]);
        if (nm[2 * (n[k] % 12) + 1] == '#') put(&nb, '#');
    }
    putd(&b, e->chord);
    put(&b, ' ');
    name = trk_chord_names[e->chord - 1];
    room = max - b.n - 1 - nb.n;               /* the notes always fit */
    for (k = 0; name[k] && k < room; k++) put(&b, name[k]);
    while (b.n < max - nb.n) put(&b, ' ');
    puts_(&b, notes);
}
