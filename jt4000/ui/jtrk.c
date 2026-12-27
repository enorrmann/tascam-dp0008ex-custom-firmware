/*
 * TRACK EDIT on the JT-4000: the drum machine's tracker (../tracker: chord
 * sets and phrases taken from the Roland J-6) playing the JT engine, or a
 * ported engine in its tracker mode (TRANCE: play = tracker; struct jtrk_out).
 *
 * Same screen and keys as the drum machine's TRACK EDIT (drum_machine/app/
 * ui/scr_tracker.c): one sequence of events, header ALL|Tn, L length, T
 * tempo, S swing; columns NOTE INST VEL GATE CHD PHR.  Here:
 *   NOTE   C-4 = MIDI 60 (middle C)
 *   INST   always 01 (one sound: the JT patch playing)
 *   VEL    7x..7F = accent (the JT's accent: louder, brighter)
 *   GATE   ticks, 6 per step, 00 "==" = held until the track's next event
 *   CHD    chord set of the J-6 (the note's key picks the chord)
 *   PHR    phrase (arp, beat, rhythm, comping, strum)
 * Tracks are mono (a new note on a track ends its previous one; a chord's
 * notes sound together).
 *
 * Keys on this screen:
 *   REC1..8      stopped: that note (SETTINGS key / scale / octave) on the
 *                cursor step: on an event = its note, on an empty line = a
 *                new event; it sounds.  Playing with REC on: realtime
 *                record on the nearest step.  Playing, REC off: just plays.
 *   jog          up / down (above step 00: the header)
 *   <<| |>>      column left / right
 *   REC          edit on / off (REC LED): jog = value, <<| |>> = big step
 *   F1 INS       empty line: insert the last event; else delete it
 *   F2 TOOL      insert / delete / copy / paste step, double, clear
 *   F3 TRK       ALL -> T1 .. T8 -> ALL
 *   TRACK EDIT   again: pattern menu (open, new, duplicate, rename, delete)
 *   PLAY / STOP  start / stop (STOP from any screen)
 * Patterns: /PATTERNS/<name>.pat on the card's root (common to every app,
 * no project), the drum machine's format; saved by themselves and with
 * Save pattern.  Those of /JT4000/PATTERNS (earlier builds) move there.
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "audio.h"
#include "kfile.h"
#include "jt.h"
#include "tracker.h"
#include "jtrk.h"
#include "silence.h"

#define PDIR     "/PATTERNS"                 /* on the card's root: shared by every app */
#define OLD_PDIR "/JT4000/PATTERNS"          /* before: moved to PDIR at start */
#define F_CUR    "/JT4000/PATTERN.TXT"
#define PAT_EXT  ".pat"
#define NAME_MAX 24
#define SAVE_MS  2000
#define ACCENT_VEL 0x70

static struct trk_song song;
static struct trk_player player;
static struct trk_editor ed;
static int edit_on;
static uint32_t rate;
static char pat_name[NAME_MAX] = "Pattern 1";
static int dirty;
static uint32_t changed;

static void mark(void) { dirty = 1; changed = uptime_ms(); }

/* ---------------------------------------------------------------- */
/* audio context: tracker events -> JT voices, sample-accurate */
#define NNOTES 48
static struct { uint8_t on, note, track; uint32_t left; } tn[NNOTES];   /* sounding, frames to their end */

#define NPV 32                                  /* UI -> audio: previews */
static struct { uint8_t note, track, poly, accent; uint32_t gate; } pv[NPV];
static volatile uint8_t pv_w, pv_r;

#define NEV 64
static struct { uint32_t off; struct trk_event e; } evs[NEV];
static int nev;

static int midi_of(int n) { n += 12; return n < 0 ? 0 : n > 127 ? 127 : n; }   /* C-4 (48) = MIDI 60 */

static const struct jtrk_out *out = &jtrk_jt;   /* audio: the one rendering now */
static const struct jtrk_out *volatile ui_out = &jtrk_jt;   /* UI: the pads' straight notes */

static void jt_on(int midi, int vel, int track, int chord) { (void)track; (void)chord; jt_voice_on(midi, vel >= ACCENT_VEL); }
static void jt_live(int midi, int on) { jt_post(on ? JC_NOTE_ON : JC_NOTE_OFF, midi); }
const struct jtrk_out jtrk_jt = { jt_on, jt_voice_off, jt_render, jt_live, 0, 1 };

void jtrk_target(const struct jtrk_out *o) { ui_out = o ? o : &jtrk_jt; }

static void note_end(int i)
{
    int k, n = tn[i].note;
    tn[i].on = 0;
    for (k = 0; k < NNOTES; k++)                /* another track still holds the same note */
        if (tn[k].on && tn[k].note == n) return;
    out->off(n);
}

static void note_start(int note, int track, int poly, int chord, uint32_t gate, int vel)
{
    int i, best = -1;
    int m = midi_of(note);
    if (!poly)                                  /* mono track: its notes end */
        for (i = 0; i < NNOTES; i++)
            if (tn[i].on && tn[i].track == track) note_end(i);
    for (i = 0; i < NNOTES; i++)                /* the same note again on the track: restart it */
        if (tn[i].on && tn[i].track == track && tn[i].note == m) { tn[i].on = 0; break; }
    for (i = 0; i < NNOTES && best < 0; i++)
        if (!tn[i].on) best = i;
    if (best < 0) {                             /* full: the one ending first goes */
        best = 0;
        for (i = 1; i < NNOTES; i++) if (tn[i].left < tn[best].left) best = i;
        note_end(best);
    }
    out->on(m, vel < 1 ? 1 : vel > 127 ? 127 : vel, track, chord);
    tn[best].on = 1;
    tn[best].note = (uint8_t)m;
    tn[best].track = (uint8_t)track;
    tn[best].left = gate ? gate : 1;
}

static void collect(void *ctx, uint32_t off, const struct trk_event *e)
{
    (void)ctx;
    if (nev < NEV) { evs[nev].off = off; evs[nev].e = *e; nev++; }
}

int jtrk_render(const struct jtrk_out *o, int32_t *lr, int32_t *send, uint32_t frames)
{
    static uint8_t was_playing;
    uint32_t pos = 0, g;
    int i, ei = 0, any = 0;
    snd_pieces sp = SND_PIECES;
    if (o != out) {                             /* another engine: what sounded there is gone with it */
        out = o;
        memset(tn, 0, sizeof tn);
    }
    g = out->gran ? out->gran : 1;
    while (pv_r != pv_w) {                      /* previews from the editor */
        int k = pv_r;
        note_start(pv[k].note, pv[k].track, pv[k].poly, pv[k].poly, pv[k].gate, pv[k].accent ? 127 : 100);   /* a chord's notes: together */
        pv_r = (uint8_t)((k + 1) % NPV);
    }
    nev = 0;
    trk_play_process(&player, frames, collect, 0);
    if (out->tempo && player.playing) out->tempo(song.bpm, !was_playing);
    was_playing = player.playing;
    for (i = 0; i < NNOTES; i++) any |= tn[i].on;
    if (!nev && !any) return out->render(lr, send, frames);
    while (pos < frames) {                      /* pos: a multiple of g */
        uint32_t next = frames, d;
        while (ei < nev && evs[ei].off / g * g <= pos) {
            const struct trk_event *e = &evs[ei++].e;
            if (!(song.mute & (1u << e->track)))
                note_start(e->note, e->track, e->poly, e->chord, e->gate, e->vel);
        }
        if (ei < nev && evs[ei].off / g * g < next) next = evs[ei].off / g * g;
        for (i = 0; i < NNOTES; i++)
            if (tn[i].on && pos + (tn[i].left + g - 1) / g * g < next) next = pos + (tn[i].left + g - 1) / g * g;
        if (next <= pos) next = pos + g;
        if (next > frames) next = frames;
        snd_piece(&sp, lr, send, pos, next - pos, out->render(lr + 2 * pos, send ? send + 2 * pos : 0, next - pos));
        d = next - pos;
        for (i = 0; i < NNOTES; i++)
            if (tn[i].on) {
                if (tn[i].left <= d) note_end(i);
                else tn[i].left -= d;
            }
        pos = next;
    }
    return snd_done(&sp);
}

/* UI: let the audio context play a note for gate frames */
static void preview_note(int note, int track, int poly, uint32_t gate, int accent)
{
    uint8_t w = pv_w, nw = (uint8_t)((w + 1) % NPV);
    if (nw == pv_r) return;
    pv[w].note = (uint8_t)note;
    pv[w].track = (uint8_t)track;
    pv[w].poly = (uint8_t)poly;
    pv[w].accent = (uint8_t)accent;
    pv[w].gate = gate;
    pv_w = nw;
}

static uint32_t step_frames(void)
{
    uint32_t bpm = song.bpm < 20 ? 20 : song.bpm > 300 ? 300 : song.bpm;
    uint32_t spb = song.spb ? song.spb : 1;
    return rate * 60u / bpm / spb;
}

/* the edited event sounds while stopped, as the player would play it */
static void result(int r)
{
    if ((r & TRK_R_PREVIEW) && !player.playing) {
        uint32_t gate = step_frames() * (ed.pv.gate ? ed.pv.gate : TRK_TPS) / TRK_TPS;
        uint8_t nt[4];
        int k, n = trk_chord_notes(&ed.pv, nt);
        for (k = 0; k < n; k++)
            preview_note(nt[k], ed.pv_track, k > 0, gate, ed.pv.vel >= ACCENT_VEL);
    }
}

/* ---------------------------------------------------------------- */
/* pattern files (the drum machine's .pat text format) */
static char fbuf[24576];

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void pat_path(char *p, int n, const char *name) { snprintf(p, (size_t)n, "%s/%s%s", PDIR, name, PAT_EXT); }

static int pat_save_to(const char *name)
{
    char path[80], nm[4];
    int st, t, o;
    o = snprintf(fbuf, sizeof fbuf, "; JT-4000 pattern (TRACK EDIT; drum machine format, C-4 = MIDI 60)\r\n"
                 "[pattern]\r\nformat = dmtrk 1\r\nlength = %d\r\nbpm = %d\r\nspb = %d\r\nswing = %d\r\nmute =",
                 song.length, song.bpm, song.spb, song.swing < TRK_SWING_MIN ? TRK_SWING_MIN : song.swing);
    for (t = 0; t < TRK_TRACKS; t++)
        if (song.mute & (1u << t)) o += snprintf(fbuf + o, sizeof fbuf - o, " %d", t + 1);
    o += snprintf(fbuf + o, sizeof fbuf - o, "\r\n\r\n[events]\r\n; step track = note inst vel gate [chord phrase]  (hex)\r\n");
    for (st = 0; st < song.length && st < TRK_MAX_STEPS; st++)
        for (t = 0; t < TRK_TRACKS; t++) {
            const struct trk_ev *e = &song.ev[st][t];
            if (e->note == TRK_NOTE_EMPTY || o > (int)sizeof fbuf - 64) continue;
            trk_note_name(e->note, nm);
            if (e->chord || e->phr)
                o += snprintf(fbuf + o, sizeof fbuf - o, "%02d T%d = %s %02X %02X %02X %02X %02X\r\n", st, t + 1, nm,
                              e->inst, e->vel, e->gate, e->chord, e->phr);
            else
                o += snprintf(fbuf + o, sizeof fbuf - o, "%02d T%d = %s %02X %02X %02X\r\n", st, t + 1, nm,
                              e->inst, e->vel, e->gate);
        }
    kf_mkdirs(PDIR);
    pat_path(path, sizeof path, name);
    return kf_write(path, fbuf, (uint32_t)o);
}

static const char *skip(const char *v) { while (*v == ' ' || *v == '\t') v++; return v; }

static const char *parse_int(const char *v, int *out)
{
    int n = 0, s = 1, any = 0;
    v = skip(v);
    if (*v == '-') { s = -1; v++; }
    while (*v >= '0' && *v <= '9') { n = n * 10 + (*v++ - '0'); any = 1; }
    if (!any) return 0;
    *out = n * s;
    return v;
}

static const char *parse_note(const char *v, int *note)
{
    static const signed char base[7] = { 9, 11, 0, 2, 4, 5, 7 };    /* A..G */
    int c, n;
    v = skip(v);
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
    v = skip(v);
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

static void pat_line(int sect, char *k, char *v)
{
    if (sect == 1) {
        int n;
        if (!parse_int(v, &n) && strcmp(k, "mute")) return;
        if (!strcmp(k, "length")) song.length = (uint8_t)clampi(n, 1, TRK_MAX_STEPS);
        else if (!strcmp(k, "bpm")) song.bpm = (uint16_t)clampi(n, 20, 300);
        else if (!strcmp(k, "spb")) song.spb = (uint8_t)clampi(n, 1, 8);
        else if (!strcmp(k, "swing")) song.swing = (uint8_t)clampi(n, TRK_SWING_MIN, TRK_SWING_MAX);
        else if (!strcmp(k, "mute")) {
            const char *q = v;
            song.mute = 0;
            while ((q = parse_int(q, &n)))
                if (n >= 1 && n <= TRK_TRACKS) song.mute |= (uint16_t)(1u << (n - 1));
        }
    } else if (sect == 2) {
        int st, t, note, inst, vel = 0x64, gate = TRK_TPS, chord = 0, phr = 0;
        const char *q = parse_int(k, &st);
        struct trk_ev *e;
        if (!q) return;
        q = skip(q);
        if ((*q | 32) != 't' || !parse_int(q + 1, &t)) return;
        if (st < 0 || st >= TRK_MAX_STEPS || t < 1 || t > TRK_TRACKS) return;
        if (!(q = parse_note(v, &note)) || !(q = parse_hex(q, &inst))) return;
        if ((q = parse_hex(q, &vel)) && (q = parse_hex(q, &gate)) && (q = parse_hex(q, &chord)))
            parse_hex(q, &phr);
        e = &song.ev[st][t - 1];
        e->note = (uint8_t)note;
        e->inst = 1;                            /* one sound here */
        e->vel = (uint8_t)clampi(vel, 1, 0x7f);
        e->gate = (uint8_t)clampi(gate, 0, 0xff);
        e->chord = (uint8_t)clampi(chord, 0, trk_nchords);
        e->phr = trk_phr_valid((uint8_t)clampi(phr, 0, 0xff)) ? (uint8_t)phr : 0;
    }
}

static int pat_load(const char *name)
{
    char path[80], *p, *end;
    int n, sect = 0;
    pat_path(path, sizeof path, name);
    n = kf_read(path, fbuf, sizeof fbuf - 1);
    if (n < 0) return -1;
    fbuf[n] = 0;
    trk_song_init(&song);
    for (p = fbuf; *p; p = end) {
        char *eq, *k, *v, *e2;
        end = p;
        while (*end && *end != '\n' && *end != '\r') end++;
        if (*end) *end++ = 0;
        p = (char *)skip(p);
        if (*p == ';' || *p == '#' || !*p) continue;
        if (*p == '[') {
            sect = !strncmp(p, "[pattern]", 9) ? 1 : !strncmp(p, "[events]", 8) ? 2 : 0;
            continue;
        }
        if (!(eq = strchr(p, '='))) continue;
        *eq = 0;
        k = p;
        for (e2 = eq - 1; e2 >= k && (*e2 == ' ' || *e2 == '\t'); e2--) *e2 = 0;
        v = (char *)skip(eq + 1);
        pat_line(sect, k, v);
    }
    return 0;
}

static void cur_save(void)
{
    kf_mkdirs("/JT4000");
    kf_write(F_CUR, pat_name, (uint32_t)strlen(pat_name));
}

void jtrk_save(void)
{
    if (!dirty || !sys_storage_ok()) return;
    if (!pat_save_to(pat_name)) dirty = 0;
}

void jtrk_poll_save(void)
{
    if (dirty && uptime_ms() - changed > SAVE_MS) jtrk_save();
}

static void open_pattern(const char *name)
{
    jtrk_save();
    snprintf(pat_name, sizeof pat_name, "%s", name);
    if (pat_load(name)) {                       /* new: empty, saved at once */
        uint16_t bpm = song.bpm;
        uint8_t spb = song.spb;
        trk_song_init(&song);
        if (bpm) { song.bpm = bpm; song.spb = spb; }
        pat_save_to(name);
    }
    dirty = 0;
    trk_edit_init(&ed, &song, &player);
    ed.inst_min = ed.inst_max = 1;
    ed.last.inst = 1;
    cur_save();
}

static void move_old(void);

void jtrk_init(uint32_t sample_rate)
{
    int n;
    rate = sample_rate;
    trk_song_init(&song);
    trk_play_init(&player, &song, rate);
    trk_edit_init(&ed, &song, &player);
    ed.inst_min = ed.inst_max = 1;
    ed.last.inst = 1;
    if (!sys_storage_ok()) return;
    move_old();
    n = kf_read(F_CUR, fbuf, NAME_MAX - 1);
    if (n > 0) {
        fbuf[n] = 0;
        snprintf(pat_name, sizeof pat_name, "%s", fbuf);
    }
    if (pat_load(pat_name)) trk_song_init(&song);
    trk_edit_init(&ed, &song, &player);
    ed.inst_min = ed.inst_max = 1;
    ed.last.inst = 1;
}

/* ---------------------------------------------------------------- */
/* state for the rest of the app */
int jtrk_playing(void) { return player.playing || player.req == 1; }
int jtrk_step(void) { return trk_play_step(&player); }
int jtrk_rec_on(void) { return edit_on; }
const char *jtrk_name(void) { return pat_name; }
int jtrk_length(void) { return song.length; }
int jtrk_bpm(void) { return song.bpm; }
void jtrk_play(void) { trk_play_start(&player); }

int jtrk_stop(void)
{
    if (!player.playing && player.req != 1) return 0;
    trk_play_stop(&player);
    return 1;
}

/* ---------------------------------------------------------------- */
/* screen */
static void lcd_text(void *ctx, int col, int row, const char *s, int inv)
{
    int x = col * FONT_W, y = row * FONT_H;
    (void)ctx;
    gfx_text(x, y, s);
    if (inv) gfx_invert(x, y, (int)strlen(s) * FONT_W, FONT_H);
}

static void rec_flush(void);

void jtrk_draw(void)
{
    struct trk_display d = { TEXT_COLS, TEXT_ROWS - 1, lcd_text, 0 };
    rec_flush();
    trk_view_draw(&ed, &d);
    gfx_softkeys("INS", "TOOL", "TRK", edit_on ? "*REC" : "REC");
}

static void input(int in)
{
    int r = trk_edit_input(&ed, in);
    result(r);
    if (edit_on || ed.hdr || in == TRK_IN_TOGGLE) mark();
}

/* a note (tracker scale) on the cursor: the event under it gets it, an
 * empty line gets a new event (CHD / PHR from the track's previous one) */
static int put_note(int note)
{
    if (ed.hdr) return 0;
    ed.last.note = (uint8_t)note;
    ed.last.inst = 1;
    if (ed.trk >= 0 && song.ev[ed.step][ed.trk].note != TRK_NOTE_EMPTY) {
        song.ev[ed.step][ed.trk].note = (uint8_t)note;
        ed.pv = song.ev[ed.step][ed.trk];
        ed.pv_track = ed.trk;
        ed.last = ed.pv;
        return TRK_R_REDRAW | TRK_R_PREVIEW;
    }
    return trk_edit_input(&ed, TRK_IN_TOGGLE);
}

/* realtime record: on the step nearest to what is heard, the cursor stays */
static void rec_write(int step, int note)
{
    int s0 = ed.step, t0 = ed.trk, h0 = ed.hdr, top = ed.top;
    ed.step = step;
    ed.hdr = 0;
    ed.trk = -1;
    put_note(note);
    mark();
    ed.step = s0; ed.trk = t0; ed.hdr = h0; ed.top = top;
}

#define REC_PEND 16
static struct { int step, note; } rec_pend[REC_PEND];
static int rec_npend;

static void rec_flush(void)
{
    int i, k = 0, cur = trk_play_step(&player);
    for (i = 0; i < rec_npend; i++) {
        if (cur >= 0 && cur == rec_pend[i].step) { rec_pend[k++] = rec_pend[i]; continue; }
        rec_write(rec_pend[i].step, rec_pend[i].note);
    }
    rec_npend = k;
}

static uint8_t held;                            /* pads playing straight (JC_NOTE_ON) */

void jtrk_pad(int k, int midi, int press)
{
    int note = midi - 12;                       /* MIDI 60 = C-4 */
    if (!press) {
        if (held & (1u << k)) { ui_out->live(midi, 0); held &= (uint8_t)~(1u << k); }
        return;
    }
    if (note < 0) note = 0;
    if (note > TRK_NOTE_MAX) note = TRK_NOTE_MAX;
    if (player.playing) {
        ui_out->live(midi, 1);                  /* sounds as played */
        held |= (uint8_t)(1u << k);
        if (edit_on) {
            int ahead, step = trk_play_nearest(&player, audio_queued(), &ahead);
            if (step < 0) return;
            if (ahead && rec_npend < REC_PEND) {
                rec_pend[rec_npend].step = step;
                rec_pend[rec_npend].note = note;
                rec_npend++;
            } else rec_write(step, note);
        }
        return;
    }
    if (ed.hdr) {                               /* on the header: just play */
        ui_out->live(midi, 1);
        held |= (uint8_t)(1u << k);
        return;
    }
    result(put_note(note));
    mark();
}

static void tools(void)
{
    static struct trk_ev clip[TRK_TRACKS];
    static uint16_t clip_mask;
    static const char *const items[] = { "Insert step", "Delete step", "Copy step", "Paste step",
                                         "Double length", "Clear" };
    int trk = ed.filter, t, sel;
    char title[24];
    if (trk == TRK_ALL) snprintf(title, sizeof title, "Step %02d, all tracks", ed.step);
    else snprintf(title, sizeof title, "Step %02d, track %d", ed.step, trk + 1);
    sel = ui_menu_k(title, items, sizeof items / sizeof items[0], 0, K_F2);
    switch (sel) {
    case 0: trk_song_insert_step(&song, ed.step, trk); break;
    case 1: trk_song_delete_step(&song, ed.step, trk); break;
    case 2:
        clip_mask = 0;
        for (t = 0; t < TRK_TRACKS; t++)
            if (trk == TRK_ALL || t == trk) { clip[t] = song.ev[ed.step][t]; clip_mask |= (uint16_t)(1u << t); }
        return;
    case 3:
        if (!clip_mask) { ui_message("Paste", "nothing copied", 0); return; }
        if (trk == TRK_ALL) {
            for (t = 0; t < TRK_TRACKS; t++)
                if (clip_mask & (1u << t)) song.ev[ed.step][t] = clip[t];
        } else {
            for (t = 0; t < TRK_TRACKS; t++)
                if (clip_mask == (1u << t)) break;
            if (clip_mask & (1u << trk)) t = trk;
            if (t == TRK_TRACKS) { ui_message("Paste", "copy a single track", "or this one"); return; }
            song.ev[ed.step][trk] = clip[t];
        }
        break;
    case 4:
        if (!trk_song_double(&song)) { ui_message("Double length", "no room:", "64 steps at most"); return; }
        break;
    case 5:
        if (!ui_confirm("Clear", trk == TRK_ALL ? "every track" : "this track", "of the pattern?")) return;
        trk_song_clear(&song, trk);
        break;
    default:
        return;
    }
    mark();
}

void jtrk_event(const struct panel_event *e)
{
    int n;
    if (e->code == K_REC && e->type != EV_JOG) {
        if (e->type == EV_PRESS) edit_on = !edit_on;
        return;
    }
    if (e->type == EV_JOG) {
        n = e->value;
        for (; n > 0; n--) input(edit_on ? TRK_IN_INC : TRK_IN_DOWN);
        for (; n < 0; n++) input(edit_on ? TRK_IN_DEC : TRK_IN_UP);
        return;
    }
    if (ui_pressed_rep(e, K_REW)) { input(edit_on ? TRK_IN_DEC_BIG : TRK_IN_LEFT); return; }
    if (ui_pressed_rep(e, K_FFWD)) { input(edit_on ? TRK_IN_INC_BIG : TRK_IN_RIGHT); return; }
    if (ui_pressed(e, K_F1)) input(TRK_IN_TOGGLE);
    if (ui_pressed(e, K_F2)) tools();
    if (ui_pressed(e, K_F3))
        trk_edit_set_filter(&ed, ed.filter == TRK_ALL ? 0 : ed.filter + 1 < TRK_TRACKS ? ed.filter + 1 : TRK_ALL);
    if (ui_pressed(e, K_F4)) edit_on = !edit_on;
}

/* ---------------------------------------------------------------- */
/* pattern menu (TRACK EDIT again) */
#define NPAT 32

static int pat_exists(const char *name)
{
    char p[80];
    pat_path(p, sizeof p, name);
    return kf_exists(p) == 1;
}

static void free_name(char *buf)
{
    int i;
    for (i = 1; i < 1000; i++) {
        snprintf(buf, NAME_MAX, "Pattern %d", i);
        if (!pat_exists(buf)) return;
    }
}

static int pick(char *out)
{
    static char names[NPAT][40];
    const char *items[NPAT];
    int n, i, sel = 0;
    kf_mkdirs(PDIR);
    n = kf_list(PDIR, PAT_EXT, names[0], NPAT, 40);
    if (n <= 0) { ui_message("Open pattern", "no patterns in", PDIR); return 0; }
    for (i = 0; i < n; i++) {
        char *dot = strrchr(names[i], '.');
        if (dot) *dot = 0;
        items[i] = names[i];
        if (!strcmp(names[i], pat_name)) sel = i;
    }
    i = ui_menu("Open pattern", items, n, sel);
    if (i < 0) return 0;
    snprintf(out, NAME_MAX, "%s", names[i]);
    return 1;
}

static int ask_name(const char *title, char *name)
{
    if (!ui_text_input(title, name, NAME_MAX)) return 0;
    if (!name[0]) return 0;
    if (strchr(name, '/') || strchr(name, '\\') || strchr(name, ':')) { ui_message(title, "bad name", name); return 0; }
    return 1;
}

void jtrk_pattern_menu(void)
{
    static const char *const items[] = { "Save pattern", "Save as...", "Open pattern", "New pattern",
                                         "Duplicate", "Rename", "Delete" };
    char t[24], name[NAME_MAX], a[80];
    snprintf(t, sizeof t, "Pattern: %.12s", pat_name);
    switch (ui_menu_k(t, items, sizeof items / sizeof items[0], 0, K_TRACK_EDIT)) {
    case 0:                                       /* now, to /JT4000/PATTERNS (no project) */
        if (!sys_storage_ok()) { ui_message("Error", "no SD card", 0); break; }
        if (pat_save_to(pat_name)) { ui_message("Error", "could not save", pat_name); break; }
        dirty = 0;
        cur_save();
        snprintf(a, sizeof a, "%.20s.pat", pat_name);
        ui_message("Saved", a, PDIR);
        break;
    case 1:                                       /* a new file; the old one stays */
        snprintf(name, sizeof name, "%s", pat_name);
        if (!ask_name("Save as", name) || !strcmp(name, pat_name)) break;
        if (pat_exists(name) && !ui_confirm("Overwrite", name, "it exists")) break;
        if (pat_save_to(name)) { ui_message("Error", "could not save", name); break; }
        snprintf(pat_name, sizeof pat_name, "%s", name);
        dirty = 0;
        cur_save();
        break;
    case 2:
        if (pick(name)) { jtrk_stop(); open_pattern(name); }
        break;
    case 3:
        free_name(name);
        if (!ask_name("New pattern", name)) break;
        if (pat_exists(name)) { ui_message("Already exists", name, 0); break; }
        jtrk_stop();
        open_pattern(name);
        break;
    case 4:
        snprintf(name, sizeof name, "%.18s copy", pat_name);
        if (!ask_name("Duplicate as", name)) break;
        if (pat_exists(name)) { ui_message("Already exists", name, 0); break; }
        jtrk_save();
        if (pat_save_to(name)) { ui_message("Error", "could not save", name); break; }
        snprintf(pat_name, sizeof pat_name, "%s", name);
        cur_save();
        break;
    case 5:
        snprintf(name, sizeof name, "%s", pat_name);
        if (!ask_name("Rename pattern", name) || !strcmp(name, pat_name)) break;
        if (pat_exists(name)) { ui_message("Already exists", name, 0); break; }
        if (pat_save_to(name)) { ui_message("Error", "could not save", name); break; }
        pat_path(a, sizeof a, pat_name);
        kf_remove(a);
        snprintf(pat_name, sizeof pat_name, "%s", name);
        dirty = 0;
        cur_save();
        break;
    case 6:
        if (!ui_confirm("Delete pattern", pat_name, "(file is deleted)")) break;
        jtrk_stop();
        pat_path(a, sizeof a, pat_name);
        kf_remove(a);
        dirty = 0;
        if (pick(name)) open_pattern(name);
        else { free_name(name); open_pattern(name); }
        break;
    }
}

/* the patterns of earlier builds (/JT4000/PATTERNS) into PDIR: copied
 * unless one of that name is there already, then removed */
static void move_old(void)
{
    static char names[NPAT][40];
    char a[80];
    int n, i, k;
    if (kf_exists(OLD_PDIR) != 2) return;
    kf_mkdirs(PDIR);
    n = kf_list(OLD_PDIR, PAT_EXT, names[0], NPAT, 40);
    for (i = 0; i < n; i++) {
        char *dot = strrchr(names[i], '.');
        snprintf(a, sizeof a, "%s/%s", OLD_PDIR, names[i]);
        if (dot) *dot = 0;
        k = kf_read(a, fbuf, sizeof fbuf);
        if (k <= 0) continue;
        if (!pat_exists(names[i])) {
            char b[80];
            pat_path(b, sizeof b, names[i]);
            if (kf_write(b, fbuf, (uint32_t)k)) continue;    /* kept where it was */
        }
        kf_remove(a);
    }
}
