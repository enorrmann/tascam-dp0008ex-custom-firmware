/* SPDX-License-Identifier: MIT
 * LOOPER: the WAV browser (import.h; from PADLOOP's): folders and WAV files anywhere on the card, sorted, the selected
 * one's format on the last line.
 *   jog, <<| |>>  move (the preview stops)       F1 UP  parent folder (at "/": leave)
 *   F3, PLAY      a WAV: hear it; PLAY on a folder: open it
 *   F2            pick, and the editor when it is in (import.h wave_edit)
 *   F4            open / pick                     STOP  the preview stops; again: leave     HOME, MENU  leave */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "ff.h"
#include "import.h"

#define BR_MAX  256
#define BR_NAME 64                        /* longer names: their 8.3 name */
#define BR_PATH 256
enum { E_WAV, E_DIR };
static struct br_ent { char name[BR_NAME]; uint32_t size; uint8_t kind; } br[BR_MAX];
static int br_n;
static char br_cwd[BR_PATH];
static char br_info[TEXT_COLS + 1];
static int br_info_for = -1;

static int is_wav(const char *n)
{
    const char *d = strrchr(n, '.');
    return d && (d[1] | 32) == 'w' && (d[2] | 32) == 'a' && (d[3] | 32) == 'v' && !d[4];
}

static int ci_eq(const char *a, const char *b)
{
    for (; *a && (*a | 32) == (*b | 32); a++, b++)
        ;
    return !*a && !*b;
}

static int ci_cmp(const struct br_ent *a, const struct br_ent *b)
{
    const char *x = a->name, *y = b->name;
    if (a->kind != b->kind) return a->kind == E_DIR ? -1 : 1;
    for (; *x && *y; x++, y++) {
        int p = *x | 32, q = *y | 32;
        if (p != q) return p - q;
    }
    return *x - *y;
}

static void br_load(void)
{
    DIR d;
    FILINFO fi;
    int i, j;
    br_n = 0;
    br_info_for = -1;
    if (f_opendir(&d, br_cwd) != FR_OK) return;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        const char *n = fi.fname;
        int dir = (fi.fattrib & AM_DIR) != 0;
        if (n[0] == '.' || (fi.fattrib & (AM_HID | AM_SYS))) continue;
        if (!dir && !is_wav(n)) continue;
        if (strlen(n) >= BR_NAME) n = fi.altname;
        if (!n[0] || strlen(n) >= BR_NAME) continue;
        if (br_n == BR_MAX) { klog("browser: over %d entries in %.20s", BR_MAX, br_cwd); break; }
        strcpy(br[br_n].name, n);
        br[br_n].size = (uint32_t)fi.fsize;
        br[br_n].kind = dir ? E_DIR : E_WAV;
        br_n++;
    }
    f_closedir(&d);
    for (i = 1; i < br_n; i++) {          /* insertion sort */
        struct br_ent t = br[i];
        for (j = i; j > 0 && ci_cmp(&br[j - 1], &t) > 0; j--) br[j] = br[j - 1];
        br[j] = t;
    }
}

static int br_path(char *dst, size_t n, const char *name)
{
    return snprintf(dst, n, "%s%s%s", br_cwd, strcmp(br_cwd, "/") ? "/" : "", name) < (int)n;
}

static void secs(char *b, size_t n, uint32_t frames, uint32_t rate)
{
    uint32_t cs = rate ? frames / rate * 100u + frames % rate * 100u / rate : 0;
    snprintf(b, n, "%u.%02us", (unsigned)(cs / 100), (unsigned)(cs % 100));
}

static void br_item(int i, char *b, void *ctx)
{
    char n[BR_NAME], *d;
    (void)ctx;
    if (br[i].kind == E_DIR) { snprintf(b, TEXT_COLS + 1, "%-16.16s <D>", br[i].name); return; }
    snprintf(n, sizeof n, "%s", br[i].name);
    if ((d = strrchr(n, '.'))) *d = 0;
    snprintf(b, TEXT_COLS + 1, "%-15.15s%5uK", n, (unsigned)((br[i].size + 1023) / 1024));
}

static void br_make_info(int i)
{
    char p[BR_PATH + BR_NAME], d[12];
    wav_info_t si;
    const char *err;
    br_info_for = i;
    br_info[0] = 0;
    if (i < 0 || i >= br_n || br[i].kind != E_WAV) return;
    if (!br_path(p, sizeof p, br[i].name)) { strcpy(br_info, "path too long"); return; }
    if ((err = wav_info(p, &si))) { snprintf(br_info, sizeof br_info, "%.21s", err); return; }
    secs(d, sizeof d, si.frames, si.rate);
    snprintf(br_info, sizeof br_info, "%uk %u%s %s %s", (unsigned)(si.rate / 1000), (unsigned)si.bits,
             si.flt ? "f" : "b", si.ch == 1 ? "mono" : si.ch == 2 ? "st" : "multi", d);
}

static void br_select(struct ui_list *l, const char *name)
{
    int i;
    for (i = 0; i < br_n; i++)
        if (ci_eq(br[i].name, name)) { ui_list_set(l, i); return; }
}

static int br_open(struct ui_list *l, const char *p)
{
    if (strlen(p) >= sizeof br_cwd) { ui_message("Path too long", 0, 0); return 0; }
    strcpy(br_cwd, p);
    br_load();
    ui_list_init(l, br_n, 5);
    return 1;
}

int browse_pick(char *out, size_t n)
{
    struct ui_list l;
    struct panel_event e;
    char p[BR_PATH + BR_NAME], pv[TEXT_COLS + 1];
    int d, on = 0, got = 0;
    DIR dir;
    if (br_cwd[0] && f_opendir(&dir, br_cwd) == FR_OK) f_closedir(&dir);
    else strcpy(br_cwd, "/");
    d = br_info_for;
    br_load();
    ui_list_init(&l, br_n, 5);
    if (d > 0) ui_list_set(&l, d);        /* (where the last pick was) */
    for (;;) {
        if (br_info_for != l.sel) br_make_info(l.sel);
        gfx_clear();
        ui_title(br_cwd);
        if (!br_n) gfx_printf(0, 2, "(no WAVs or folders)");
        ui_list_draw(&l, 1, br_item, 0);
        gfx_printf(0, 6, "%s", on ? pv : br_info);
        if (on) gfx_line_inv(6);
        gfx_softkeys("UP", "EDIT", "PLAY", "PICK");
        lcd_flush();
        while (!sys_get_event(&e, 200)) if (on && !lp_previewing()) { on = 0; break; }
        if ((d = ui_nav_delta(&e))) {
            pv_stop();
            on = 0;
            ui_list_move(&l, d);
            continue;
        }
        if (ui_pressed(&e, K_STOP) && on) { pv_stop(); on = 0; continue; }
        if (ui_pressed(&e, K_STOP) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_MENU)) break;
        if (ui_pressed(&e, K_F1)) {       /* parent folder, or leave */
            char *q = strrchr(br_cwd, '/'), was[BR_NAME];
            pv_stop();
            on = 0;
            if (!strcmp(br_cwd, "/") || !q) break;
            snprintf(was, sizeof was, "%s", q + 1);
            if (q == br_cwd) q[1] = 0; else *q = 0;
            br_load();
            ui_list_init(&l, br_n, 5);
            br_select(&l, was);
            continue;
        }
        if (!br_n) continue;
        if (br[l.sel].kind == E_WAV && (ui_pressed(&e, K_F3) || ui_pressed(&e, K_PLAY))) {
            if (!br_path(p, sizeof p, br[l.sel].name)) continue;
            on = pv_play(p, pv, sizeof pv);
            if (!on) snprintf(br_info, sizeof br_info, "%s", pv);   /* (why not) */
            continue;
        }
        if (!(ui_pressed(&e, K_F4) || ui_pressed(&e, K_PLAY) || (br[l.sel].kind == E_WAV && ui_pressed(&e, K_F2))) || !br_path(p, sizeof p, br[l.sel].name)) continue;
        if (br[l.sel].kind == E_DIR) { br_open(&l, p); continue; }
        if (strlen(p) >= n) { ui_message("Path too long", br[l.sel].name, 0); continue; }
        strcpy(out, p);
        got = ui_pressed(&e, K_F2) ? 2 : 1;
        break;
    }
    pv_stop();
    return got;
}
