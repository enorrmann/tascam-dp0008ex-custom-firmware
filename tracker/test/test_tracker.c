/* PC test of the tracker library: view at several screen sizes, editing,
 * player timing.  Build: make -C tracker/test */
#include <stdio.h>
#include <string.h>
#include "tracker.h"
#include "trk_phrase.h"

static char grid[32][TRK_MAX_COLS + 1], inv[32][TRK_MAX_COLS + 1];
static int gcols, grows;

static void text(void *ctx, int col, int row, const char *s, int iv)
{
    (void)ctx;
    for (; *s && col < gcols; s++, col++) {
        grid[row][col] = *s;
        if (iv) inv[row][col] = 1;
    }
}

static void show(struct trk_editor *ed, int cols, int rows)
{
    struct trk_display d = { cols, rows, text, 0 };
    int r, c;
    gcols = cols; grows = rows;
    memset(grid, ' ', sizeof grid);
    memset(inv, 0, sizeof inv);
    trk_view_draw(ed, &d);
    printf("+"); for (c = 0; c < cols; c++) printf("-"); printf("+  %dx%d\n", cols, rows);
    for (r = 0; r < rows; r++) {
        printf("|");
        for (c = 0; c < cols; c++) {
            if (inv[r][c] && (!c || !inv[r][c - 1])) printf("\033[7m");
            putchar(grid[r][c]);
            if (inv[r][c] && (c == cols - 1 || !inv[r][c + 1])) printf("\033[0m");
        }
        printf("|\n");
    }
    printf("+"); for (c = 0; c < cols; c++) printf("-"); printf("+\n");
}

static int nev, fails;
static uint32_t ev_frame[512];
static struct trk_event evs[512];
static uint32_t block_base;

static void emit(void *ctx, uint32_t off, const struct trk_event *ev)
{
    (void)ctx;
    if (nev < 512) { ev_frame[nev] = block_base + off; evs[nev] = *ev; nev++; }
}

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* play song q for n frames from the start (256-frame blocks), events in evs */
static void run_song(struct trk_song *q, uint32_t n)
{
    static struct trk_player rp;
    trk_play_init(&rp, q, 44100);
    trk_play_start(&rp);
    nev = 0;
    for (block_base = 0; block_base < n; block_base += 256)
        trk_play_process(&rp, 256, emit, 0);
}

static void test_phrases(void)
{
    static struct trk_song q;
    struct trk_ev *e;
    uint8_t nt[4];
    int i, k, ok;
    /* every phrase has a definition; patterns 3, 4 or 16 slots */
    for (ok = 1, i = 1; i <= TRK_PHR_STYLES; i++)
        for (k = 1; k <= TRK_PHR_VARS; k++) {
            struct trk_phr_def d;
            if (!trk_phr_def((uint8_t)(i << 4 | k), &d)) ok = 0;
            else if (d.kind == TRK_PK_PAT && d.plen != 3 && d.plen != 4 && d.plen != 16) ok = 0;
        }
    CHECK(ok && !trk_phr_valid(0x1d) && !trk_phr_valid(0xa1) && trk_phr_step(0, 1, 0) == 0x11 &&
          trk_phr_step(0x1c, 1, 0) == 0x21 && trk_phr_step(0x11, -1, 0) == 0 && trk_phr_step(0x9c, 1, 1) == 0x9c);
    /* chord set 1 (Pop), key C at C-4 and D at C-5: voiced as listed */
    trk_song_init(&q);
    e = &q.ev[0][0];
    e->note = 48; e->inst = 1; e->vel = 100; e->gate = 6; e->chord = 1;
    CHECK(trk_chord_notes(e, nt) == 4 && nt[0] == 48 && nt[1] == 55 && nt[2] == 62 && nt[3] == 64);
    e->note = 62;
    CHECK(trk_chord_notes(e, nt) == 4 && nt[0] == 62 && nt[1] == 69 && nt[2] == 72 && nt[3] == 77);
    e->note = 48;
    run_song(&q, 2000);
    CHECK(nev == 4 && ev_frame[0] == 0 && ev_frame[3] == 0 && !evs[0].poly && evs[1].poly && evs[3].poly &&
          !evs[0].chord && evs[1].chord && evs[3].chord && evs[0].note == 48 && evs[3].note == 64);
    /* arpeggio in 16ths, up: one note per step, ascending; GATE 00: each
     * hit up to the next one (less 1/16 of it) */
    e->phr = 0x21; e->gate = 0;
    run_song(&q, 22000);
    CHECK(nev == 4 && evs[0].note == 48 && evs[1].note == 55 && evs[2].note == 62 && evs[3].note == 64 &&
          ev_frame[1] == 5512 && ev_frame[3] == 16537 && !evs[1].poly && evs[0].vel == 100 && evs[1].vel == 75 &&
          evs[0].gate == 5167);
    /* GATE with a phrase: each hit's length (half a step), at most up to the next hit */
    e->gate = TRK_TPS / 2;
    run_song(&q, 22000);
    CHECK(nev == 4 && evs[0].gate == 2756 && evs[3].gate == 2756);
    e->gate = 4 * TRK_TPS;
    run_song(&q, 22000);
    CHECK(nev == 4 && evs[0].gate == 5167);
    /* up 2 octaves: the chord, then the chord an octave up */
    e->phr = 0x26; e->gate = 0;
    run_song(&q, 42000);
    CHECK(nev == 8 && evs[4].note == 60 && evs[7].note == 76);
    /* strum down, whole bar: the 4 notes 12 ms apart, low to high */
    e->phr = 0x81; e->gate = 16 * TRK_TPS;
    run_song(&q, 3000);
    CHECK(nev == 4 && ev_frame[1] == 529 && ev_frame[3] == 1587 && evs[1].poly && !evs[1].chord && !evs[3].chord &&
          evs[0].note == 48 && evs[3].note == 64);   /* later notes: not chord (not the same instant) */
    /* the phrase runs up to the track's next event, which replaces it */
    trk_song_init(&q);
    q.ev[0][0].note = 48; q.ev[0][0].inst = 1; q.ev[0][0].vel = 100; q.ev[0][0].gate = 1; q.ev[0][0].phr = 0x36;
    q.ev[3][0].note = 50; q.ev[3][0].inst = 2; q.ev[3][0].vel = 100; q.ev[3][0].gate = TRK_TPS;
    run_song(&q, 22000);
    CHECK(nev == 4 && evs[0].inst == 1 && evs[2].inst == 1 && ev_frame[2] == 11025 && evs[0].gate == 918 &&
          evs[3].inst == 2 && ev_frame[3] == 16537);
    /* locked to the beat: an event on step 1 with 1/4 beats first sounds on step 4 */
    trk_song_init(&q);
    e = &q.ev[1][0];
    e->note = 48; e->inst = 1; e->vel = 100; e->gate = 8 * TRK_TPS; e->phr = 0x34;
    run_song(&q, 44100);
    CHECK(nev == 2 && ev_frame[0] == 22050 && ev_frame[1] == 44100 - 22050 + 22050 - 0);
    /* tie: gate 00 lasts up to the track's next event */
    trk_song_init(&q);
    q.ev[0][0].note = 48; q.ev[0][0].inst = 1; q.ev[0][0].gate = 0;
    q.ev[4][0].note = 50; q.ev[4][0].inst = 1;
    run_song(&q, 1000);
    CHECK(nev == 1 && evs[0].gate == 5512 * 4);
    /* swing 66: step 1 comes 32% of a step late */
    trk_song_init(&q);
    q.swing = 66;
    q.ev[1][0].note = 48; q.ev[1][0].inst = 1;
    q.ev[2][0].note = 48; q.ev[2][0].inst = 1;
    run_song(&q, 12000);
    CHECK(nev == 2 && ev_frame[0] >= 5512 + 1760 && ev_frame[0] <= 5512 + 1767 && ev_frame[1] == 11025);
    printf("phrases: chords, arpeggio, strum, beat grid, tie, swing ok\n");

    /* tools: double, insert / delete (all, one track), clear */
    trk_song_init(&q);
    q.length = 8;
    q.ev[0][0].note = 48; q.ev[3][1].note = 50;
    CHECK(trk_song_double(&q) && q.length == 16 && q.ev[8][0].note == 48 && q.ev[11][1].note == 50);
    trk_song_insert_step(&q, 0, TRK_ALL);
    CHECK(q.length == 17 && q.ev[0][0].note == TRK_NOTE_EMPTY && q.ev[1][0].note == 48 && q.ev[4][1].note == 50);
    trk_song_delete_step(&q, 0, TRK_ALL);
    CHECK(q.length == 16 && q.ev[0][0].note == 48);
    trk_song_insert_step(&q, 0, 1);
    CHECK(q.length == 16 && q.ev[0][0].note == 48 && q.ev[4][1].note == 50 && q.ev[3][1].note == TRK_NOTE_EMPTY);
    trk_song_clear(&q, 0);
    CHECK(q.ev[0][0].note == TRK_NOTE_EMPTY && q.ev[4][1].note == 50);
    q.length = 40;
    CHECK(!trk_song_double(&q));
    /* a new event on a chord track keeps its chord and phrase */
    {
        static struct trk_editor e3;
        trk_song_init(&q);
        trk_edit_init(&e3, &q, 0);
        trk_edit_set_filter(&e3, 2);
        q.ev[0][2].note = 48; q.ev[0][2].inst = 1; q.ev[0][2].chord = 7; q.ev[0][2].phr = 0x45;
        e3.step = 4; e3.trk = -1;
        trk_edit_put(&e3, 3);
        CHECK(q.ev[4][2].chord == 7 && q.ev[4][2].phr == 0x45 && q.ev[4][2].inst == 3);
        trk_edit_set_filter(&e3, 3);
        e3.step = 4; e3.trk = -1;
        trk_edit_put(&e3, 3);
        CHECK(q.ev[4][3].chord == 0 && q.ev[4][3].phr == 0);
        e3.col = TRK_COL_CHORD;
        show(&e3, 21, 4);
        e3.trk = 3; e3.col = TRK_COL_PHR;
        q.ev[4][3].phr = 0x93;
        show(&e3, 21, 4);
        CHECK(!memcmp(grid[0], "StrR D-p.p-D-D-p.p-D-", 21));
        e3.trk = 3; e3.col = TRK_COL_CHORD; q.ev[4][3].chord = 1;
        show(&e3, 21, 4);
        CHECK(!memcmp(grid[0], "1 Pop", 5) && !memcmp(grid[0] + 14, "C G D E", 7));
    }
    printf("tools ok\n");
}

int main(void)
{
    static struct trk_song s;
    static struct trk_player p;
    static struct trk_editor ed;
    int i, r;

    trk_song_init(&s);
    trk_play_init(&p, &s, 44100);
    trk_edit_init(&ed, &s, &p);
    ed.inst_min = 1; ed.inst_max = 128;                 /* like the DP-008EX kit */

    /* ALL view: pad 1 (inst 1) on every beat, pad 2 on step 4 too */
    for (i = 0; i < 16; i += 4) { ed.step = i; ed.trk = -1; r = trk_edit_put(&ed, 1); }
    CHECK(s.ev[4][0].note == 48 && s.ev[4][0].inst == 1 && (r & TRK_R_PREVIEW) && ed.pv.inst == 1);
    ed.step = 4; r = trk_edit_put(&ed, 2);              /* first free track: 2 */
    CHECK(s.ev[4][1].inst == 2 && ed.trk == 1 && ed.pv_track == 1);
    ed.step = 4; r = trk_edit_put(&ed, 1);              /* inst 1 already there: selected */
    CHECK(ed.trk == 0 && s.ev[4][2].note == TRK_NOTE_EMPTY);
    /* cursor walks the lines: 4/a -> 4/b -> 5/empty */
    trk_edit_input(&ed, TRK_IN_DOWN); CHECK(ed.step == 4 && ed.trk == 1);
    trk_edit_input(&ed, TRK_IN_DOWN); CHECK(ed.step == 5 && ed.trk == -1);
    trk_edit_input(&ed, TRK_IN_UP);   CHECK(ed.step == 4 && ed.trk == 1);
    /* empty line: INC inserts the last event on the first free track */
    ed.step = 2; ed.trk = -1; ed.col = TRK_COL_NOTE;
    r = trk_edit_input(&ed, TRK_IN_INC);
    CHECK(s.ev[2][0].note == 48 && s.ev[2][0].inst == 1 && ed.trk == 0 && (r & TRK_R_PREVIEW));
    trk_edit_input(&ed, TRK_IN_INC_BIG);                 /* C-5 */
    trk_edit_input(&ed, TRK_IN_INC);                     /* C#5 */
    CHECK(s.ev[2][0].note == 61 && ed.pv.note == 61);
    ed.col = TRK_COL_INST;
    trk_edit_input(&ed, TRK_IN_INC_BIG); trk_edit_input(&ed, TRK_IN_INC);
    CHECK(s.ev[2][0].inst == 0x12);
    for (i = 0; i < 40; i++) trk_edit_input(&ed, TRK_IN_DEC);
    CHECK(s.ev[2][0].inst == 1);                         /* clamps to inst_min */
    trk_edit_input(&ed, TRK_IN_INC_BIG);                 /* 0x11 */
    ed.col = TRK_COL_VEL;
    trk_edit_input(&ed, TRK_IN_DEC_BIG);
    CHECK(s.ev[2][0].vel == 0x54);
    ed.col = TRK_COL_GATE;
    trk_edit_input(&ed, TRK_IN_INC_BIG);
    trk_edit_input(&ed, TRK_IN_INC);
    CHECK(s.ev[2][0].gate == 2 * TRK_TPS + 1);
    for (i = 0; i < 20; i++) trk_edit_input(&ed, TRK_IN_DEC);
    CHECK(s.ev[2][0].gate == 0);                         /* 00 = tie (until the next event) */
    trk_edit_input(&ed, TRK_IN_INC);
    CHECK(s.ev[2][0].gate == 1);
    trk_edit_input(&ed, TRK_IN_INC_BIG); trk_edit_input(&ed, TRK_IN_INC_BIG);   /* 13 */
    /* delete + re-insert with TOGGLE */
    ed.step = 6; ed.trk = -1;
    trk_edit_input(&ed, TRK_IN_TOGGLE);
    CHECK(s.ev[6][0].note == 61 && s.ev[6][0].inst == 0x11 && s.ev[6][0].gate == 13 && ed.trk == 0);
    trk_edit_input(&ed, TRK_IN_TOGGLE);
    CHECK(s.ev[6][0].note == TRK_NOTE_EMPTY && ed.trk == -1);
    /* delete one of two events on a step: cursor goes to the other */
    ed.step = 4; ed.trk = 0;
    trk_edit_input(&ed, TRK_IN_TOGGLE);
    CHECK(s.ev[4][0].note == TRK_NOTE_EMPTY && ed.trk == 1);
    ed.step = 4; ed.trk = -1; trk_edit_put(&ed, 1);       /* back on track 1 */
    CHECK(s.ev[4][0].inst == 1);
    /* filter T3: pads write track 3's event; the same inst can be on 2 tracks */
    trk_edit_set_filter(&ed, 2);
    ed.step = 4; ed.trk = -1;
    r = trk_edit_put(&ed, 1);
    CHECK(s.ev[4][2].inst == 1 && ed.trk == 2 && ed.pv_track == 2);
    r = trk_edit_put(&ed, 7);                            /* replaces the inst, same track */
    CHECK(s.ev[4][2].inst == 7 && s.ev[4][2].note == 48);
    ed.step = 5; ed.trk = -1; trk_edit_put(&ed, 1);
    CHECK(s.ev[5][2].inst == 1);
    show(&ed, 21, 7);
    /* header: filter back to ALL, LEN */
    ed.step = 0; ed.trk = -1; ed.col = TRK_COL_GATE;
    trk_edit_input(&ed, TRK_IN_UP);
    CHECK(ed.hdr && ed.col == TRK_HDR_SWING);
    trk_edit_input(&ed, TRK_IN_LEFT);
    trk_edit_input(&ed, TRK_IN_LEFT);
    trk_edit_input(&ed, TRK_IN_INC_BIG);
    CHECK(s.length == 24);
    trk_edit_input(&ed, TRK_IN_DEC_BIG);
    trk_edit_input(&ed, TRK_IN_LEFT);
    for (i = 0; i < 5; i++) trk_edit_input(&ed, TRK_IN_DEC);
    CHECK(ed.filter == TRK_ALL);
    ed.hdr = 0; ed.step = 4; ed.trk = 2; ed.col = TRK_COL_INST;

    show(&ed, 21, 7);         /* DP-008EX: 21x8 cells, last row = soft keys */
    show(&ed, 13, 5);         /* tiny */
    show(&ed, 40, 22);        /* bigger screen */
    ed.step = 15; ed.trk = -1; show(&ed, 21, 7);         /* scrolled */

    /* player: 120 BPM, 4 steps per beat -> 5512.5 frames per step */
    trk_play_start(&p);
    for (block_base = 0; block_base < 44100 * 2; block_base += 256)
        trk_play_process(&p, 256, emit, 0);
    {
        int k = 0, n0 = 0, n1 = 0, n2 = 0;
        for (i = 0; i < nev && ev_frame[i] < 88200; i++) {     /* steps 0..15 */
            n0 += evs[i].track == 0;
            n1 += evs[i].track == 1;
            n2 += evs[i].track == 2;
            if (i && ev_frame[i] < ev_frame[i - 1]) k++;
            CHECK(evs[i].gate >= 1);
        }
        CHECK(ev_frame[0] == 0 && evs[0].track == 0 && evs[0].inst == 1);
        CHECK(k == 0);                                   /* time order */
        CHECK(n0 == 5 && n1 == 1 && n2 == 2);            /* T1: 0,2,4,8,12  T2: 4  T3: 4,5 */
        for (i = 0; i < nev; i++)
            if (evs[i].track == 0 && evs[i].note == 61) {
                CHECK(ev_frame[i] == 11025);             /* step 2 = 2 * 5512.5 */
                CHECK(evs[i].gate == 5512 * 13 / TRK_TPS && evs[i].inst == 0x11);
            }
        printf("events %d: T1 %d T2 %d T3 %d\n", nev, n0, n1, n2);
    }
    CHECK(trk_play_step(&p) >= 0);
    s.mute = 1;                                          /* mute track 1 */
    nev = 0;
    trk_play_start(&p);
    trk_play_process(&p, 256, emit, 0);
    CHECK(nev == 0);                                     /* step 0 only had track 1 */
    s.mute = 0;
    trk_play_stop(&p);
    nev = 0;
    trk_play_process(&p, 256, emit, 0);
    CHECK(nev == 0 && !p.playing);
    CHECK(trk_play_step(&p) == -1);

    /* nearest step for realtime recording: 120 BPM, 4 spb -> 5512.5 frames/step */
    {
        static struct trk_song q;
        static struct trk_player qp;
        int ah;
        trk_song_init(&q);
        trk_play_init(&qp, &q, 44100);
        CHECK(trk_play_nearest(&qp, 0, &ah) == -1);
        trk_play_start(&qp);
        trk_play_process(&qp, 1000, emit, 0);          /* 1000 frames into step 0 */
        CHECK(trk_play_nearest(&qp, 0, &ah) == 0 && !ah);
        trk_play_process(&qp, 2000, emit, 0);          /* 3000: past half -> step 1, not played yet */
        CHECK(trk_play_nearest(&qp, 0, &ah) == 1 && ah);
        CHECK(trk_play_nearest(&qp, 500, &ah) == 0 && !ah);   /* heard 500 frames later: 2500 */
        trk_play_process(&qp, 3000, emit, 0);          /* 6000: step 1, 487 in */
        CHECK(trk_play_nearest(&qp, 0, &ah) == 1 && !ah);
        CHECK(trk_play_nearest(&qp, 600, &ah) == 1 && !ah);   /* 5400: nearer step 1 (played) */
        CHECK(trk_play_nearest(&qp, 3000, &ah) == 1 && !ah);  /* 3000 heard: step 1 */
        CHECK(trk_play_nearest(&qp, 4000, &ah) == 0 && !ah);  /* 2000 heard: step 0 */
        for (i = 0; i < 15; i++) trk_play_process(&qp, 5512, emit, 0);
        r = trk_play_nearest(&qp, 0, &ah);             /* near the loop end: wraps to 0 */
        CHECK(r == 15 || r == 0);
        printf("nearest: ok (%d)\n", r);
    }

    /* bank field (host option) */
    {
        struct trk_editor e2;
        trk_edit_init(&e2, &s, 0);
        show(&e2, 21, 4);
        CHECK(memcmp(grid[0] + 16, " B", 2) != 0);       /* no field without banks */
        e2.banks = 8;
        e2.hdr = 1;
        e2.col = TRK_HDR_SWING;
        trk_edit_input(&e2, TRK_IN_RIGHT);
        CHECK(e2.col == TRK_HDR_BANK);
        trk_edit_input(&e2, TRK_IN_INC);
        trk_edit_input(&e2, TRK_IN_INC);
        CHECK(e2.bank == 2);
        for (i = 0; i < 20; i++) trk_edit_input(&e2, TRK_IN_INC);
        CHECK(e2.bank == 7);
        show(&e2, 21, 4);
        CHECK(!memcmp(grid[0] + 16, " B8", 3) && inv[0][17] && inv[0][18] && !inv[0][16]);
        e2.banks = 0;                                    /* field gone: cursor moves back */
        trk_edit_input(&e2, TRK_IN_INC);
        CHECK(e2.col == TRK_HDR_SWING);
    }

    test_phrases();
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
