/* diag_loop: log native-loop internals, dump to \LOOPDIAG.BIN on disarm. */
#include "ghidra.h"

extern u32  FUN_0002f170(void);                      /* tp_status */
extern void FUN_00030bc0(u32 result);                /* precache done callback */
extern void FUN_00030b30(u32 result);                /* IN re-read done callback */
extern u32  FUN_0000f76c(u32 type, void *data, u32 p3, u32 cb); /* msg to disk task */
extern u32  FUN_00015780(char *p);                   /* disk msg type 8 handler */
extern s32  FUN_0001a660(const char *drive);         /* select current drive by name */
extern s32  FUN_0001a190(char *name_out);            /* name of the current drive ("A:") */
extern s32  FUN_0001aea8(const char *dir);           /* chdir */
extern s32  FUN_0001b13c(const char *name, u32 mode);/* open EXISTING (FAT driver ignores mode) */
extern s32  FUN_0001b1ec(const char *name, u32 attr);/* create (FAT op +0x14, FUN_000213c0) */
extern s32  FUN_0001b0a0(s32 fd, const void *buf, u32 len); /* write */
extern s32  FUN_0001b0ec(s32 fd);                    /* close */
extern void FUN_0001b29c(void);                      /* sync */

#define SRV_STATUS   MEM32(0x2ebc84)
#define SRV_POS      MEM32(0x2ebc8c)
#define SRV_EBC80    MEM8(0x2ebc80)
#define SRV_LONG     MEM8(0x2ebce4)
#define SRV_IN       MEM32(0x2ebce8)
#define SRV_START    MEM32(0x2ebcd8)
#define SRV_END      MEM32(0x2ebd18)
#define SRV_CSLOT    MEM8(0x2ebd13)
#define SRV_TRACKS   MEM32(0x2ebcb8)
#define MAIN_SLOT    MEM8(0x100b2b)
#define CHUNK        MEM32(0x100a54)
#define MODE548C     MEM8(0x20548c)
#define DISK_DEFSLOT MEM8(0x300636)

struct ev { u16 t; u8 code, flags, cnt, pos_hi; u16 pos_lo, cin, min, cpos, mpos; }; /* 16 B */
#define NEV 56
static struct ev evs[NEV];
static u32 nev, n_tick, n_pre, last_pre, n_rel, last_pos, armed, dump_pending;
static u8 last_flags;
/* snapshot: event index, ebc80, then the 16-long transfer descriptor block
 * 0x2ebd54..0x2ebd90 the server copies to the DSP (FUN_00031298), plus
 * b34/b35/b36 and the result of a cache-vs-main sample comparison at IN */
struct snap { u16 ev; u8 ebc80, b34, b35, b36, eq, ne; u32 d[16]; u32 cache_w0, main_w0; };
#define NSNAP 4
static struct snap snaps[NSNAP];
static u32 nsnap;
static char saved_drive[8];

/* sum |sample| of 4 frames at pos, all tracks.  Runs only in the UI tick with
 * interrupts ENABLED; one modulo per call; at most 8 x 4 reads. */
static u32 ringsum(u32 s, u32 pos)
{
    const u32 *e = (const u32 *)(0x100a58 + 16 * s);
    u32 unit = e[0], start = e[1], size = e[3];
    if (s > 12 || !unit || unit > 8 || !size || start < 0x440000) return 0xFFFF;
    u32 frames = size / unit, base = 0x440000 + 2 * (start - 0x440000), sum = 0;
    u32 off = pos % frames;
    if (off + 4 > frames) off = 0;
    for (u32 t = 0; t < unit; t++) {
        u32 a = MODE548C ? base + 2 * unit * off + 2 * t : base + 2 * frames * t + 2 * off;
        u32 step = MODE548C ? 2 * unit : 2;
        if (a + 4 * step > 0x800000) return 0xFFFE;
        for (u32 k = 0; k < 4; k++, a += step) {
            s16 v = *(volatile s16 *)a;
            sum += v < 0 ? -v : v;
        }
    }
    return sum > 0xFFF0 ? 0xFFF0 : sum;
}

static u8 cur_flags(void)
{
    return (SRV_EBC80 ? 1 : 0) | (SRV_LONG ? 2 : 0) | ((SRV_STATUS & 0x7f00) == 0x100 ? 4 : 0)
         | ((SRV_STATUS & 0xff) == 1 ? 8 : 0);
}

/* compare 16 frames of every track at IN in the cache slot vs the main slot */
static void compare_in(struct snap *p)
{
    u32 in = SRV_IN, eq = 0, ne = 0;
    const u32 *ec = (const u32 *)(0x100a58 + 16 * SRV_CSLOT), *em = (const u32 *)(0x100a58 + 16 * MAIN_SLOT);
    if (SRV_CSLOT > 12 || MAIN_SLOT > 12 || !ec[0] || !em[0] || ec[0] != em[0] || ec[0] > 8
        || ec[1] < 0x440000 || em[1] < 0x440000) { p->eq = p->ne = 0xFE; return; }
    u32 fc = ec[3] / ec[0], fm = em[3] / em[0];
    if (!fc || !fm) { p->eq = p->ne = 0xFD; return; }
    u32 bc = 0x440000 + 2 * (ec[1] - 0x440000), bm = 0x440000 + 2 * (em[1] - 0x440000);
    u32 oc = in % fc, om = in % fm;
    if (oc + 16 > fc || om + 16 > fm) { p->eq = p->ne = 0xFF; return; }
    for (u32 t = 0; t < ec[0]; t++)
        for (u32 k = 0; k < 16; k++) {
            s16 a = *(volatile s16 *)(bc + 2 * fc * t + 2 * (oc + k));
            s16 b = *(volatile s16 *)(bm + 2 * fm * t + 2 * (om + k));
            if (a == b) eq++; else ne++;
        }
    p->eq = eq > 255 ? 255 : eq; p->ne = ne > 255 ? 255 : ne;
    p->cache_w0 = *(volatile u32 *)(bc + 2 * oc);
    p->main_w0 = *(volatile u32 *)(bm + 2 * om);
}

static void take_snap(void)
{
    if (nsnap >= NSNAP) return;
    struct snap *p = &snaps[nsnap++];
    p->ev = (u16)nev; p->ebc80 = SRV_EBC80;
    p->b34 = MEM8(0x100b34); p->b35 = MEM8(0x100b35); p->b36 = MEM8(0x100b36);
    for (u32 i = 0; i < 16; i++) p->d[i] = MEM32(0x2ebd54 + 4 * i);
    compare_in(p);
}

/* only called from the UI tick (single writer): no locking, interrupts stay on */
static void log_ev(u8 code)
{
    if (nev < NEV) {
        struct ev *e = &evs[nev++];
        u32 in = SRV_IN, pos = SRV_POS;
        e->t = (u16)n_tick; e->code = code; e->flags = cur_flags();
        e->cnt = (u8)(((n_pre & 15) << 4) | (n_rel & 15));
        e->pos_hi = (u8)(pos >> 16); e->pos_lo = (u16)pos;
        e->cin = ringsum(SRV_CSLOT, in); e->min = ringsum(MAIN_SLOT, in);
        e->cpos = ringsum(SRV_CSLOT, pos); e->mpos = ringsum(MAIN_SLOT, pos);
    }
}

/* callbacks run in other task/IRQ contexts: only bump counters, the tick logs them */
u32 diag_pre_cb(u32 r)   { n_pre++; last_pre = r; FUN_00030bc0(r); return 0; }
u32 diag_reloc_cb(u32 r) { n_rel++; FUN_00030b30(r); return 0; }
static u32 seen_pre, seen_rel;

u32 diag_status(void)
{
    u32 r = FUN_0002f170();
    n_tick++;
    u32 is_armed = (SRV_STATUS & 0x7f00) == 0x100;
    if (is_armed && !armed) { nev = 0; nsnap = 0; n_pre = n_rel = seen_pre = seen_rel = 0; log_ev('A'); }
    if (is_armed) {
        u8 f = cur_flags();
        u32 pos = SRV_POS;
        if (n_pre != seen_pre) { seen_pre = n_pre; log_ev('P'); take_snap(); }
        else if (n_rel != seen_rel) { seen_rel = n_rel; log_ev('R'); take_snap(); }
        else if (pos < last_pos) { log_ev('W'); take_snap(); }
        else if (f != last_flags) log_ev('F');
        else if ((n_tick & 7) == 0) log_ev('S');
        last_flags = f; last_pos = pos;
    }
    if (!is_armed && armed && nev) {               /* disarmed: dump via disk task */
        char msg[0x2c];
        for (u32 i = 0; i < sizeof msg; i++) msg[i] = 0;
        msg[0] = 'D';
        FUN_0000f76c(8, msg, 0, 0);
        dump_pending = 1;
    }
    armed = is_armed;
    return r;
}

/* ---------------- dump (runs in the disk task) ----------------
 * Binary file, decoded on the PC by fwkit/tools/loopdiag.py:
 *   "LDG1", u32 vars[16], server slot table 0x100a58 (13 x 16 B),
 *   disk slot registry 0x205490 (13 x 20 B), u32 nev, nev x struct ev */
/* The firmware's own way to write a file on the FAT side (C: = BACKUP/
 * UTILITY/WAVE, visible over USB): FUN_000103fc = select C: + create(name, 2),
 * FUN_000103d0 = select C: + write, FUN_00010428 = select C: + close.
 * The FAT driver's open (FUN_00021384) only opens existing files, so create
 * first and, if the file is already there, open it and overwrite. */
static s32 open_log(u32 *where)
{
    s32 fd;
    *where = 0;
    if (FUN_0001a660("C:") < 0 || FUN_0001aea8("\\") < 0)
        return -1;
    fd = FUN_0001b1ec("LOOPDIAG.BIN", 2);
    if (fd >= 0) { *where = 1; return fd; }
    fd = FUN_0001b13c("LOOPDIAG.BIN", 0);
    if (fd >= 0) { *where = 2; return fd; }
    return -1;
}

static void do_dump(void)
{
    u32 hdr[18], where;
    saved_drive[0] = 0;
    if (FUN_0001a190(saved_drive) < 0) saved_drive[0] = 0;
    s32 fd = open_log(&where);
    if (fd >= 0) {
        hdr[0] = 0x4C444733;                 /* "LDG3" */
        hdr[1] = SRV_START;  hdr[2] = SRV_END;   hdr[3] = SRV_LONG;  hdr[4] = SRV_CSLOT;
        hdr[5] = MAIN_SLOT;  hdr[6] = SRV_TRACKS; hdr[7] = CHUNK;   hdr[8] = MODE548C;
        hdr[9] = DISK_DEFSLOT; hdr[10] = last_pre; hdr[11] = n_pre; hdr[12] = n_rel;
        hdr[13] = SRV_STATUS; hdr[14] = SRV_POS; hdr[15] = n_tick; hdr[16] = where; hdr[17] = nev;
        FUN_0001b0a0(fd, hdr, sizeof hdr);
        FUN_0001b0a0(fd, (const void *)0x100a58, 13 * 16);
        FUN_0001b0a0(fd, (const void *)0x205490, 13 * 20);
        FUN_0001b0a0(fd, evs, nev * sizeof(struct ev));
        FUN_0001b0a0(fd, &nsnap, 4);
        FUN_0001b0a0(fd, snaps, nsnap * sizeof(struct snap));
        FUN_0001b0ec(fd);                   /* like FUN_00010428 (no sync) */
    }
    /* ALWAYS restore the current drive the disk task had (songs live there) */
    if (saved_drive[0]) FUN_0001a660(saved_drive);
}

u32 diag_disk8(char *p)
{
    if (*p == 'D') { do_dump(); dump_pending = 0; return 0; }
    return FUN_00015780(p);
}

/* hooks */
__asm__(".section .at.0x32484,\"ax\"\n\tmove.l #diag_pre_cb,-(%sp)\n\t.previous");
__asm__(".section .at.0x30f3a,\"ax\"\n\tmove.l #diag_reloc_cb,-(%sp)\n\t.previous");
__asm__(".section .at.0x710c,\"ax\"\n\tjsr diag_status\n\t.previous");
__asm__(".section .at.0x10066c,\"a\"\n\t.long diag_disk8\n\t.previous");
