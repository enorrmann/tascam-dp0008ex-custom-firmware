/* PADLOOP: the WAV browser (wav.h), ECHOFIELD's (ui/browse.c) without its factory folder: folders and WAV files
 * anywhere on the card, sorted, the selected one's format on the last line.
 *
 *   jog, <<| |>>  move (the preview stops)       F1 UP  parent folder (at "/": leave)
 *   F3, PLAY      a WAV: hear it (the drum machine's preview; again: from its start); PLAY on a folder: open it
 *   F4            open / pick                      STOP  the preview stops; again: leave     HOME, MENU  leave
 *   browse_more: a WAV is heard by itself once the jog rests (BR_REST ms); MARK held: the jog 8 at a time; SHIFT held:
 *   the jog marks the WAVs it passes, F4 marks / unmarks one; F4 alone then picks them
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"
#include "ff.h"
#include "wav.h"
#include "spkeys.h"

#define BR_MAX  256
#define BR_NAME 64                        /* longer names: their 8.3 name */
#define BR_PATH 256
#define BR_REST 300
enum { E_WAV, E_DIR };
static struct br_ent { char name[BR_NAME]; uint32_t size; uint8_t kind, mark; } br[BR_MAX];
static int br_n, br_max, br_marks;        /* how many may be marked, are */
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
    br_marks = 0;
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
        br[br_n].mark = 0;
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
    snprintf(b, TEXT_COLS + 1, "%c%-14.14s%5uK", br[i].mark ? '*' : n[0], br[i].mark ? n : n + 1, (unsigned)((br[i].size + 1023) / 1024));
}

static void br_make_info(int i)
{
    char p[BR_PATH + BR_NAME], d[12];
    struct wav_info si;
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

static char pv_line[TEXT_COLS + 1];       /* the preview's line (it plays), else the selected WAV's format */
static int pv_on, br_auto;               /* (br_auto: heard by itself) */

static void pv_off(const br_preview_t *pv)
{
    if (pv && pv_on) pv->stop();
    pv_on = 0;
}

static void pv_go(const br_preview_t *pv, int i)   /* hear entry i */
{
    char p[BR_PATH + BR_NAME];
    if (!br_path(p, sizeof p, br[i].name)) { snprintf(br_info, sizeof br_info, "path too long"); return; }
    gfx_fill(0, 48, LCD_W, 8, 0);         /* (at once: the reading takes ~0.3 s; it sounds after the first 32 KB) */
    gfx_printf(0, 6, "> %.19s", br[i].name);
    gfx_line_inv(6);
    lcd_flush();
    pv_on = pv->play(p, pv_line, sizeof pv_line);
    if (!pv_on) snprintf(br_info, sizeof br_info, "%s", pv_line);   /* (why not, on the format's line) */
}

static int pick(const char *home, char *out, size_t n, const br_preview_t *pv);

static void br_mark(int i, int on)
{
    if (i < 0 || i >= br_n || br[i].kind != E_WAV || br[i].mark == on || (on && br_marks >= br_max)) return;
    br[i].mark = (uint8_t)on;
    br_marks += on ? 1 : -1;
}

int browse_more(const char *home, char *out, size_t n, const br_preview_t *pv, int max)
{
    int r;
    pv_on = 0;
    br_max = max > 1 ? max : 0;
    br_auto = pv != 0;
    r = pick(home, out, n, pv);
    br_auto = 0;
    pv_off(pv);
    br_max = 0;
    return r;
}

int browse_picked(int i, char *out, size_t n)   /* (the list as the last pick left it) */
{
    int k;
    for (k = 0; k < br_n; k++)
        if (br[k].mark && !i--) return br_path(out, n, br[k].name);
    return 0;
}

int browse_pick(const char *title, const char *home, char *out, size_t n, const br_preview_t *pv)
{
    int r;
    (void)title;
    pv_on = 0;
    br_max = 0;
    r = pick(home, out, n, pv);
    pv_off(pv);                           /* (the pad as it was before anything else) */
    return r;
}

static int pick(const char *home, char *out, size_t n, const br_preview_t *pv)
{
    struct ui_list l;
    struct panel_event e;
    int d, heard;                         /* the entry heard by itself, or not to be (-1: none yet) */
    if (!br_cwd[0] || (strcmp(br_cwd, "/") && file_stat(br_cwd, 0) != 2))
        snprintf(br_cwd, sizeof br_cwd, "%s", file_stat(home, 0) == 2 ? home : "/");
    br_load();
    ui_list_init(&l, br_n, 5);
    heard = l.sel;                        /* (not before the jog moves) */
    for (;;) {
        if (br_info_for != l.sel) br_make_info(l.sel);
        gfx_clear();
        ui_title(br_cwd);
        if (!br_n) gfx_printf(0, 2, "(no WAVs or folders)");
        ui_list_draw(&l, 1, br_item, 0);
        if (br_marks && !pv_on) gfx_printf(0, 6, "%d marked", br_marks);
        else gfx_printf(0, 6, "%s", pv_on ? pv_line : br_info);
        if (pv_on) gfx_line_inv(6);
        gfx_softkeys("UP", "", pv ? "PLAY" : "", "PICK");
        lcd_flush();
        if (br_auto && heard != l.sel && br_n && br[l.sel].kind == E_WAV) {
            if (!sys_get_event(&e, BR_REST)) { heard = l.sel; pv_go(pv, l.sel); continue; }
        } else
            while (!sys_get_event(&e, 1000))
                sp_sync();
        if (e.type == EV_RELEASE) (void)sp_key_up(e.code);   /* (SHIFT held or not) */
        else if (e.type != EV_JOG) (void)sp_key(e.code);
        if ((d = ui_nav_delta(&e))) {
            pv_off(pv);
            if (br_max && e.type == EV_JOG && sp_down(SP_SHIFT)) {   /* the ones passed marked (back: unmarked) */
                for (; d; d += d < 0 ? 1 : -1) {
                    br_mark(l.sel, d > 0);
                    ui_list_move(&l, d > 0 ? 1 : -1);
                    br_mark(l.sel, d > 0);
                }
            } else ui_list_move(&l, br_auto && e.type == EV_JOG && sp_down(SP_MARK) ? 8 * d : d);
            continue;
        }
        if (ui_pressed(&e, K_STOP)) {     /* the preview stops; again: leave */
            if (pv_on) { pv_off(pv); continue; }
            return 0;
        }
        if (ui_pressed(&e, K_HOME) || ui_pressed(&e, K_MENU)) return 0;
        if (ui_pressed(&e, K_F1)) {       /* parent folder, or leave */
            pv_off(pv);
            char *p = strrchr(br_cwd, '/'), was[BR_NAME];
            if (!strcmp(br_cwd, "/") || !p) return 0;
            snprintf(was, sizeof was, "%s", p + 1);
            if (p == br_cwd) p[1] = 0; else *p = 0;
            br_load();
            ui_list_init(&l, br_n, 5);
            br_select(&l, was);
            heard = l.sel;
            continue;
        }
        if (!br_n) continue;
        if (pv && br[l.sel].kind == E_WAV && (ui_pressed(&e, K_F3) || ui_pressed(&e, K_PLAY))) {   /* hear it */
            heard = l.sel;
            pv_go(pv, l.sel);
            continue;
        }
        if (!(ui_pressed(&e, K_F4) || ui_pressed(&e, K_PLAY))) continue;
        pv_off(pv);
        if (br[l.sel].kind == E_DIR) {
            char p[BR_PATH + BR_NAME];
            if (!br_path(p, sizeof p, br[l.sel].name) || strlen(p) >= sizeof br_cwd) {
                ui_message("Path too long", br[l.sel].name, 0);
                continue;
            }
            strcpy(br_cwd, p);
            br_load();
            ui_list_init(&l, br_n, 5);
            heard = -1;
            continue;
        }
        if (br_max && sp_down(SP_SHIFT)) { br_mark(l.sel, !br[l.sel].mark); continue; }
        if (!br_marks) br[l.sel].mark = 1, br_marks = 1;   /* (none marked: this one) */
        if (!browse_picked(0, out, n)) { ui_message("Path too long", br[l.sel].name, 0); br_mark(l.sel, 0); continue; }
        return br_marks;
    }
}
