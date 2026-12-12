/* tracker: song, editor and view (see tracker.h).  No libc. */
#include "tracker.h"

/* ---------------------------------------------------------------- */
/* song */
void trk_song_init(struct trk_song *s)
{
    int i, t;
    for (i = 0; i < TRK_MAX_STEPS; i++)
        for (t = 0; t < TRK_TRACKS; t++) {
            s->ev[i][t].note = TRK_NOTE_EMPTY;
            s->ev[i][t].inst = 0;
            s->ev[i][t].vel = 0x64;
            s->ev[i][t].gate = TRK_TPS;
            s->ev[i][t].chord = 0;
            s->ev[i][t].phr = 0;
        }
    s->length = TRK_MAX_STEPS < 16 ? TRK_MAX_STEPS : 16;
    s->bpm = 120;
    s->spb = 4;
    s->mute = 0;
    s->swing = TRK_SWING_MIN;
}

/* song tools */
static void ev_copy(struct trk_ev *d, const struct trk_ev *e)
{
    d->note = e->note; d->inst = e->inst; d->vel = e->vel; d->gate = e->gate;
    d->chord = e->chord; d->phr = e->phr;
}

static void ev_clear(struct trk_ev *d)
{
    d->note = TRK_NOTE_EMPTY;
}

static int slen_of(const struct trk_song *s) { return s->length < 1 ? 1 : s->length; }

void trk_song_insert_step(struct trk_song *s, int step, int track)
{
    int t, i, last;
    if (step < 0 || step >= TRK_MAX_STEPS) return;
    if (track == TRK_ALL && s->length < TRK_MAX_STEPS) s->length++;
    last = track == TRK_ALL ? TRK_MAX_STEPS - 1 : slen_of(s) - 1;
    for (t = 0; t < TRK_TRACKS; t++) {
        if (track != TRK_ALL && t != track) continue;
        for (i = last; i > step; i--) ev_copy(&s->ev[i][t], &s->ev[i - 1][t]);
        ev_clear(&s->ev[step][t]);
    }
}

void trk_song_delete_step(struct trk_song *s, int step, int track)
{
    int t, i, last = track == TRK_ALL ? TRK_MAX_STEPS - 1 : slen_of(s) - 1;
    if (step < 0 || step >= TRK_MAX_STEPS) return;
    for (t = 0; t < TRK_TRACKS; t++) {
        if (track != TRK_ALL && t != track) continue;
        for (i = step; i < last; i++) ev_copy(&s->ev[i][t], &s->ev[i + 1][t]);
        ev_clear(&s->ev[last][t]);
    }
    if (track == TRK_ALL && s->length > 1 && step < s->length) s->length--;
}

int trk_song_double(struct trk_song *s)
{
    int n = slen_of(s), i, t;
    if (2 * n > TRK_MAX_STEPS) return 0;
    for (i = 0; i < n; i++)
        for (t = 0; t < TRK_TRACKS; t++) ev_copy(&s->ev[n + i][t], &s->ev[i][t]);
    s->length = (uint8_t)(2 * n);
    return 1;
}

void trk_song_clear(struct trk_song *s, int track)
{
    int i, t;
    for (i = 0; i < TRK_MAX_STEPS; i++)
        for (t = 0; t < TRK_TRACKS; t++)
            if (track == TRK_ALL || t == track) ev_clear(&s->ev[i][t]);
}

void trk_note_name(uint8_t note, char out[4])
{
    static const char nm[] = "C-C#D-D#E-F-F#G-G#A-A#B-";
    if (note > TRK_NOTE_MAX) { out[0] = out[1] = out[2] = '-'; }
    else {
        int k = note % 12;
        out[0] = nm[2 * k];
        out[1] = nm[2 * k + 1];
        out[2] = (char)('0' + note / 12);
    }
    out[3] = 0;
}

/* ---------------------------------------------------------------- */
/* editor: the lines of the list.  A step shows one line per visible event
 * (ascending track), or one empty line (trk -1) when it has none. */
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int song_len(const struct trk_editor *ed)
{
    int n = ed->song->length;
    return n < 1 ? 1 : n;
}

static int has(const struct trk_editor *ed, int step, int t)
{
    return ed->song->ev[step][t].note <= TRK_NOTE_MAX;
}

static int vis(const struct trk_editor *ed, int step, int t)
{
    return (ed->filter == TRK_ALL || ed->filter == t) && has(ed, step, t);
}

/* next / previous visible track of the step after / before t; -2 = none */
static int next_in(const struct trk_editor *ed, int step, int t)
{
    for (t = t + 1; t < TRK_TRACKS; t++) if (vis(ed, step, t)) return t;
    return -2;
}

static int prev_in(const struct trk_editor *ed, int step, int t)
{
    if (t < 0) return -2;
    for (t = t - 1; t >= 0; t--) if (vis(ed, step, t)) return t;
    return -2;
}

static int first_line(const struct trk_editor *ed, int step)
{
    int t = next_in(ed, step, -1);
    return t < 0 ? -1 : t;
}

static int last_line(const struct trk_editor *ed, int step)
{
    int t = prev_in(ed, step, TRK_TRACKS);
    return t < 0 ? -1 : t;
}

static int lines_of(const struct trk_editor *ed, int step)
{
    int t, n = 0;
    for (t = 0; t < TRK_TRACKS; t++) n += vis(ed, step, t);
    return n ? n : 1;
}

static int line_index(const struct trk_editor *ed, int step, int trk)
{
    int s, t, n = 0;
    for (s = 0; s < step; s++) n += lines_of(ed, s);
    for (t = 0; t < trk; t++) n += vis(ed, step, t);
    return n;
}

/* keep the cursor on an existing line after a change */
static int nhdr(const struct trk_editor *ed);

static void normalize(struct trk_editor *ed)
{
    if (ed->hdr && ed->col >= nhdr(ed)) ed->col = nhdr(ed) - 1;
    int t;
    ed->step = clampi(ed->step, 0, song_len(ed) - 1);
    if (ed->trk >= 0 && vis(ed, ed->step, ed->trk)) return;
    t = next_in(ed, ed->step, ed->trk < 0 ? -1 : ed->trk);
    if (t < 0) t = prev_in(ed, ed->step, ed->trk < 0 ? TRK_TRACKS : ed->trk);
    ed->trk = t < 0 ? -1 : t;
}

void trk_edit_init(struct trk_editor *ed, struct trk_song *s, const struct trk_player *p)
{
    ed->song = s;
    ed->player = p;
    ed->filter = TRK_ALL;
    ed->hdr = 0;
    ed->step = 0;
    ed->trk = -1;
    ed->col = TRK_COL_NOTE;
    ed->top = 0;
    ed->inst_min = 0;
    ed->inst_max = 255;
    ed->banks = 0;
    ed->bank = 0;
    ed->last.note = TRK_NOTE_BASE;
    ed->last.inst = 0;
    ed->last.vel = 0x64;
    ed->last.gate = TRK_TPS;
    ed->last.chord = 0;
    ed->last.phr = 0;
    ed->pv_track = 0;
    ed->pv = ed->last;
    ed->vis_rows = 0;
}

void trk_edit_set_filter(struct trk_editor *ed, int f)
{
    ed->filter = f < 0 ? TRK_ALL : clampi(f, 0, TRK_TRACKS - 1);
    normalize(ed);
}

static int preview(struct trk_editor *ed, int t)
{
    ed->pv_track = t;
    ed->pv = ed->song->ev[ed->step][t];
    return TRK_R_REDRAW | TRK_R_PREVIEW;
}

/* the last-used values for a new event on track t; chord and phrase
 * come from the track's previous event (a chord track stays one, a drum
 * track does not get chords from the last edit elsewhere) */
static struct trk_ev fresh(const struct trk_editor *ed, int t)
{
    struct trk_ev e = ed->last;
    int len = song_len(ed), k;
    if (e.note > TRK_NOTE_MAX) e.note = TRK_NOTE_BASE;
    if (!e.vel) e.vel = 0x64;
    e.inst = (uint8_t)clampi(e.inst, ed->inst_min, ed->inst_max);
    e.chord = e.phr = 0;
    if (t >= 0)
        for (k = 1; k <= len; k++) {
            const struct trk_ev *p = &ed->song->ev[((ed->step - k) % len + len) % len][t];
            if (p->note <= TRK_NOTE_MAX) { e.chord = p->chord; e.phr = p->phr; break; }
        }
    return e;
}

static void remember(struct trk_editor *ed, int t)
{
    ed->last = ed->song->ev[ed->step][t];
}

/* track for a new event on the cursor step: the filter's, or in ALL the
 * first free one; -1 = none */
static int new_track(const struct trk_editor *ed)
{
    int t;
    if (ed->filter != TRK_ALL) return has(ed, ed->step, ed->filter) ? -1 : ed->filter;
    for (t = 0; t < TRK_TRACKS; t++) if (!has(ed, ed->step, t)) return t;
    return -1;
}

static int nhdr(const struct trk_editor *ed)
{
    return ed->banks > 0 ? TRK_NHDR : TRK_HDR_BANK;
}

static int edit_header(struct trk_editor *ed, int d, int big)
{
    struct trk_song *s = ed->song;
    if (ed->col == TRK_HDR_VIEW) {
        int f = ed->filter == TRK_ALL ? -1 : ed->filter;
        trk_edit_set_filter(ed, clampi(f + d, -1, TRK_TRACKS - 1));
    } else if (ed->col == TRK_HDR_LEN) {
        s->length = (uint8_t)clampi(s->length + d * (big ? 8 : 1), 1, TRK_MAX_STEPS);
        normalize(ed);
    } else if (ed->col == TRK_HDR_BPM) {
        s->bpm = (uint16_t)clampi(s->bpm + d * (big ? 10 : 1), 20, 300);
    } else if (ed->col == TRK_HDR_SWING) {
        s->swing = (uint8_t)clampi((s->swing < TRK_SWING_MIN ? TRK_SWING_MIN : s->swing) + d * (big ? 5 : 1),
                                   TRK_SWING_MIN, TRK_SWING_MAX);
    } else if (ed->banks > 0) {
        ed->bank = clampi(ed->bank + d, 0, ed->banks - 1);
    }
    return TRK_R_REDRAW;
}

static int insert(struct trk_editor *ed, int t, int inst)
{
    struct trk_ev e;
    if (t < 0) return 0;
    e = fresh(ed, t);
    if (inst >= 0) e.inst = (uint8_t)clampi(inst, ed->inst_min, ed->inst_max);
    ed->song->ev[ed->step][t] = e;
    ed->trk = t;
    remember(ed, t);
    return preview(ed, t);
}

static int edit_cell(struct trk_editor *ed, int d, int big)
{
    struct trk_ev *e;
    if (ed->trk < 0)                           /* empty line: insert the last event */
        return insert(ed, new_track(ed), -1);
    e = &ed->song->ev[ed->step][ed->trk];
    switch (ed->col) {
    case TRK_COL_INST:
        e->inst = (uint8_t)clampi(e->inst + d * (big ? 16 : 1), ed->inst_min, ed->inst_max);
        break;
    case TRK_COL_NOTE:
        e->note = (uint8_t)clampi(e->note + d * (big ? 12 : 1), 0, TRK_NOTE_MAX);
        break;
    case TRK_COL_VEL:
        e->vel = (uint8_t)clampi(e->vel + d * (big ? 16 : 1), 1, 127);
        break;
    case TRK_COL_CHORD:                        /* 00 = the note alone */
        e->chord = (uint8_t)clampi(e->chord + d * (big ? 10 : 1), 0, trk_nchords);
        break;
    case TRK_COL_PHR:
        e->phr = trk_phr_step(e->phr, d, big);
        remember(ed, ed->trk);
        return TRK_R_REDRAW;
    default:                                   /* 00 = tie: until the track's next event */
        e->gate = (uint8_t)clampi(e->gate + d * (big ? TRK_TPS : 1), 0, 255);
        remember(ed, ed->trk);
        return TRK_R_REDRAW;                   /* gate: nothing to hear */
    }
    remember(ed, ed->trk);
    return preview(ed, ed->trk);
}

static void down(struct trk_editor *ed)
{
    int t;
    if (ed->hdr) { ed->hdr = 0; return; }
    t = ed->trk < 0 ? -2 : next_in(ed, ed->step, ed->trk);
    if (t >= 0) ed->trk = t;
    else if (ed->step < song_len(ed) - 1) { ed->step++; ed->trk = first_line(ed, ed->step); }
}

static void up(struct trk_editor *ed)
{
    int t;
    if (ed->hdr) return;
    t = prev_in(ed, ed->step, ed->trk);
    if (t >= 0) ed->trk = t;
    else if (ed->step > 0) { ed->step--; ed->trk = last_line(ed, ed->step); }
    else { ed->hdr = 1; if (ed->col >= nhdr(ed)) ed->col = nhdr(ed) - 1; }
}

int trk_edit_input(struct trk_editor *ed, int in)
{
    int page = ed->vis_rows > 1 ? ed->vis_rows : 8, i;

    normalize(ed);
    switch (in) {
    case TRK_IN_UP:   up(ed);   return TRK_R_REDRAW;
    case TRK_IN_DOWN: down(ed); return TRK_R_REDRAW;
    case TRK_IN_PAGE_UP:
        for (i = 0; i < page && !(ed->step == 0 && prev_in(ed, 0, ed->trk) < 0); i++) up(ed);
        ed->hdr = 0;
        return TRK_R_REDRAW;
    case TRK_IN_PAGE_DOWN:
        for (i = 0; i < page; i++) down(ed);
        return TRK_R_REDRAW;
    case TRK_IN_LEFT:
        if (ed->col > 0) ed->col--;
        return TRK_R_REDRAW;
    case TRK_IN_RIGHT:
        if (ed->col < (ed->hdr ? nhdr(ed) : TRK_NCOLS) - 1) ed->col++;
        return TRK_R_REDRAW;
    case TRK_IN_INC: case TRK_IN_DEC: case TRK_IN_INC_BIG: case TRK_IN_DEC_BIG: {
        int d = in == TRK_IN_INC || in == TRK_IN_INC_BIG ? 1 : -1;
        int big = in == TRK_IN_INC_BIG || in == TRK_IN_DEC_BIG;
        return ed->hdr ? edit_header(ed, d, big) : edit_cell(ed, d, big);
    }
    case TRK_IN_TOGGLE:
        if (ed->hdr) return 0;
        if (ed->trk < 0) return edit_cell(ed, 1, 0);
        remember(ed, ed->trk);                 /* deleting remembers it */
        ed->song->ev[ed->step][ed->trk].note = TRK_NOTE_EMPTY;
        normalize(ed);
        return TRK_R_REDRAW;
    }
    return 0;
}

int trk_edit_put(struct trk_editor *ed, int inst)
{
    int t;
    if (ed->hdr) return 0;
    normalize(ed);
    inst = clampi(inst, ed->inst_min, ed->inst_max);
    if (ed->filter != TRK_ALL) {
        t = ed->filter;
        if (!has(ed, ed->step, t)) return insert(ed, t, inst);
        ed->song->ev[ed->step][t].inst = (uint8_t)inst;
    } else {
        for (t = 0; t < TRK_TRACKS; t++)
            if (has(ed, ed->step, t) && ed->song->ev[ed->step][t].inst == inst) break;
        if (t == TRK_TRACKS) return insert(ed, new_track(ed), inst);
    }
    ed->trk = t;
    remember(ed, t);
    return preview(ed, t);
}

/* ---------------------------------------------------------------- */
/* view */
struct line {
    char s[TRK_MAX_COLS + 1];
    int n, max;
    int inv_at, inv_len;           /* cursor span, -1 = none */
};

static void l_init(struct line *l, int cols)
{
    l->n = 0;
    l->max = cols < TRK_MAX_COLS ? cols : TRK_MAX_COLS;
    l->inv_at = -1;
    l->inv_len = 0;
    l->s[0] = 0;
}

static void l_ch(struct line *l, char c)
{
    if (l->n < l->max) { l->s[l->n++] = c; l->s[l->n] = 0; }
}

static void l_str(struct line *l, const char *s)
{
    while (*s) l_ch(l, *s++);
}

static void l_dec(struct line *l, unsigned v, int width)
{
    char b[6];
    int i = 0;
    do { b[i++] = (char)('0' + v % 10); v /= 10; } while (v && i < 5);
    while (i < width && i < 5) b[i++] = '0';
    while (i) l_ch(l, b[--i]);
}

static void l_hex2(struct line *l, unsigned v)
{
    static const char hx[] = "0123456789ABCDEF";
    l_ch(l, hx[(v >> 4) & 15]);
    l_ch(l, hx[v & 15]);
}

static void l_mark(struct line *l, int from, int on)
{
    if (on && from < l->n) { l->inv_at = from; l->inv_len = l->n - from; }
}

static void l_out(const struct line *l, const struct trk_display *d, int row)
{
    char tmp[TRK_MAX_COLS + 1];
    int i;
    d->text(d->ctx, 0, row, l->s, 0);
    if (l->inv_at >= 0) {
        for (i = 0; i < l->inv_len; i++) tmp[i] = l->s[l->inv_at + i];
        tmp[i] = 0;
        d->text(d->ctx, l->inv_at, row, tmp, 1);
    }
}

static void draw_header(const struct trk_editor *ed, const struct trk_display *d)
{
    const struct trk_song *s = ed->song;
    struct line l;
    int wide = d->cols >= 26, at, playing = ed->player && ed->player->playing;
    l_init(&l, d->cols);
    if (!ed->hdr && ed->trk >= 0 && (ed->col == TRK_COL_CHORD || ed->col == TRK_COL_PHR ||
                                     (ed->col == TRK_COL_GATE && s->ev[ed->step][ed->trk].phr))) {
        const struct trk_ev *e = &s->ev[ed->step][ed->trk];   /* what the cell means */
        if (ed->col == TRK_COL_CHORD) trk_chord_text(e, l.s, l.max);
        else if (ed->col == TRK_COL_PHR) trk_phr_text(e->phr, l.s, l.max);
        else if (!e->gate) l_str(&l, "Hit: to next hit");
        else {                                  /* phrase hit length, in steps */
            l_str(&l, "Hit: ");
            l_dec(&l, (unsigned)(e->gate / TRK_TPS), 1);
            if (e->gate % TRK_TPS) { l_ch(&l, '+'); l_dec(&l, (unsigned)(e->gate % TRK_TPS), 1); l_ch(&l, '/'); l_dec(&l, TRK_TPS, 1); }
            l_str(&l, " step");
        }
        l_out(&l, d, 0);
        return;
    }
    at = l.n;
    if (ed->filter == TRK_ALL) l_str(&l, "ALL");
    else { l_ch(&l, 'T'); l_dec(&l, (unsigned)ed->filter + 1, 1); }
    l_mark(&l, at, ed->hdr && ed->col == TRK_HDR_VIEW);
    if (l.n < at + 3) l_ch(&l, ' ');
    l_str(&l, wide ? " LEN" : " L");
    at = l.n;
    l_dec(&l, s->length, 2);
    l_mark(&l, at, ed->hdr && ed->col == TRK_HDR_LEN);
    l_str(&l, wide ? " BPM" : " T");
    at = l.n;
    l_dec(&l, s->bpm, 3);
    l_mark(&l, at, ed->hdr && ed->col == TRK_HDR_BPM);
    l_str(&l, wide ? " SW" : " S");
    at = l.n;
    l_dec(&l, s->swing < TRK_SWING_MIN ? TRK_SWING_MIN : s->swing, 2);
    l_mark(&l, at, ed->hdr && ed->col == TRK_HDR_SWING);
    if (ed->banks > 0) {
        l_str(&l, " B");
        at = l.n - 1;
        l_dec(&l, (unsigned)clampi(ed->bank, 0, ed->banks - 1) + 1, 1);
        l_mark(&l, at, ed->hdr && ed->col == TRK_HDR_BANK);
    }
    if (playing) {                              /* play sign at the right edge */
        while (l.n < l.max - 1) l_ch(&l, ' ');
        l_ch(&l, '>');
    }
    l_out(&l, d, 0);
}

static void gap(struct line *l, int n)
{
    while (n--) l_ch(l, ' ');
}

static void draw_line(const struct trk_editor *ed, const struct trk_display *d, int row,
                      int step, int t, int first, int play)
{
    const struct trk_ev *e = t >= 0 ? &ed->song->ev[step][t] : 0;
    int show_num = d->cols >= 16, g = d->cols >= 27 ? 2 : 1, at;
    int cur = !ed->hdr && step == ed->step && t == ed->trk;
    int spb = ed->song->spb ? ed->song->spb : 4;
    struct line l;
    char nm[4];

    l_init(&l, d->cols);
    if (show_num) { if (first) l_dec(&l, (unsigned)step, 2); else l_str(&l, "  "); }
    l_ch(&l, first && step == play ? '>' : (first && show_num && step % spb == 0) ? '.' : ' ');
    gap(&l, g - 1);
    at = l.n;
    trk_note_name(e ? e->note : TRK_NOTE_EMPTY, nm);
    l_str(&l, nm);
    l_mark(&l, at, cur && ed->col == TRK_COL_NOTE);
    gap(&l, g);
    at = l.n;
    if (e) l_hex2(&l, e->inst); else l_str(&l, "--");
    l_mark(&l, at, cur && ed->col == TRK_COL_INST);
    gap(&l, g);
    at = l.n;
    if (e) l_hex2(&l, e->vel); else l_str(&l, "--");
    l_mark(&l, at, cur && ed->col == TRK_COL_VEL);
    gap(&l, g);
    at = l.n;
    if (!e) l_str(&l, "--"); else if (!e->gate) l_str(&l, "=="); else l_hex2(&l, e->gate);
    l_mark(&l, at, cur && ed->col == TRK_COL_GATE);
    gap(&l, g);
    at = l.n;
    if (!e) l_str(&l, "--"); else if (!e->chord) l_str(&l, ".."); else l_hex2(&l, e->chord);
    l_mark(&l, at, cur && ed->col == TRK_COL_CHORD);
    gap(&l, g);
    at = l.n;
    if (!e) l_str(&l, "--"); else if (!e->phr) l_str(&l, ".."); else l_hex2(&l, e->phr);
    l_mark(&l, at, cur && ed->col == TRK_COL_PHR);
    l_out(&l, d, row);
}

void trk_view_draw(struct trk_editor *ed, const struct trk_display *d)
{
    int len = song_len(ed), vis_n = d->rows - 1, total, ci, li = 0, s, play;

    if (vis_n < 1 || d->cols < 4) return;
    normalize(ed);
    ed->vis_rows = vis_n;
    total = line_index(ed, len - 1, 0) + lines_of(ed, len - 1);
    ci = line_index(ed, ed->step, ed->trk < 0 ? 0 : ed->trk);
    if (!ed->hdr) {
        if (ci < ed->top) ed->top = ci;
        if (ci >= ed->top + vis_n) ed->top = ci - vis_n + 1;
    }
    if (ed->top > total - vis_n) ed->top = total - vis_n;
    if (ed->top < 0) ed->top = 0;
    play = ed->player ? trk_play_step(ed->player) : -1;

    draw_header(ed, d);
    for (s = 0; s < len && li < ed->top + vis_n; s++) {
        int t = first_line(ed, s), first = 1;
        for (;;) {
            if (li >= ed->top && li < ed->top + vis_n)
                draw_line(ed, d, li - ed->top + 1, s, t, first, play);
            li++;
            first = 0;
            if (t < 0 || (t = next_in(ed, s, t)) < 0) break;
        }
    }
    for (; li < ed->top + vis_n; li++) {        /* blank rows below the end */
        struct line l;
        l_init(&l, d->cols);
        l_out(&l, d, li - ed->top + 1);
    }
}
