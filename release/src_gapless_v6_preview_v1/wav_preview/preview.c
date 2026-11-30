/* wav_preview: PLAY/STOP preview of a WAV in the IMPORT TRACK file list.
 *
 * F3 on the IMPORT TRACK list (BACK / NEXT screen) plays the selected file;
 * F3 again (or STOP, BACK, NEXT, HOME, moving the cursor) stops it.  The F3
 * label shows a play triangle (icon 0xa9) or STOP (icon 0xcc).
 *
 * Audio path: the firmware's CD-player playback engine, which is still in
 * the DP-008EX app (transport cmd 0x12 -> MTR server cmd 0x1b, server mode
 * 0x600, stereo interleaved ring in buffer slot 8, DSP descriptor branch for
 * 0x600 in FUN_00031298).  The CD "source" is a table of function pointers
 * (0x100684..0x100694) whose reads end up in the disk task (message type 8).
 * While a preview runs those pointers serve the WAV file instead: the disk
 * task reads \WAVE\<file> from the card (same helpers the importer uses:
 * FUN_000105a8 / FUN_000104b4 / FUN_00010488) straight into the ring, with
 * the WAV's sample bytes untouched (16-bit stereo WAV == CD-DA frame layout;
 * mono is duplicated to both channels).  The import list only offers
 * 44.1 kHz 16-bit mono/stereo files (FUN_0001677c), so no conversion.
 *
 * Contexts:
 *   UI task      pv_key / pv_jog / pv_msg / pv_list_tail: only set requests
 *                and draw the F3 label (same calls as FUN_0007e0f4).
 *   tick         pv_status (replaces tp_status in ui_repeat_tick, 0x710c):
 *                runs every transport command of the preview, in order.
 *   MTR server   pv_srv_*: CD-source wrappers, pass through when idle.
 *   disk task    pv_disk8: file I/O; always restores the current drive.
 *
 * Not combinable with patches/diag_loop (both hook 0x710c and 0x10066c).
 */
#include "ghidra.h"

/* ---- firmware --------------------------------------------------------- */
extern u32  FUN_0002f170(void);                     /* tp_status (runs the state machine) */
extern u32  FUN_0002e768(void);                     /* tp_play (direct, no wrappers) */
extern u32  FUN_0002de54(void);                     /* tp_position */
extern u32  (*DAT_00100940)(void);                  /* -> tp_stop */
extern u32  (*DAT_0010093c)(u32 pos);               /* -> tp_locate */
extern u32  (*DAT_001009b0)(u32 track);             /* -> tp_cdplay  (FUN_0002dea0, cmd 0x12) */
extern u32  (*DAT_001009b4)(void);                  /* -> tp_cdplay_end (FUN_0002de74, cmd 0x13) */

extern u32  FUN_00015834(void);                     /* CD: total length (frames) */
extern u32  FUN_000156dc(u32 track);                /* CD: start of track (frames) */
extern void FUN_000157d8(u32 track, u32 frames, u32 cb); /* CD: open + read (msg 8/1) */
extern void FUN_000157ac(u32 frames, u32 cb);       /* CD: read more     (msg 8/2) */
extern u32  FUN_00015780(char *msg);                /* disk task: msg type 8 handler */
extern u32  FUN_0000f76c(u32 type, void *data, u32 p3, u32 cb); /* msg to disk task */

extern s32  FUN_000105a8(const char *dir);          /* select C:, chdir "\", chdir dir */
extern s32  FUN_000104b4(const char *name, u32 *size); /* select C:, find + open in cwd */
extern s32  FUN_00010488(s32 fd, void *buf, u32 len);  /* select C:, read */
extern s32  FUN_00010454(s32 fd, u32 off);          /* select C:, seek (absolute) */
extern s32  FUN_00010428(s32 fd);                   /* select C:, close */
extern s32  FUN_0001a660(const char *drive);        /* select current drive */
extern s32  FUN_0001a190(char *name_out);           /* name of the current drive */

extern void FUN_00064adc(u32 key);                  /* stock list key handler */
extern u32  FUN_00063a58(void);                     /* stock list jog handler */
extern u32  FUN_00064b64(void *msg);                /* stock list message handler */
extern void FUN_00062abc(void);                     /* draw list rows */
extern void FUN_00062b44(void);                     /* draw cursor + scroll bar */
extern void FUN_000489a0(u32 font);                 /* select font (0xb = soft-key icons) */
extern u32  FUN_0008950c(u32 x, u32 y, u32 glyph);  /* draw glyph (as FUN_0007e0f4) */
extern void FUN_00089208(u32 x0, u32 y0, u32 x1, u32 y1, u32 color); /* fill rect */
extern void FUN_00079a9c(u32 code, u32 arg);        /* post UI message {1, 2, code, arg} */
extern u32  FUN_00091ffa(char *buf, const char *fmt, ...);   /* sprintf */
extern s32  FUN_0001b13c(const char *name, u32 mode);/* open existing */
extern s32  FUN_0001b1ec(const char *name, u32 attr);/* create (C:) */
extern s32  FUN_0001b0a0(s32 fd, const void *buf, u32 len); /* write */
extern s32  FUN_0001b0ec(s32 fd);                   /* close */

#define LIST_HANDLER    0x00064b8cu                 /* screen handler of the import list */
#define CUR_HANDLER     MEM32(0x104e00)             /* current screen handler (FUN_00077c78) */
#define LIST_TOP        MEM32(0x2f5980)             /* first visible row */
#define LIST_CUR        MEM32(0x2f5984)             /* cursor row on screen */
#define LIST_COUNT      MEM16(0x2f64a8)             /* number of files */
#define LIST_ENTRY(i)   (0x2f59a0u + (i) * 0x1c)    /* name[16], +0x10 data bytes,
                                                       +0x14 bytes/sample, +0x18 channels */
#define TP_PHASE        MEM32(0x2eb8ac)             /* 0 = no transport command pending */
#define RING_BASE       MEM32(0x225fd0)             /* set by FUN_00015808 (0x10068c) */
#define RING_LAST       MEM32(0x225fd4)
#define RING_FRAMES     MEM32(0x225fcc)
#define SLOT8_START     MEM32(0x100a58 + 8 * 16 + 4)
#define SLOT8_END       MEM32(0x100a58 + 8 * 16 + 8)

#define KEY_F3     2
#define KEY_STOP   0x0f
#define ICON_PLAY  0xa9
#define ICON_STOP  0xcc
#define PV_MSG     0x5a            /* our UI message code (redraw the F3 label) */

/* ---- state (one object: no gaps of stale cave bytes between variables) -- */
enum { REQ_NONE, REQ_START, REQ_STOP };
enum { ST_IDLE, ST_WAIT_MODE, ST_PLAYING, ST_STOPPING, ST_WAIT_END };

static struct {
    u32 frames;            /* WAV length in frames (server end position) */
    u32 saved_pos;         /* song position to return to */
    s32 fd;                /* disk task: open file, -1 none */
    u32 wpos;              /* disk task: frames written to the ring */
    u32 left;              /* disk task: data bytes left in the file */
    u16 ticks;
    volatile u8 req;       /* written by the UI, consumed by the tick */
    volatile u8 state;     /* written by the tick only */
    volatile u8 src;       /* 1: the CD source pointers serve the WAV */
    volatile u8 busy;      /* tick re-entrancy guard */
    u8  seen_play;
    u8  ch;                /* disk task: channels of the open file */
    char name[16];         /* file in \WAVE, copied from the list entry */
} pv = { .fd = -1 };

#define pv_req       pv.req
#define pv_state     pv.state
#define pv_src       pv.src
#define pv_busy      pv.busy
#define pv_seen_play pv.seen_play
#define pv_ticks     pv.ticks
#define pv_frames    pv.frames
#define pv_saved_pos pv.saved_pos
#define pv_name      pv.name
#define pv_fd        pv.fd
#define pv_wpos      pv.wpos
#define pv_left      pv.left
#define pv_ch        pv.ch

/* ---- on-device log (RAM), written to \PVDIAG.TXT when leaving the list -- */
#define NLOG 24
static struct {
    u32 n;                 /* pv_status calls (proves the tick runs) */
    u32 i;                 /* events logged (ring index) */
    struct { u32 t, a, b; char c; } ev[NLOG];
} lg;

static void pv_log(char c, u32 a, u32 b)
{
    u32 k = lg.i++ % NLOG;
    lg.ev[k].t = lg.n; lg.ev[k].c = c; lg.ev[k].a = a; lg.ev[k].b = b;
}
static void pv_disk_msg(u8 type, u32 frames, u32 cb);

/* =======================================================================
 * UI task
 * ======================================================================= */
static bool pv_shows_stop(void)
{
    if (pv_req == REQ_START) return true;
    if (pv_req == REQ_STOP) return false;
    return pv_state == ST_WAIT_MODE || pv_state == ST_PLAYING;
}

/* F3 label, same sequence as the firmware's soft keys (FUN_0007e0f4) */
static void pv_icon(void)
{
    FUN_00089208(0x41, 0x37, 0x5e, 0x3f, 0);
    FUN_000489a0(0xb);
    FUN_0008950c(0x41, 0x37, pv_shows_stop() ? ICON_STOP : ICON_PLAY);
    FUN_000489a0(2);
}

static void pv_request_stop(void)
{
    if (pv_req == REQ_START) pv_req = REQ_NONE;          /* not started yet */
    else if (pv_state == ST_WAIT_MODE || pv_state == ST_PLAYING) pv_req = REQ_STOP;
}

static void pv_request_start(void)
{
    if (pv_state != ST_IDLE || pv_req != REQ_NONE) { pv_log('r', 1, pv_state << 8 | pv_req); return; }
    u32 n = LIST_COUNT;
    u32 idx = (LIST_TOP + LIST_CUR) & 0xff;               /* as FUN_000649a0 */
    if (!n || idx >= n) { pv_log('r', 2, n << 16 | idx); return; }
    u32 e = LIST_ENTRY(idx);
    u32 bytes = MEM32(e + 0x10), bps = MEM32(e + 0x14), ch = MEM8(e + 0x18);
    if (bps != 2 || (ch != 1 && ch != 2)) { pv_log('r', 3, bps << 8 | ch); return; }
    u32 frames = bytes / (2 * ch);
    u32 i;
    for (i = 0; i < 15 && MEM8(e + i); i++) pv_name[i] = MEM8(e + i);
    pv_name[i] = 0;
    if (!frames || !i) { pv_log('r', 4, bytes); return; }
    pv_frames = frames;
    pv_req = REQ_START;
    pv_log('R', idx << 8 | ch, frames);
}

/* replaces `move.l (4,a2),-(sp) / bsr FUN_00064adc` in FUN_00064b18 */
void pv_key(u32 key)
{
    pv_log('K', key, pv_state << 8 | pv_req);
    if (key == KEY_F3) {
        if (pv_shows_stop()) pv_request_stop();
        else pv_request_start();
        pv_icon();
        return;
    }
    if (key == KEY_STOP) {
        if (pv_shows_stop()) { pv_request_stop(); pv_icon(); }
        return;
    }
    if (key == 0 || key == 1 || key == 0xe) pv_request_stop();  /* BACK / NEXT / HOME */
    /* report only when leaving IMPORT (BACK / HOME), never on NEXT: nothing
     * of ours may touch the card between NEXT and EXEC (FileErr 240300 hunt) */
    if ((key == 0 || key == 0xe) && lg.i) pv_disk_msg('D', 0, 0);
    FUN_00064adc(key);
}

/* replaces the jog call to FUN_00063a58 in FUN_00064b18 */
void pv_jog(void)
{
    pv_request_stop();
    FUN_00063a58();
    pv_icon();                         /* the list redraw clears the F3 label */
}

/* replaces `bsr FUN_00064b64` (type-1 messages) in FUN_00064b8c */
u32 pv_msg(u8 *m)
{
    if (MEM16((u32)m) == 2 && m[4] == PV_MSG) { pv_icon(); return 0; }
    return FUN_00064b64(m);
}

/* end of FUN_000645b0 (list drawn): rows, cursor, then our F3 label */
void pv_list_drawn(void)
{
    FUN_00062abc();
    FUN_00062b44();
    pv_icon();
}

/* =======================================================================
 * tick (ui_repeat_tick, 0x710c): every transport command of the preview
 * ======================================================================= */
static void pv_disk_msg(u8 type, u32 frames, u32 cb)
{
    char msg[0x2c];
    for (u32 i = 0; i < sizeof msg; i++) msg[i] = 0;
    msg[0] = type;
    *(u32 *)(msg + 8) = frames;
    FUN_0000f76c(8, msg, 0, cb);
}

static void pv_redraw(void)
{
    if (CUR_HANDLER == LIST_HANDLER) FUN_00079a9c(PV_MSG, 0);
}

static u32 pv_last_r;
static void pv_go(u8 st) { pv_state = st; pv_ticks = 0; pv_log('S', st, pv_last_r); }

u32 pv_status(void)
{
    u32 r = FUN_0002f170();
    if (pv_busy) return r;
    pv_busy = 1;

    u32 play = r & 0xff, mode = r & 0x7f00;
    u8 req = pv_req;
    if (pv_ticks < 0xffff) pv_ticks++;
    lg.n++;
    pv_last_r = r;
    if (pv_state != ST_IDLE && (pv_ticks & 15) == 0)
    {
        pv_log('s', r, MEM32(0x2ebc8c));                   /* status, server position */
        pv_log('d', MEM32(0x2ebd60), MEM32(0x2ebd58));     /* DSP: slot start, cur */
        pv_log('c', MEM32(0x2ebce8), MEM8(0x2ebd13) << 16 | MEM8(0x100b2b) << 8 | MEM8(0x2ebc80));
    }

    switch (pv_state) {
    case ST_IDLE:
        if (req == REQ_STOP) pv_req = REQ_NONE;
        if (req != REQ_START) break;
        pv_req = REQ_NONE;
        /* stopped, nothing pending, not in loop (0x100) / punch (0x500) / CD (0x600) */
        if (play || TP_PHASE || mode == 0x100 || mode == 0x500 || mode == 0x600) {
            pv_log('x', r, TP_PHASE);
            pv_redraw();
            break;
        }
        pv_saved_pos = FUN_0002de54();
        pv_src = 1;
        {
            u32 rc = DAT_001009b0(0);
            pv_log('C', rc, r);
            if (rc != 0) { pv_src = 0; pv_redraw(); break; }
        }
        pv_seen_play = 0;
        pv_go(ST_WAIT_MODE);
        break;

    case ST_WAIT_MODE:                  /* server switches to CD mode (0x600) */
        if (req == REQ_STOP) { pv_req = REQ_NONE; pv_go(ST_STOPPING); break; }
        if (mode == 0x600 && !TP_PHASE) { pv_log('P', r, MEM32(0x2ebc84)); FUN_0002e768(); pv_go(ST_PLAYING); break; }
        if (pv_ticks > 100) pv_go(ST_STOPPING);               /* ~3 s */
        break;

    case ST_PLAYING:
        if (req == REQ_STOP) {
            pv_req = REQ_NONE;
            if (play) DAT_00100940();
            pv_go(ST_STOPPING);
            break;
        }
        if (play == 1) pv_seen_play = 1;
        else if (pv_seen_play && !play && !TP_PHASE) pv_go(ST_STOPPING);  /* end of file */
        else if (!pv_seen_play && pv_ticks > 300) pv_go(ST_STOPPING);     /* never started */
        break;

    case ST_STOPPING:
        if (req) pv_req = REQ_NONE;
        if (play) { if (pv_ticks == 1 || (pv_ticks & 31) == 0) DAT_00100940(); break; }
        if (TP_PHASE) break;
        if (mode == 0x600) { DAT_001009b4(); pv_go(ST_WAIT_END); break; }
        pv_go(ST_WAIT_END);
        break;

    case ST_WAIT_END:                   /* server leaves CD mode (cmd 0x1c) */
        if (req) pv_req = REQ_NONE;
        if ((mode == 0x600 || TP_PHASE) && pv_ticks < 200) {
            if (mode == 0x600 && !TP_PHASE && (pv_ticks & 31) == 0) DAT_001009b4();
            break;
        }
        pv_src = 0;
        pv_disk_msg('X', 0, 0);                               /* close the file */
        DAT_0010093c(pv_saved_pos);                           /* back to the song */
        pv_go(ST_IDLE);
        pv_redraw();
        break;
    }
    pv_busy = 0;
    return r;
}

/* The tick runs from boot: its hook lives in the cave already proven on the
 * unit (0x56d4) and only enters the extension if the extension's end marker
 * was loaded; otherwise it is plain tp_status (stock behaviour). */
extern const u32 pv_ext_magic[];
__attribute__((section(".cave.pv.tick")))
u32 pv_tick_hook(void)
{
    if (pv_ext_magic[0] == 0x50564558 && pv_ext_magic[1] == (u32)pv_ext_magic)
        return pv_status();
    return FUN_0002f170();
}
__asm__(".section .ext.last.pv,\"a\"\n\t.balign 4\n\t.globl pv_ext_magic\n"
        "pv_ext_magic:\n\t.long 0x50564558, pv_ext_magic\n\t.previous");

/* =======================================================================
 * MTR server: CD source pointers (0x100684..0x100694)
 * ======================================================================= */
u32 pv_srv_length(void)            { if (pv_src) pv_log('L', pv_frames, 0); return pv_src ? pv_frames : FUN_00015834(); }
u32 pv_srv_start(u32 track)        { return pv_src ? 0 : FUN_000156dc(track); }

u32 pv_srv_open(u32 track, u32 frames, u32 cb)
{
    if (pv_src) { pv_log('O', frames, cb); pv_disk_msg('P', frames, cb); }
    else FUN_000157d8(track, frames, cb);
    return 0;
}

u32 pv_srv_more(u32 frames, u32 cb)
{
    if (pv_src) { pv_log('Q', frames, MEM32(0x2ebc8c)); pv_disk_msg('Q', frames, cb); }
    else FUN_000157ac(frames, cb);
    return 0;
}

/* =======================================================================
 * disk task: message type 8, subtypes 'P' (open + fill), 'Q' (fill), 'X'
 * ======================================================================= */
static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u32 le16(const u8 *p) { return p[0] | p[1] << 8; }
static bool id_is(const u8 *p, const char *s)
{
    return p[0] == s[0] && p[1] == s[1] && p[2] == s[2] && p[3] == s[3];
}

static void pv_close(void)
{
    if (pv_fd >= 0) FUN_00010428(pv_fd);
    pv_fd = -1;
    pv_left = 0;
}

/* open \WAVE\<pv_name>, check the format, position at the data chunk */
__attribute__((section(".ext.pv.pv_open")))  /* disk task only; caves are full */
static void pv_open(void)
{
    u8 h[16];
    u32 size, off, ch = 0;
    pv_close();
    if (FUN_000105a8("WAVE") < 0) { pv_log('o', 1, 0); return; }
    s32 fd = FUN_000104b4(pv_name, &size);
    if (fd < 0) { pv_log('o', 2, fd); return; }
    pv_fd = fd;
    if (FUN_00010488(fd, h, 12) != 12 || !id_is(h, "RIFF") || !id_is(h + 8, "WAVE")) goto bad;
    off = 12;
    for (u32 n = 0; n < 16; n++) {
        if (FUN_00010488(fd, h, 8) != 8) goto bad;
        u32 cs = le32(h + 4);
        off += 8;
        if (id_is(h, "data")) {
            if (!ch) goto bad;
            pv_ch = ch;
            pv_left = cs;
            pv_log('o', 0, cs);
            return;
        }
        if (id_is(h, "fmt ")) {
            if (cs < 16 || FUN_00010488(fd, h, 16) != 16) goto bad;
            ch = le16(h + 2);
            if (le16(h) != 1 || (ch != 1 && ch != 2) || le32(h + 4) != 44100 || le16(h + 14) != 16)
                goto bad;
            off += 16;
            cs -= 16;
        }
        off += cs + (cs & 1);
        if (FUN_00010454(fd, off) < 0) goto bad;
    }
bad:
    pv_log('o', 3, off);
    pv_close();
}

/* write `frames` frames at the ring write position: file data, then silence */
__attribute__((section(".ext.pv.pv_fill")))  /* disk task only; caves are full */
static void pv_fill(u32 frames)
{
    u32 rf = RING_FRAMES, base = RING_BASE;
    /* the CD ring is slot 8, used as BYTE addresses by FUN_00015808 */
    if (!rf || base != SLOT8_START || RING_LAST != SLOT8_END || (RING_LAST + 1 - base) != rf * 4) {
        pv_log('f', base, rf);
        return;
    }
    pv_log('F', frames, pv_left);
    while (frames) {
        u32 off = pv_wpos % rf;
        u32 n = rf - off;
        if (n > 0x2000) n = 0x2000;                 /* 32 KB per read */
        if (n > frames) n = frames;
        u8 *dst = (u8 *)(base + off * 4);
        u32 got = 0;
        if (pv_fd >= 0 && pv_left) {
            u32 bpf = 2 * pv_ch;
            u32 want = n * bpf;
            if (want > pv_left) want = pv_left - pv_left % bpf;
            u8 *rd = pv_ch == 1 ? dst + 2 * n : dst;
            s32 r = want ? FUN_00010488(pv_fd, rd, want) : 0;
            if (r <= 0) pv_left = 0;
            else {
                got = (u32)r / bpf;
                pv_left = (u32)r < want ? 0 : pv_left - (u32)r;
                /* samples go in as stored in the WAV (little-endian), exactly
                 * like the importer writes tracks (FUN_000165c0 / 0x164f0: no
                 * conversion).  Mono -> L = R, forward is safe. */
                if (pv_ch == 1) {
                    u16 *s = (u16 *)rd, *d = (u16 *)dst;
                    for (u32 i = 0; i < got; i++) { u16 v = s[i]; d[2 * i] = v; d[2 * i + 1] = v; }
                }
            }
        }
        for (u32 *z = (u32 *)(dst + got * 4), *e = (u32 *)(dst + n * 4); z < e; z++) *z = 0;
        pv_wpos += n;
        frames -= n;
    }
}

/* the report code only runs on BACK / NEXT / HOME: kept in the app
 * extension (fwkit app_ext), the caves are full */
__attribute__((section(".ext.pvdiag.w")))
static void pv_w(s32 fd, const char *fmt, u32 a, u32 b, u32 c, u32 d)
{
    char line[96];
    u32 n = 0;
    FUN_00091ffa(line, fmt, a, b, c, d);
    while (line[n] && n < sizeof line - 1) n++;
    FUN_0001b0a0(fd, line, n);
}

__attribute__((section(".ext.pvdiag.dump")))
static void pv_dump(void)
{
    /* NO chdir: the importer opens the WAV by name in C:'s current folder
     * (\WAVE, set by the list scan).  chdir "\" here broke Import Exec
     * (FileErr 240300, HW test 2).  The report goes to \WAVE; the list
     * scan skips files that are not RIFF/WAVE. */
    if (FUN_0001a660("C:") < 0) return;
    s32 fd = FUN_0001b1ec("PVDIAG.TXT", 2);
    if (fd < 0) fd = FUN_0001b13c("PVDIAG.TXT", 0);
    if (fd < 0) return;
    pv_w(fd, "PVDIAG v1 ticks %d events %d state %d req %d\r\n", lg.n, lg.i, pv_state, pv_req);
    pv_w(fd, "src %d frames %d fd %d left %d\r\n", pv_src, pv_frames, pv_fd, pv_left);
    pv_w(fd, "ch %d\r\n", pv_ch, 0, 0, 0);
    pv_w(fd, "name %s  count %d top %d cur %d\r\n", (u32)pv_name, LIST_COUNT, LIST_TOP, LIST_CUR);
    u32 first = lg.i > NLOG ? lg.i - NLOG : 0;
    for (u32 k = first; k < lg.i; k++) {
        u32 j = k % NLOG;
        char c[2] = { lg.ev[j].c, 0 };
        pv_w(fd, "%8d %s %08X %08X\r\n", lg.ev[j].t, (u32)c, lg.ev[j].a, lg.ev[j].b);
    }
    static const char pad[64] = "                                                              \r\n";
    for (u32 k = 0; k < 64; k++) FUN_0001b0a0(fd, pad, 64);   /* hides older, longer reports */
    FUN_0001b0ec(fd);
}

u32 pv_disk8(char *p)
{
    u8 t = p[0];
    if (t != 'P' && t != 'Q' && t != 'X' && t != 'D') return FUN_00015780(p);
    char drive[8];
    drive[0] = 0;
    if (FUN_0001a190(drive) < 0) drive[0] = 0;
    if (t == 'P') { pv_open(); pv_wpos = 0; pv_fill(*(u32 *)(p + 8)); }
    else if (t == 'Q') pv_fill(*(u32 *)(p + 8));
    else if (t == 'D') pv_dump();
    else pv_close();
    if (drive[0]) FUN_0001a660(drive);       /* ALWAYS give the disk task its drive back */
    return 0;
}

/* =======================================================================
 * hooks
 * ======================================================================= */
__asm__(
"       .section .text.pv_stubs,\"ax\"\n"
"pv_key_stub:\n"                       /* FUN_00064b18: a2 = event + 2 */
"       move.l  (4,%a2),-(%sp)\n"
"       jsr     pv_key\n"
"       addq.l  #4,%sp\n"
"       rts\n"
"pv_jog_stub:\n"                       /* d0 = jog delta */
"       move.l  %d0,0x2f597c\n"
"       jsr     pv_jog\n"
"       rts\n"
"pv_msg_stub:\n"                       /* FUN_00064b8c: a0 = event */
"       pea     (2,%a0)\n"
"       jsr     pv_msg\n"
"       addq.l  #4,%sp\n"
"       rts\n"
"       .previous\n");

/* FUN_000645b0: jsr FUN_00062abc / jsr FUN_00062b44  (8 bytes) */
__asm__(".section .at.0x645f8,\"ax\"\n\tjsr pv_list_drawn\n\tnop\n\t.previous");
/* FUN_00064b18: move.l (4,a2),-(sp) / bsr.s FUN_00064adc  (6 bytes) */
__asm__(".section .at.0x64b38,\"ax\"\n\tjsr pv_key_stub\n\t.previous");
/* FUN_00064b18: move.l d0,0x2f597c / jsr FUN_00063a58  (10 bytes) */
__asm__(".section .at.0x64b52,\"ax\"\n\tjsr pv_jog_stub\n\tnop\n\tnop\n\t.previous");
/* FUN_00064b8c: lea (2,a0),a1 / move.l a1,-(sp) / bsr.s FUN_00064b64  (8 bytes) */
__asm__(".section .at.0x64bae,\"ax\"\n\tjsr pv_msg_stub\n\tnop\n\t.previous");
/* ui_repeat_tick: movea.l (0x90,a3),a0 / jsr (a0)  = tp_status  (6 bytes) */
__asm__(".section .at.0x710c,\"ax\"\n\tjsr pv_tick_hook\n\t.previous");
/* FUN_00031298, mode 0x600 (CD) branch: the DSP sample step was b35 * b34
 * = 2 bytes, but the CD ring is interleaved stereo (unit = 2 channels):
 * the DSP read L,R,L,R as consecutive samples -> octave down + garbage
 * (HW round 6, test tone).  Step = unit (d7) * b35 = 4 bytes.  Only the
 * 0x600 branch: normal playback is untouched. */
__asm__(".section .at.0x313f6,\"ax\"\n\tmove.l %d7,%d0\n\tnop\n\tnop\n\t.previous");
/* disk task message type 8 handler, CD source pointers */
FW_PTR_AT(0x10066c, pv_disk8);
FW_PTR_AT(0x100684, pv_srv_length);
FW_PTR_AT(0x100688, pv_srv_start);
FW_PTR_AT(0x100690, pv_srv_open);
FW_PTR_AT(0x100694, pv_srv_more);
