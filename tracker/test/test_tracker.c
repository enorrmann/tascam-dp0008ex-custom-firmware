/* PC test of the tracker library: view at several screen sizes, editing,
 * player timing.  Build: make -C tracker/test */
#include <stdio.h>
#include <string.h>
#include "tracker.h"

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
    CHECK(ed.hdr && ed.col == TRK_HDR_BPM);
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
        e2.col = TRK_HDR_BPM;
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
        CHECK(e2.col == TRK_HDR_BPM);
    }

    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
