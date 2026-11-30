/* diag_stream: timing of the MTR server's disk reads during the native loop.
 *
 * Logs, while a native loop is armed, with the UI-loop tick (~30 ms) as clock:
 *   A  armed            a = position, b = srv_loop_start (0x2ebce8)
 *   W  wrap (pos back)  a = position, b = srv_read_next (0x2ebc90)
 *   i  read-ahead issued (srv_read_next moved)   a = position, b = new next
 *   c  read-ahead done  (FUN_00030ba4 callback)  a = position, b = next
 *   R  IN re-read done  (FUN_00030b30 callback)  a = position, b = srv_loop_start
 *   P  precache done    (FUN_00030bc0 callback)  a = position, b = result
 *   e  srv flag 0x2ebc80 (DSP forced to the cache) changed   a = position, b = new value
 *   k  every 16 ticks: a = position, b = pending read-aheads (0x300639)
 *   (i: top byte of b = pending read-aheads when the new read was seen)
 * Reads are served in order, so the n-th 'c' completes the n-th 'i'.
 * On disarm the disk task writes \LOOPDIAG.TXT (text) at the card root.
 *
 * All code and data live in the app extension.  Only the tick hook (runs
 * from boot) is a trampoline in the cave proven on the unit (0x56d4), and it
 * enters the extension only when the end marker is loaded.
 * Not combinable with wav_preview (both hook 0x710c) or ext_probe (0xfa40).
 */
#include "ghidra.h"

extern u32  FUN_0002f170(void);                       /* tp_status */
extern void FUN_0003024c(u32 ev, u32 arg);            /* server event post */
extern void FUN_00030bc0(u32 r);                      /* precache done (stock) */
extern void FUN_00030b30(u32 r);                      /* IN re-read done (stock) */
extern void dbg_printf(const char *fmt, ...);
extern u32  FUN_0000f76c(u32 type, void *data, u32 p3, u32 cb);
extern s32  FUN_0001a660(const char *drive);
extern s32  FUN_0001a190(char *name_out);
extern s32  FUN_0001aea8(const char *dir);
extern s32  FUN_0001b13c(const char *name, u32 mode);
extern s32  FUN_0001b1ec(const char *name, u32 attr);
extern s32  FUN_0001b0a0(s32 fd, const void *buf, u32 len);
extern s32  FUN_0001b0ec(s32 fd);
extern u32  FUN_00091ffa(char *buf, const char *fmt, ...);

extern const u32 ds_magic[];

#define SRV_STATUS  MEM32(0x2ebc84)
#define SRV_POS     MEM32(0x2ebc8c)
#define SRV_TRIG    MEM32(0x2ebc88)
#define SRV_NEXT    MEM32(0x2ebc90)
#define SRV_E80     MEM8(0x2ebc80)
#define SRV_LONG    MEM8(0x2ebce4)
#define SRV_IN      MEM32(0x2ebcd8)
#define SRV_OUT     MEM32(0x2ebd18)
#define SRV_LSTART  MEM32(0x2ebce8)
#define CSLOT       MEM32(0x2ebd10)
#define MSLOT       MEM32(0x100b28)
#define CHUNK       MEM32(0x100a54)
#define TRACKS      MEM32(0x2ebcb8)
#define DS_MSG      0x46

/* ---- trampolines (cave 0x56d4) ------------------------------------------- */
__attribute__((section(".cave.ds")))
static bool ds_present(void) { return ds_magic[0] == 0x44535452 && ds_magic[1] == (u32)ds_magic; }

u32 ds_status(void);
void ds_ra_done(u32 r);
void ds_re_done(u32 r);
void ds_pre_done(u32 r);
void ds_dump(void);

__attribute__((section(".cave.ds")))
u32 ds_tick_hook(void) { return ds_present() ? ds_status() : FUN_0002f170(); }

/* The rest only runs while playing (never at boot): it lives in the extension. */

/* FUN_00030ba4 (read-ahead done) replaced at its entry */
void ds_ra_hook(u32 r)
{
    ds_ra_done(r);
    if (r) FUN_0003024c(2, r);                         /* stock body */
}

void ds_msg_hook(const char *fmt, u32 type)
{
    if (type == DS_MSG) { ds_dump(); return; }
    dbg_printf(fmt, type);
}

void ds_pre_cb(u32 r) { ds_pre_done(r); }
void ds_re_cb(u32 r)  { ds_re_done(r); }

/* ---- extension ------------------------------------------------------------ */
#define NE 400
static struct { u16 t; char c; u8 x; u32 a, b; } ev[NE];
static u32 ne, nlost, tick, armed, last_pos, last_next, n_ra, n_re, n_pre, seen_ra, seen_re, seen_pre;
static u8 last_e80;
static u32 h_in, h_out, h_lstart, h_cslot_size, h_mslot_size, h_chunk, h_tracks;

static void log(char c, u32 a, u32 b)
{
    if (ne < NE) { ev[ne].t = (u16)tick; ev[ne].c = c; ev[ne].a = a; ev[ne].b = b; ne++; }
    else nlost++;
}

/* callbacks (server / disk task): only counters */
void ds_ra_done(u32 r)  { n_ra++; (void)r; }
void ds_re_done(u32 r)  { n_re++; FUN_00030b30(r); }
void ds_pre_done(u32 r) { n_pre++; FUN_00030bc0(r); }

u32 ds_status(void)
{
    u32 r = FUN_0002f170();
    tick++;
    u32 is_armed = (SRV_STATUS & 0x7f00) == 0x100;
    u32 pos = SRV_POS;
    if (is_armed && !armed) {
        ne = nlost = 0;
        seen_ra = n_ra; seen_re = n_re; seen_pre = n_pre;
        h_in = SRV_IN; h_out = SRV_OUT; h_lstart = SRV_LSTART; h_chunk = CHUNK; h_tracks = TRACKS;
        h_cslot_size = MEM32(0x100a64 + 16 * CSLOT); h_mslot_size = MEM32(0x100a64 + 16 * MSLOT);
        last_next = SRV_NEXT; last_e80 = SRV_E80;
        log('A', pos, SRV_LSTART);
    }
    if (is_armed) {
        if (n_pre != seen_pre) { seen_pre = n_pre; log('P', pos, 0); }
        if (n_re != seen_re)   { seen_re = n_re;   log('R', pos, SRV_LSTART); }
        while (seen_ra != n_ra) { seen_ra++;      log('c', pos, SRV_NEXT); }
        if (SRV_NEXT != last_next) { last_next = SRV_NEXT; log('i', pos, last_next | (u32)MEM8(0x300639) << 24); }
        if ((tick & 15) == 0) log('k', pos, MEM8(0x300639));
        if (SRV_E80 != last_e80) { last_e80 = SRV_E80; log('e', pos, last_e80); }
        if (pos < last_pos) log('W', pos, SRV_NEXT);
        last_pos = pos;
    }
    if (!is_armed && armed && ne) FUN_0000f76c(DS_MSG, 0, 0, 0);
    armed = is_armed;
    return r;
}

static void w(s32 fd, const char *fmt, u32 a, u32 b, u32 c, u32 d)
{
    char line[100];
    u32 n = 0;
    FUN_00091ffa(line, fmt, a, b, c, d);
    while (line[n] && n < sizeof line - 1) n++;
    FUN_0001b0a0(fd, line, n);
}

void ds_dump(void)
{
    char drive[8];
    drive[0] = 0;
    if (FUN_0001a190(drive) < 0) drive[0] = 0;
    if (FUN_0001a660("C:") >= 0 && FUN_0001aea8("\\") >= 0) {
        s32 fd = FUN_0001b1ec("LOOPDIAG.TXT", 2);
        if (fd < 0) fd = FUN_0001b13c("LOOPDIAG.TXT", 0);
        if (fd >= 0) {
            w(fd, "DIAG_STREAM v1  IN %d OUT %d loop_start %d (frames)\r\n", h_in, h_out, h_lstart, 0);
            w(fd, "cache size %d words  ring size %d words  tracks %d  chunk %d frames\r\n",
              h_cslot_size, h_mslot_size, h_tracks, h_chunk);
            w(fd, "events %d lost %d   tick ~30 ms; a/b see stream.c\r\n", ne, nlost, 0, 0);
            for (u32 k = 0; k < ne; k++) {
                char c[2] = { ev[k].c, 0 };
                w(fd, "%6d %s %d %d\r\n", ev[k].t, (u32)c, ev[k].a, ev[k].b);
            }
            static const char pad[64] = "                                                              \r\n";
            for (u32 k = 0; k < 160; k++) FUN_0001b0a0(fd, pad, 64);   /* hide older reports */
            FUN_0001b0ec(fd);
        }
    }
    if (drive[0]) FUN_0001a660(drive);                 /* ALWAYS restore the drive */
}

/* ---- hooks ----------------------------------------------------------------- */
__asm__(".section .ext.last.ds,\"a\"\n\t.balign 4\n\t.globl ds_magic\n"
        "ds_magic:\n\t.long 0x44535452, ds_magic\n\t.previous");
/* ui_repeat_tick: movea.l (0x90,a3),a0 / jsr (a0)  (tp_status) */
__asm__(".section .at.0x710c,\"ax\"\n\tjsr ds_tick_hook\n\t.previous");
/* FUN_00030ba4 entry (6 bytes): link.w a6,#0 / tst.l (8,a6) -> jmp */
__asm__(".section .at.0x30ba4,\"ax\"\n\tjmp ds_ra_hook\n\t.previous");
/* srv_repeat_set: move.l #FUN_00030bc0,-(sp)  (precache callback) */
__asm__(".section .at.0x32484,\"ax\"\n\tmove.l #ds_pre_cb,-(%sp)\n\t.previous");
/* IN re-read callback: gapless v8 replaces FUN_00030ed0 and calls ds_re_cb */
/* disk task dispatcher, unknown message types: jsr dbg_printf */
__asm__(".section .at.0xfa40,\"ax\"\n\tjsr ds_msg_hook\n\t.previous");
