/* SPDX-License-Identifier: MIT
 * ECHOFIELD DP-008EX: the sample browser (sounds.h), the drum machine's:
 * folders and WAV files anywhere on the card, sorted, the selected one's
 * format on the last line.  In the home folder (/ECHOFLD/SAMPLES) the
 * pseudo-folder FACTORY holds the sounds in the image.
 *
 *   jog, <<| |>>  move          F1 UP  parent folder (at "/": leave)
 *   F4, PLAY      open / pick   STOP, HOME, MENU  leave
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "ff.h"
#include "sounds.h"

#define BR_MAX  256
#define BR_NAME 64                        /* longer names: their 8.3 name */
#define BR_PATH 256
enum { E_WAV, E_DIR, E_FACDIR, E_FAC };
static struct br_ent { char name[BR_NAME]; uint32_t size; uint8_t kind; } br[BR_MAX];
static int br_n;
static char br_cwd[BR_PATH];
static int br_fac;                        /* in FACTORY */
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
    if (a->kind != b->kind && (a->kind == E_FACDIR || b->kind == E_FACDIR)) return a->kind == E_FACDIR ? -1 : 1;
    if ((a->kind == E_DIR) != (b->kind == E_DIR)) return a->kind == E_DIR ? -1 : 1;
    for (; *x && *y; x++, y++) {
        int p = *x | 32, q = *y | 32;
        if (p != q) return p - q;
    }
    return *x - *y;
}

static void br_load(const char *home)
{
    DIR d;
    FILINFO fi;
    int i, j;
    br_n = 0;
    br_info_for = -1;
    if (br_fac) {
        for (i = 0; i < NFSOUND && i < BR_MAX; i++) {
            snprintf(br[i].name, BR_NAME, "%s", FSOUND[i].name);
            br[i].size = i;               /* its index */
            br[i].kind = E_FAC;
        }
        br_n = i;
        return;
    }
    if (ci_eq(br_cwd, home)) {
        strcpy(br[0].name, "FACTORY");
        br[0].size = 0;
        br[0].kind = E_FACDIR;
        br_n = 1;
    }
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
    uint32_t cs = rate ? frames / rate * 100u + frames % rate * 100u / rate : 0;   /* (no 64-bit divide) */
    snprintf(b, n, "%u.%02us", (unsigned)(cs / 100), (unsigned)(cs % 100));
}

static void br_item(int i, char *b, void *ctx)
{
    (void)ctx;
    switch (br[i].kind) {
    case E_DIR:    snprintf(b, TEXT_COLS + 1, "%-16.16s <D>", br[i].name); return;
    case E_FACDIR: snprintf(b, TEXT_COLS + 1, "%-16.16s <F>", br[i].name); return;
    case E_FAC:    snprintf(b, TEXT_COLS + 1, "%-21.21s", br[i].name); return;
    }
    {
        char n[BR_NAME];
        char *d;
        snprintf(n, sizeof n, "%s", br[i].name);
        if ((d = strrchr(n, '.'))) *d = 0;
        snprintf(b, TEXT_COLS + 1, "%-15.15s%5uK", n, (unsigned)((br[i].size + 1023) / 1024));
    }
}

static void br_make_info(int i)
{
    char p[BR_PATH + BR_NAME], d[12];
    struct snd_info si;
    const char *err;
    br_info_for = i;
    br_info[0] = 0;
    if (i < 0 || i >= br_n) return;
    if (br[i].kind == E_FAC) {
        const struct fsound *f = &FSOUND[br[i].size];
        secs(d, sizeof d, f->frames, f->rate);
        snprintf(br_info, sizeof br_info, "factory %uk %s", (unsigned)(f->rate / 1000), d);
        return;
    }
    if (br[i].kind != E_WAV) return;
    if (!br_path(p, sizeof p, br[i].name)) { strcpy(br_info, "path too long"); return; }
    if ((err = snd_wav_info(p, &si))) { snprintf(br_info, sizeof br_info, "%.21s", err); return; }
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

/* the folder playing (cur), else where it was left, else home, else "/" */
static void br_start(const char *home, const char *cur, struct ui_list *l)
{
    const char *sel = 0, *s = strrchr(cur, '/');
    br_fac = 0;
    if (!s && snd_factory_find(cur) >= 0) {   /* a factory sound */
        br_fac = 1;
        sel = cur;
    } else if (s && (size_t)(s - cur) < sizeof br_cwd) {
        char dir[BR_PATH];
        memcpy(dir, cur, (size_t)(s - cur));
        dir[s - cur] = 0;
        if (!dir[0]) strcpy(dir, "/");
        if (!strcmp(dir, "/") || snd_stat(dir, 0, 0, 0) == 2) {
            strcpy(br_cwd, dir);
            sel = s + 1;
        }
    }
    if (!sel && (!br_cwd[0] || (strcmp(br_cwd, "/") && snd_stat(br_cwd, 0, 0, 0) != 2)))
        snprintf(br_cwd, sizeof br_cwd, "%s", snd_stat(home, 0, 0, 0) == 2 ? home : "/");
    br_load(home);
    ui_list_init(l, br_n, 5);
    if (sel) br_select(l, sel);
}

int browse_pick(const char *title, const char *home, const char *cur, char *out, size_t n, int *fac)
{
    struct ui_list l;
    struct panel_event e;
    int d;
    br_start(home, cur, &l);
    for (;;) {
        if (br_info_for != l.sel) br_make_info(l.sel);
        gfx_clear();
        ui_title(br_fac ? "FACTORY" : br_cwd);
        if (!br_n) gfx_printf(0, 2, "(no WAVs or folders)");
        ui_list_draw(&l, 1, br_item, 0);
        gfx_printf(0, 6, "%s", br_info);
        gfx_softkeys("UP", "", "", "PICK");
        lcd_flush();
        while (!sys_get_event(&e, 1000))
            ;
        if ((d = ui_nav_delta(&e))) { ui_list_move(&l, d); continue; }
        if (ui_pressed(&e, K_STOP) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_MENU)) return 0;
        if (ui_pressed(&e, K_F1)) {       /* parent folder, or leave */
            char *p = strrchr(br_cwd, '/'), was[BR_NAME];
            if (br_fac) {
                br_fac = 0;
                snprintf(br_cwd, sizeof br_cwd, "%s", home);
                strcpy(was, "FACTORY");
            } else {
                if (!strcmp(br_cwd, "/") || !p) return 0;
                snprintf(was, sizeof was, "%s", p + 1);
                if (p == br_cwd) p[1] = 0; else *p = 0;
            }
            br_load(home);
            ui_list_init(&l, br_n, 5);
            br_select(&l, was);
            continue;
        }
        if (!br_n || !(ui_pressed(&e, K_F4) || ui_pressed(&e, K_PLAY))) continue;
        switch (br[l.sel].kind) {
        case E_FAC:
            *fac = (int)br[l.sel].size;
            return 2;
        case E_FACDIR:
            br_fac = 1;
            br_load(home);
            ui_list_init(&l, br_n, 5);
            continue;
        case E_DIR: {
            char p[BR_PATH + BR_NAME];
            if (!br_path(p, sizeof p, br[l.sel].name) || strlen(p) >= sizeof br_cwd) {
                ui_message("Path too long", br[l.sel].name, 0);
                continue;
            }
            strcpy(br_cwd, p);
            br_load(home);
            ui_list_init(&l, br_n, 5);
            continue;
        }
        default:
            if (!br_path(out, n, br[l.sel].name)) { ui_message("Path too long", br[l.sel].name, 0); continue; }
            return 1;
        }
    }
}
