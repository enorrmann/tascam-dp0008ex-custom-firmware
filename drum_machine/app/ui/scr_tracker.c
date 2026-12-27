/*
 * TRACK EDIT: the tracker library (../tracker) on the DP-008EX.
 *
 * One sequence holds every event; each event belongs to a tracker track
 * (not shown) and the header filter shows ALL events or one track's
 * (T1..T8).  Tracks are mono: one event per track on a step, and a new
 * note cuts the track's previous one (a chord's notes sound together).
 * Event columns: NOTE (C-4 = the sample's own pitch), INST, VEL, GATE in
 * ticks (6 per step; 00 "==" = held until the track's next event), CHD
 * chord set (.. = the note alone; 01..64 hex = sets 1..100: the note's key
 * plays a voiced chord, its octave moves it), PHR phrase (.. = none; style
 * 1..9 / variation 1..C: arpeggio, beat, rhythm, comping or strumming of
 * the note / chord over its GATE, on the beat grid).  With the cursor on
 * CHD / PHR the top line says what the value is (set name and notes,
 * phrase and its pattern).  Header: ALL|Tn, L length, T tempo, S swing
 * (50 straight .. 66 triplet .. 75), B bank.  A new event on a track takes
 * CHD / PHR from the track's previous event.
 *
 * INST = the sample's position in the kit (one flat list, 01..size, hex
 * on screen); any track can play any of them, with that sample's sound
 * settings.  The header field B1..Bn picks the bank the pads insert:
 * REC n = sample (bank-1)*8+n (same bank as the home screen).
 *
 * Controls on this screen:
 *   REC1..8        stopped: the bank's sample n on the cursor step (and play it): ALL = new
 *                  event on the first free track (or select the one with
 *                  that INST), Tn = track n's event gets that INST.
 *                  Playing with REC on: realtime record, the pad goes on
 *                  the step under the play head (current track: Tn, or
 *                  in ALL the first free one).  Playing, REC off: only plays.
 *   jog            move up / down (above step 00: header ALL|Tn / LEN / BPM)
 *   <<|  |>>       move between columns
 *   REC            edit mode on / off (toggle, REC key LED on when on):
 *                  jog = change the value (semitone / 1),
 *                  <<| |>> = change by octave / 0x10 / one step (6 ticks)
 *   F1 INS         empty line: insert the last event; else delete the event
 *   F2 TOOL        insert / delete step, copy / paste step, double the
 *                  length, clear: on every track in ALL (insert / delete
 *                  change the length), on the shown track in Tn
 *   F3 TRK         filter: ALL -> T1 -> ... -> T8 -> ALL
 *   F4 BNK         bank the pads insert: B1 -> B2 -> ... -> last -> B1
 *   TRACK EDIT     toggles between this list and the pattern menu (open,
 *                  new, duplicate, rename, delete; saved by themselves;
 *                  save to / load from /PATTERNS, shared with the JT-4000)
 *   HOME           back to home
 *   PLAY / STOP    start / stop (STOP also works from any other screen)
 */
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "tracker.h"
#include "patfile.h"
#include "audio.h"

static struct trk_song song;
static struct trk_player player;
static struct trk_editor ed;
static int edit_on;

static int clamp_pitch(int note)
{
    int p = note - TRK_NOTE_BASE;
    return p < -60 ? -60 : p > 60 ? 60 : p;
}

/* ---------------------------------------------------------------- */
/* INST k (1..size) -> kit sample k-1 */
static int inst_ok(int k) { return k >= 1 && k <= A.kit.size; }

/* audio context: tracker events -> engine events */
struct src_ctx { dm_emit_fn emit; void *ectx; };

static void trk_emit(void *c, uint32_t off, const struct trk_event *ev)
{
    struct src_ctx *x = c;
    struct dm_event d;
    if (!inst_ok(ev->inst))
        return;
    d.inst = (uint8_t)(ev->inst - 1);
    d.chan = (uint8_t)(ev->track + 1);          /* mono per tracker track */
    d.nocut = ev->poly;                         /* a chord's other notes */
    d.vel = ev->vel ? ev->vel : 1;
    d.pitch = (int8_t)clamp_pitch(ev->note);
    d.gate = ev->gate;
    x->emit(x->ectx, off, &d);
}

static void tracker_source(void *ctx, uint32_t frames, dm_emit_fn emit, void *ectx)
{
    struct src_ctx x;
    (void)ctx;
    x.emit = emit;
    x.ectx = ectx;
    trk_play_process(&player, frames, trk_emit, &x);
}

void tracker_init(void)
{
    trk_song_init(&song);
    trk_play_init(&player, &song, AUDIO_RATE);
    trk_edit_init(&ed, &song, &player);
    ed.inst_min = 1;
    ed.inst_max = DM_KIT_DEF;
    ed.banks = DM_KIT_DEF / DM_PADS;
    engine_set_source(tracker_source, 0);
}

struct trk_song *tracker_song(void) { return &song; }

/* 1 = it was playing (or about to start) and is stopped now */
int tracker_stop(void)
{
    if (!player.playing && player.req != 1) return 0;
    trk_play_stop(&player);
    return 1;
}

/* ---------------------------------------------------------------- */
static void lcd_text(void *ctx, int col, int row, const char *s, int inv)
{
    int x = col * FONT_W, y = row * FONT_H;
    (void)ctx;
    gfx_text(x, y, s);
    if (inv) gfx_invert(x, y, (int)strlen(s) * FONT_W, FONT_H);
}

static void rec_flush(void);

/* kit size and bank may have changed on other screens */
static void sync_kit(void)
{
    ed.inst_max = A.kit.size;
    ed.banks = A.kit.size / DM_PADS;
    if (A.bank >= ed.banks) A.bank = ed.banks - 1;
    ed.bank = A.bank;
}

void tracker_draw(void)
{
    sync_kit();
    rec_flush();
    struct trk_display d = { TEXT_COLS, TEXT_ROWS - 1, lcd_text, 0 };
    trk_view_draw(&ed, &d);
    gfx_softkeys("INS", "TOOL", "TRK", "BNK");
}

/* the edited step sounds while the sequencer is stopped, as the player
 * would play it: its gate (then the envelope's release) on its track's
 * mono channel, so a jog spin through notes does not pile up voices and a
 * gate / loop / wave sample does not hang on */
static void result(int r)
{
    if ((r & TRK_R_PREVIEW) && !player.playing && inst_ok(ed.pv.inst)) {
        uint32_t bpm = ed.song->bpm < 20 ? 20 : ed.song->bpm > 300 ? 300 : ed.song->bpm;
        uint32_t spb = ed.song->spb ? ed.song->spb : 1;
        uint32_t step = 44100u * 60u / bpm / spb;                 /* frames per step */
        uint32_t gate = step * (ed.pv.gate ? ed.pv.gate : TRK_TPS) / TRK_TPS;   /* tie: a step */
        uint8_t nt[4];
        int k, n = trk_chord_notes(&ed.pv, nt);                   /* the whole chord */
        for (k = 0; k < n; k++)
            engine_trigger_gate(ed.pv.inst - 1, ed.pv.vel, clamp_pitch(nt[k]), gate ? gate : 1,
                                (ed.pv_track + 1) | (k ? ENG_NOCUT : 0));
    }
}

static void input(int in)
{
    sync_kit();
    result(trk_edit_input(&ed, in));
    if (edit_on || ed.hdr || in == TRK_IN_TOGGLE)  /* only these change the pattern */
        app_mark_pattern();
    A.bank = ed.bank;                         /* header field B1..Bn */
    A.sel = A.bank * DM_PADS + A.sel % DM_PADS;
}

int tracker_rec_on(void) { return edit_on; }
/* (k2.1, OPTIMIZATIONS.md §0) what the tracker's screen shows that moves with no key: the step playing */
uint32_t tracker_live(void) { return ui_sig(ui_sig(UI_SIG0, player.playing), player.playing ? player.pos : 0); }

/* realtime record (REC on, playing): the pad sounds at once and goes on
 * the step NEAREST to what is heard (quantized), on the current track
 * (filter Tn, or in ALL the first free one / the one that already has this
 * INST); the cursor stays put.  A hit just before a step is written after
 * the player has passed that step, so it does not sound twice. */
static void rec_write(int step, int inst)
{
    int s0 = ed.step, t0 = ed.trk, h0 = ed.hdr, top = ed.top;
    ed.step = step;
    ed.hdr = 0;
    ed.trk = -1;
    trk_edit_put(&ed, inst);
    app_mark_pattern();
    ed.step = s0; ed.trk = t0; ed.hdr = h0; ed.top = top;
}

#define REC_PEND 16
static struct { int step, inst; } rec_pend[REC_PEND];
static int rec_npend;

/* pending early hits: write them once their step is no longer ahead */
static void rec_flush(void)
{
    int i, k = 0, cur = trk_play_step(&player);
    for (i = 0; i < rec_npend; i++) {
        if (cur >= 0 && cur == rec_pend[i].step) {          /* not passed yet: keep it */
            rec_pend[k++] = rec_pend[i];
            continue;
        }
        rec_write(rec_pend[i].step, rec_pend[i].inst);
    }
    rec_npend = k;
}

static void rec_realtime(int i)
{
    int ahead, step;
    engine_trigger(i, 110, 0);                    /* sound now, as played */
    step = trk_play_nearest(&player, audio_queued(), &ahead);
    if (step < 0) return;
    if (ahead && rec_npend < REC_PEND) {
        rec_pend[rec_npend].step = step;
        rec_pend[rec_npend].inst = i + 1;
        rec_npend++;
    } else {
        rec_write(step, i + 1);
    }
}

void tracker_pad(const struct panel_event *e)
{
    int i = A.bank * DM_PADS + (e->code - K_REC1);    /* kit sample 0.. */
    if (e->type == EV_PRESS) {
        int r;
        sync_kit();
        A.sel = i;
        A.dirty = 1;
        if (player.playing) {                         /* playing: REC on = record, off = just play */
            if (edit_on) rec_realtime(i);
            else engine_trigger(i, 110, 0);
            return;
        }
        r = trk_edit_put(&ed, i + 1);
        app_mark_pattern();
        if (r & TRK_R_PREVIEW) result(r);
        else engine_trigger(i, 110, 0);              /* cursor on the header: just play */
        A.dirty = 1;
    } else if (e->type == EV_RELEASE) {
        engine_note_off(i);
    }
}

/* ---------------------------------------------------------------- */
/* patterns of the project: PATTERNS/<name>.pat; SHARED_PDIR on the card's
 * root is common to every app (the JT-4000 keeps its patterns there) */
#define SHARED_PDIR "/PATTERNS"
static int pat_exists(const char *name)
{
    char p[DM_PATH_MAX];
    app_pattern_path(p, sizeof p, name);
    return dm_exists(p) != 0;
}

static void pat_dir(char *dst, size_t n)
{
    project_dir(dst, n, A.proj.name, "PATTERNS");
}

static void free_pat_name(char *buf)
{
    int i;
    for (i = 1; i < 10000; i++) {
        snprintf(buf, DM_NAME_MAX, "Pattern %d", i);
        if (!pat_exists(buf)) return;
    }
}

void tracker_pattern_menu(void)
{
    static const char *const items[] = { "Open pattern", "New pattern", "Duplicate", "Rename", "Delete",
                                         "Save to /PATTERNS", "Load /PATTERNS" };
    char t[24], name[DM_NAME_MAX], dir[DM_PATH_MAX], a[DM_PATH_MAX], b[DM_PATH_MAX];
    int sel;
    snprintf(t, sizeof t, "Pattern: %s", A.proj.pattern);
    sel = ui_menu_k(t, items, sizeof items / sizeof items[0], 0, K_TRACK_EDIT);   /* TRACK EDIT: back */
    pat_dir(dir, sizeof dir);
    switch (sel) {
    case 0:
        app_save_now();
        if (app_pick("Open pattern", dir, PAT_EXT, A.proj.pattern, name) >= 0)
            app_open_pattern(name);
        break;
    case 1: {
        uint16_t bpm = song.bpm;
        uint8_t spb = song.spb;
        free_pat_name(name);
        if (!app_ask_name("New pattern", name, sizeof name)) break;
        if (pat_exists(name)) { ui_message("Already exists", name, 0); break; }
        app_open_pattern(name);               /* saves the current one, makes the file */
        song.bpm = bpm;                       /* same tempo as the one before */
        song.spb = spb;
        break;
    }
    case 2:
        snprintf(name, sizeof name, "%.18s copy", A.proj.pattern);
        if (!app_ask_name("Duplicate as", name, sizeof name)) break;
        if (pat_exists(name)) { ui_message("Already exists", name, 0); break; }
        app_save_now();
        app_pattern_path(b, sizeof b, name);
        if (trkpat_save(b, &song)) { ui_message("Error", "could not save", name); break; }
        app_open_pattern(name);
        break;
    case 3:
        dm_strlcpy(name, A.proj.pattern, sizeof name);
        if (!app_ask_name("Rename pattern", name, sizeof name) || !strcmp(name, A.proj.pattern)) break;
        if (pat_exists(name)) { ui_message("Already exists", name, 0); break; }
        app_save_now();
        app_pattern_path(a, sizeof a, A.proj.pattern);
        app_pattern_path(b, sizeof b, name);
        if (dm_rename(a, b)) { ui_message("Error", "could not rename", 0); break; }
        dm_strlcpy(A.proj.pattern, name, sizeof A.proj.pattern);
        project_save(&A.proj);
        break;
    case 4: {
        char l[24];
        snprintf(l, sizeof l, "%.20s", A.proj.pattern);
        if (!ui_confirm("Delete pattern", l, "(file is deleted)")) break;
        app_pattern_path(a, sizeof a, A.proj.pattern);
        dm_remove(a);
        app_pattern_discard();                /* do not write it back */
        {
            char first[1][DM_NAME_MAX];
            if (dm_list(dir, PAT_EXT, first, 1)) dm_strlcpy(name, first[0], sizeof name);
            else free_pat_name(name);
        }
        app_open_pattern(name);
        break;
    }
    case 5:                                   /* the shared folder (the JT-4000's too, no project) */
        app_save_now();
        dm_mkdir(SHARED_PDIR);
        snprintf(a, sizeof a, "%s/%s%s", SHARED_PDIR, A.proj.pattern, PAT_EXT);
        if (dm_exists(a) && !ui_confirm("Overwrite", A.proj.pattern, "in " SHARED_PDIR)) break;
        if (trkpat_save(a, &song)) { ui_message("Error", "could not save", A.proj.pattern); break; }
        ui_message("Saved", A.proj.pattern, "in " SHARED_PDIR);
        break;
    case 6: {                                 /* a copy into the project's PATTERNS, then opened */
        static struct trk_song tmp;
        dm_mkdir(SHARED_PDIR);
        if (app_pick("Load /PATTERNS", SHARED_PDIR, PAT_EXT, A.proj.pattern, name) < 0) break;
        snprintf(a, sizeof a, "%s/%s%s", SHARED_PDIR, name, PAT_EXT);
        if (trkpat_load(a, &tmp)) { ui_message("Error", "could not read", name); break; }
        if (pat_exists(name) && !ui_confirm("Overwrite", name, "in the project")) break;
        app_save_now();
        app_pattern_path(b, sizeof b, name);
        if (trkpat_save(b, &tmp)) { ui_message("Error", "could not save", name); break; }
        app_pattern_discard();                /* (if it is the open one: not written back) */
        app_open_pattern(name);
        break;
    }
    }
}

/* F2 TOOL: step tools on every track (ALL) or the shown one (Tn) */
static void tools(void)
{
    static struct trk_ev clip[TRK_TRACKS];
    static uint16_t clip_mask;                   /* tracks copied */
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
        if (trk == TRK_ALL) {                    /* each copied track into the same track */
            for (t = 0; t < TRK_TRACKS; t++)
                if (clip_mask & (1u << t)) song.ev[ed.step][t] = clip[t];
        } else {                                 /* this track's copy, or the one track copied */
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
    app_mark_pattern();
}

void tracker_event(const struct panel_event *e)
{
    int n;
    if (e->code == K_REC && e->type != EV_JOG) {     /* REC: edit / record on-off */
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
    if (ui_pressed(e, K_F4)) {               /* BNK: next bank, after the last back to 1 */
        sync_kit();
        A.bank = (A.bank + 1) % ed.banks;
        A.sel = A.bank * DM_PADS + A.sel % DM_PADS;
        ed.bank = A.bank;
    }
    if (ui_pressed(e, K_F3))                 /* TRK: ALL, T1 .. T8, ALL */
        trk_edit_set_filter(&ed, ed.filter == TRK_ALL ? 0 :
                                 ed.filter + 1 < TRK_TRACKS ? ed.filter + 1 : TRK_ALL);
    if (ui_pressed(e, K_PLAY)) trk_play_start(&player);
    /* STOP: handled by app_common_event (stops, or silences when stopped) */
}
