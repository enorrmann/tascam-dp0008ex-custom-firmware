/* UI toolkit (see uikit.h). */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "uikit.h"
#include "sys.h"

void ui_title(const char *t)
{
    gfx_fill(0, 0, LCD_W, FONT_H, 0);
    gfx_printf(0, 0, "%.21s", t);
    gfx_line_inv(0);
}

void ui_list_init(struct ui_list *l, int n, int rows)
{
    l->n = n;
    l->rows = rows;
    l->sel = l->top = 0;
}

void ui_list_move(struct ui_list *l, int d)
{
    if (!l->n) { l->sel = l->top = 0; return; }
    l->sel += d;
    if (l->sel < 0) l->sel = 0;
    if (l->sel >= l->n) l->sel = l->n - 1;
    if (l->sel < l->top) l->top = l->sel;
    if (l->sel >= l->top + l->rows) l->top = l->sel - l->rows + 1;
}

void ui_list_set(struct ui_list *l, int sel)
{
    l->sel = 0;
    l->top = 0;
    ui_list_move(l, sel);
}

void ui_list_draw(const struct ui_list *l, int row0, void (*item)(int, char *, void *), void *ctx)
{
    int i;
    char b[TEXT_COLS + 2];
    for (i = 0; i < l->rows && l->top + i < l->n; i++) {
        b[0] = 0;
        item(l->top + i, b, ctx);
        b[TEXT_COLS] = 0;
        gfx_printf(0, row0 + i, "%s", b);
        if (l->top + i == l->sel)
            gfx_line_inv(row0 + i);
    }
}

int ui_nav_delta(const struct panel_event *e)
{
    if (e->type == EV_JOG) return e->value;
    if (e->type == EV_PRESS || e->type == EV_REPEAT) {
        if (e->code == K_REW) return -1;
        if (e->code == K_FFWD) return 1;
    }
    return 0;
}

int ui_pressed(const struct panel_event *e, uint8_t code)
{
    return e->type == EV_PRESS && e->code == code;
}

int ui_pressed_rep(const struct panel_event *e, uint8_t code)
{
    return (e->type == EV_PRESS || e->type == EV_REPEAT) && e->code == code;
}

static void wrap2(const char *l1, const char *l2)
{
    if (l1) gfx_printf(0, 2, "%.21s", l1);
    if (l2) gfx_printf(0, 3, "%.21s", l2);
}

void ui_message(const char *title, const char *l1, const char *l2)
{
    struct panel_event e;
    gfx_clear();
    ui_title(title);
    wrap2(l1, l2);
    gfx_softkeys("", "", "", "OK");
    lcd_flush();
    for (;;)
        if (sys_get_event(&e, 1000) && e.type == EV_PRESS && e.code != K_POWER)
            return;
}

int ui_confirm(const char *title, const char *l1, const char *l2)
{
    struct panel_event e;
    gfx_clear();
    ui_title(title);
    wrap2(l1, l2);
    gfx_softkeys("NO", "", "", "YES");
    lcd_flush();
    for (;;) {
        if (!sys_get_event(&e, 1000))
            continue;
        if (ui_pressed(&e, K_F4)) return 1;
        if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_STOP)) return 0;
    }
}

struct menu_ctx { const char *const *items; };
static void menu_item(int i, char *b, void *ctx)
{
    snprintf(b, TEXT_COLS + 1, " %s", ((struct menu_ctx *)ctx)->items[i]);
}

int ui_menu(const char *title, const char *const *items, int n, int sel)
{
    return ui_menu_k(title, items, n, sel, 0);
}

int ui_menu_k(const char *title, const char *const *items, int n, int sel, uint8_t close_key)
{
    struct panel_event e;
    struct ui_list l;
    struct menu_ctx c = { items };
    int d;
    ui_list_init(&l, n, 6);
    ui_list_set(&l, sel);
    for (;;) {
        gfx_clear();
        ui_title(title);
        ui_list_draw(&l, 1, menu_item, &c);
        gfx_softkeys("BACK", GFX_UP, GFX_DOWN, "PICK");
        lcd_flush();
        while (!sys_get_event(&e, 1000))
            ;
        if ((d = ui_nav_delta(&e))) { ui_list_move(&l, d); continue; }
        if (ui_pressed_rep(&e, K_F2)) { ui_list_move(&l, -1); continue; }
        if (ui_pressed_rep(&e, K_F3)) { ui_list_move(&l, 1); continue; }
        if (ui_pressed(&e, K_F4) || ui_pressed(&e, K_PLAY)) return n ? l.sel : -1;
        if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME) || ui_pressed(&e, K_STOP)) return -1;
        if (close_key && ui_pressed(&e, close_key)) return -1;
    }
}

/* Name entry: jog changes the character under the cursor, <<| / |>> move
 * the cursor, F2 deletes, F3 inserts a space, F4 OK, F1 cancels. */
static const char charset[] =
    " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.()#+&!";

int ui_text_input(const char *title, char *buf, size_t n)
{
    struct panel_event e;
    char t[40];
    int cur, len, i;
    if (n > sizeof t) n = sizeof t;
    strncpy(t, buf, n - 1);
    t[n - 1] = 0;
    len = (int)strlen(t);
    cur = len < (int)n - 1 ? len : len - 1;
    if (cur < 0) cur = 0;
    for (;;) {
        int scroll = cur > 19 ? cur - 19 : 0;
        gfx_clear();
        ui_title(title);
        gfx_printf(0, 2, "%.20s", t + scroll);
        if (cur - scroll < 21)
            gfx_invert((cur - scroll) * FONT_W, 2 * FONT_H, FONT_W, FONT_H);
        gfx_printf(0, 4, "Jog: char  <<|>>:move");
        gfx_softkeys("CANCL", "DEL", "SPACE", "OK");
        lcd_flush();
        while (!sys_get_event(&e, 1000))
            ;
        if (e.type == EV_JOG) {
            const char *p;
            char c = cur < len ? t[cur] : ' ';
            int k;
            p = strchr(charset, c);
            k = p ? (int)(p - charset) : 0;
            k = (k + e.value) % (int)(sizeof charset - 1);
            if (k < 0) k += sizeof charset - 1;
            if (cur >= len) {                 /* typing past the end appends */
                if (len >= (int)n - 1) continue;
                t[len++] = ' ';
                t[len] = 0;
            }
            t[cur] = charset[k];
            continue;
        }
        if (ui_pressed_rep(&e, K_REW) && cur > 0) cur--;
        if (ui_pressed_rep(&e, K_FFWD) && cur < len && cur < (int)n - 2) cur++;
        if (ui_pressed(&e, K_F2) && cur < len) {
            for (i = cur; i < len; i++) t[i] = t[i + 1];
            len--;
        }
        if (ui_pressed(&e, K_F3) && len < (int)n - 1) {
            for (i = len; i >= cur; i--) t[i + 1] = t[i];
            t[cur] = ' ';
            len++;
        }
        if (ui_pressed(&e, K_F1) || ui_pressed(&e, K_HOME)) return 0;
        if (ui_pressed(&e, K_F4)) {
            while (len && t[len - 1] == ' ') t[--len] = 0;      /* trim */
            if (!len) continue;
            strcpy(buf, t);
            return 1;
        }
    }
}

void ui_bar(int x, int y, int w, int h, uint32_t v, uint32_t max)
{
    int f;
    gfx_rect(x, y, w, h);
    if (!max) return;
    if (v > max) v = max;
    f = (int)(max > 0xffffff ? v / (max / (uint32_t)(w - 2) + 1) : v * (uint32_t)(w - 2) / max);
    if (f > 0) gfx_fill(x + 1, y + 1, f, h - 2, 1);
}

void ui_progress(const char *title, const char *what, uint32_t done, uint32_t total)
{
    gfx_clear();
    ui_title(title);
    gfx_printf(0, 2, "%.21s", what);
    ui_bar(4, 36, LCD_W - 8, 9, done >> 8, total >> 8);
    lcd_flush();
}

uint32_t ui_sig_mem(uint32_t h, const void *p, uint32_t n)
{
    const uint8_t *b = p;
    while (n--)
        h = ui_sig(h, *b++);
    return h;
}
