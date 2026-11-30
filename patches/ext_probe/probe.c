/* ext_probe: is the RAM after the app (0x95810-0x100000) really free?
 *
 * The app section is grown into that RAM (fwkit app_ext): this patch's code,
 * a 96 KB canary pattern and an end marker are loaded there by the flash
 * loader.  Every UI-loop tick (~30 ms) the probe re-reads:
 *   - the canary pattern (exact check: any foreign write shows up), and
 *   - the rest of the region up to 0x100000, which nothing loads: a checksum
 *     per 4 KB block taken on the first pass, compared on every later pass.
 * Read-only: the probe never writes outside its own variables, so if the
 * RAM turns out to be in use nothing gets corrupted by the test itself.
 *
 * Report: \EXTPROBE.TXT at the root of the card (USB-visible side), written
 * by the disk task each time the transport goes PLAY -> STOP (at most every
 * ~20 s), same file calls as diag_loop (always restores the current drive).
 *
 * Safety of the boot path: the two hooks live in normal code caves and only
 * call into the extension if the end marker is there.  If the loader did not
 * load the extension, the unit behaves as stock (and the report never
 * appears).
 *
 * Hooks: 0xa0fc (UI-loop task: jsr ui_repeat_tick) and 0xfa40 (disk task
 * dispatcher, default case: jsr dbg_printf for unknown message types; type
 * 0x45 is ours).  No conflict with gapless_repeat or wav_preview.
 */
#include "ghidra.h"

extern void FUN_00006fbc(void);                       /* ui_repeat_tick */
extern void dbg_printf(const char *fmt, ...);
extern u32  FUN_0000f76c(u32 type, void *data, u32 p3, u32 cb); /* msg to disk task */
extern s32  FUN_0001a660(const char *drive);
extern s32  FUN_0001a190(char *name_out);
extern s32  FUN_0001aea8(const char *dir);
extern s32  FUN_0001b13c(const char *name, u32 mode);
extern s32  FUN_0001b1ec(const char *name, u32 attr);
extern s32  FUN_0001b0a0(s32 fd, const void *buf, u32 len);
extern s32  FUN_0001b0ec(s32 fd);
extern u32  FUN_00091ffa(char *buf, const char *fmt, ...);   /* sprintf */

extern const u32 probe_pat_start[], probe_pat_end[];
extern const u32 ext_end_magic[], ext_end[];

#define PROBE_MSG    0x45                 /* disk task message type (unused: 2..9 are taken) */
#define UI_TP_STATE  MEM32(0x209204)      /* tp_status() of the current tick */
#define ZONE_END     0x100000u
#define BLK          0x1000u
#define PAT_WORD     0x5aa53cc3u
#define PAT_STEP     512                  /* words checked per tick (2 KB) */

/* ---- hooks: in caves, safe even when the extension is missing --------- */
__attribute__((section(".cave.probe.boot")))
static bool ext_present(void)
{
    return ext_end_magic[0] == 0x45585450 && ext_end_magic[1] == 0x524f4245
        && ext_end_magic[2] == (u32)ext_end_magic;
}

void probe_tick(void);
void probe_dump(void);

/* replaces `jsr ui_repeat_tick` at 0xa0fc */
__attribute__((section(".cave.probe.boot")))
void probe_tick_hook(void)
{
    FUN_00006fbc();
    if (ext_present()) probe_tick();
}

/* replaces `jsr dbg_printf` (unknown message type) at 0xfa40 */
__attribute__((section(".cave.probe.msg")))
void probe_unknown_msg(const char *fmt, u32 type)
{
    if (type == PROBE_MSG && ext_present()) { probe_dump(); return; }
    dbg_printf(fmt, type);
}

/* ---- extension code ------------------------------------------------------ */
/* Read-only zones, a checksum per 4 KB block on the first pass, compared on
 * every later pass:
 *   0  rest of app_ext up to 0x100000 (nothing loaded there)
 *   1  record buffer, slot 10, bytes 0x680000-0x740000: does anything (the
 *      DSP record path) write it while NOT recording?  -> loop cache room
 *   2  0x740000-0x800000, top of the 8 MB SDRAM, use unknown.  Read only
 *      after the first PLAY since power-on: if it were not RAM, the bus error
 *      would hit at PLAY, never at boot (update menu stays reachable). */
#define NZ 3
#define ZMAX 192
static const u32 z_beg[NZ] = { 0, 0x680000, 0x740000 };
static const u32 z_end[NZ] = { ZONE_END, 0x740000, 0x800000 };
static struct {
    u32 ticks, dumps, last_dump, last_play, played;
    u32 pat_pos, pat_passes, pat_bad, pat_bad_first, pat_got, pat_want, pat_tick, pat_tp;
    struct {
        u32 start, nblk, pos, passes, bad, first, tick, tp, srv;
        u32 sum[ZMAX];
        u8  bad_blk[ZMAX];
    } z[NZ];
} P;

static u32 block_sum(u32 a)
{
    u32 s = 0, x = 0;
    for (const volatile u32 *p = (const u32 *)a, *e = (const u32 *)(a + BLK); p < e; p++) {
        u32 v = *p;
        s += v;
        x = (x << 1 | x >> 31) ^ v;               /* order-sensitive too */
    }
    return s ^ x;
}

static void zone_step(u32 i)
{
    typeof(P.z[0]) *z = &P.z[i];
    if (!z->nblk) {
        z->start = i ? z_beg[i] : (((u32)ext_end + BLK - 1) & ~(BLK - 1));
        z->nblk = (z_end[i] - z->start) / BLK;
        if (z->nblk > ZMAX) z->nblk = ZMAX;
        if (!z->nblk) return;
    }
    u32 b = z->pos;
    u32 s = block_sum(z->start + b * BLK);
    if (!z->passes) z->sum[b] = s;
    else if (s != z->sum[b]) {
        if (!z->bad) { z->first = z->start + b * BLK; z->tick = P.ticks;
                       z->tp = UI_TP_STATE; z->srv = MEM32(0x2ebc84); }
        if (!z->bad_blk[b]) { z->bad_blk[b] = 1; z->bad++; }
        z->sum[b] = s;
    }
    if (++z->pos >= z->nblk) { z->pos = 0; z->passes++; }
}

void probe_tick(void)
{
    P.ticks++;

    /* canary pattern: PAT_STEP words per tick */
    u32 nw = probe_pat_end - probe_pat_start;
    for (u32 k = 0; k < PAT_STEP; k++) {
        u32 i = P.pat_pos;
        const volatile u32 *p = probe_pat_start + i;
        u32 want = (i & 255) ? PAT_WORD : (u32)p;
        u32 got = *p;
        if (got != want) {
            if (!P.pat_bad) {
                P.pat_bad_first = (u32)p; P.pat_got = got; P.pat_want = want;
                P.pat_tick = P.ticks; P.pat_tp = UI_TP_STATE;
            }
            P.pat_bad++;
        }
        if (++P.pat_pos >= nw) { P.pat_pos = 0; P.pat_passes++; }
    }

    u32 play = (UI_TP_STATE & 0xff) == 1;
    if (play) P.played = 1;
    zone_step(0);
    zone_step(1);
    if (P.played) zone_step(2);

    /* report on PLAY -> STOP, at most every ~20 s.  Not inside IMPORT/EXPORT
     * (screen handlers 0x62000-0x65fff): the report changes C:'s current
     * folder, which the importer relies on (\WAVE; FileErr 240300). */
    u32 h = MEM32(0x104e00);
    bool file_screen = h >= 0x62000 && h < 0x66000;
    if (P.last_play && !play && !file_screen && (!P.dumps || P.ticks - P.last_dump > 650)) {
        P.last_dump = P.ticks;
        FUN_0000f76c(PROBE_MSG, 0, 0, 0);
    }
    P.last_play = play;
}

/* ---- report (disk task) --------------------------------------------------- */
static char rep[1024];

static u32 add(u32 n, const char *fmt, u32 a, u32 b, u32 c, u32 d, u32 e)
{
    if (n > sizeof rep - 100) return n;
    FUN_00091ffa(rep + n, fmt, a, b, c, d, e);
    while (rep[n]) n++;
    return n;
}

void probe_dump(void)
{
    char drive[8];
    u32 n = 0;
    P.dumps++;
    n = add(n, "EXTPROBE v2 - DP-008EX: which RAM is free (read-only)\r\n", 0, 0, 0, 0, 0);
    n = add(n, "extension loaded: end marker at 0x%08X\r\n", (u32)ext_end_magic, 0, 0, 0, 0);
    n = add(n, "uptime ticks %d (~30 ms)  reports %d\r\n", P.ticks, P.dumps, 0, 0, 0);
    n = add(n, "pattern 0x%08X-0x%08X  passes %d  bad words %d\r\n",
            (u32)probe_pat_start, (u32)probe_pat_end, P.pat_passes, P.pat_bad, 0);
    if (P.pat_bad)
        n = add(n, "  first bad 0x%08X got 0x%08X want 0x%08X tick %d tp 0x%08X\r\n",
                P.pat_bad_first, P.pat_got, P.pat_want, P.pat_tick, P.pat_tp);
    static const char *const zname[NZ] = { "app_ext rest", "record buf (slot 10)", "top 0x740000+" };
    u32 dirty = P.pat_bad;
    for (u32 i = 0; i < NZ; i++) {
        typeof(P.z[0]) *z = &P.z[i];
        n = add(n, "zone %d %s 0x%08X-0x%08X passes %d", i, (u32)zname[i], z->start, z_end[i], z->passes);
        n = add(n, "  changed 4K blocks %d\r\n", z->bad, 0, 0, 0, 0);
        if (z->bad) {
            n = add(n, "  first 0x%08X tick %d tp 0x%08X srv 0x%08X\r\n", z->first, z->tick, z->tp, z->srv, 0);
            u32 shown = 0;
            for (u32 b = 0; b < z->nblk && shown < 24; b++)
                if (z->bad_blk[b]) { n = add(n, " %05X", z->start + b * BLK, 0, 0, 0, 0); shown++; }
            n = add(n, "\r\n", 0, 0, 0, 0, 0);
        }
        dirty |= z->bad;
    }
    n = add(n, "RESULT: %s\r\n", (u32)(dirty ? "some RAM is written (see zones)" :
                                   P.z[1].passes > 1 ? "nothing written so far" : "too early"), 0, 0, 0, 0);
    while (n < sizeof rep - 2) rep[n++] = ' ';      /* fixed size: overwrites old reports */
    rep[n++] = '\r'; rep[n++] = '\n';

    drive[0] = 0;
    if (FUN_0001a190(drive) < 0) drive[0] = 0;
    if (FUN_0001a660("C:") >= 0 && FUN_0001aea8("\\") >= 0) {
        s32 fd = FUN_0001b1ec("EXTPROBE.TXT", 2);
        if (fd < 0) fd = FUN_0001b13c("EXTPROBE.TXT", 0);
        if (fd >= 0) {
            FUN_0001b0a0(fd, rep, n);
            FUN_0001b0ec(fd);
        }
    }
    if (drive[0]) FUN_0001a660(drive);              /* ALWAYS restore the disk task's drive */
}

/* hooks */
__asm__(".section .at.0xa0fc,\"ax\"\n\tjsr probe_tick_hook\n\t.previous");
__asm__(".section .at.0xfa40,\"ax\"\n\tjsr probe_unknown_msg\n\t.previous");
