/*
 * Small UI toolkit on the 128x64 LCD (21 x 8 text cells): title bar, lists,
 * soft keys, modal dialogs (message, confirm, menu, text entry, progress).
 * Shared by the kernel's system screens and the application.
 *
 * Layout convention: row 0 = title (inverted), rows 1..6 = content,
 * row 7 = the four soft-key labels for F1..F4.
 */
#ifndef UIKIT_H
#define UIKIT_H

#include <stddef.h>
#include <stdint.h>
#include "kernel.h"

struct ui_list { int sel, top, n, rows; };

void ui_title(const char *t);
void ui_list_init(struct ui_list *l, int n, int rows);
void ui_list_move(struct ui_list *l, int d);
void ui_list_set(struct ui_list *l, int sel);
/* draws rows row0.. with item(idx, buf, 22) giving each line; inverts sel */
void ui_list_draw(const struct ui_list *l, int row0, void (*item)(int idx, char *buf, void *ctx), void *ctx);

int  ui_nav_delta(const struct panel_event *e);     /* jog, <<| / |>> */
int  ui_pressed(const struct panel_event *e, uint8_t code);
int  ui_pressed_rep(const struct panel_event *e, uint8_t code);   /* press or auto-repeat */

/* modal dialogs (they run their own event loop through sys_get_event) */
void ui_message(const char *title, const char *l1, const char *l2);    /* any key */
int  ui_confirm(const char *title, const char *l1, const char *l2);    /* 1 = SI */
int  ui_menu(const char *title, const char *const *items, int n, int sel);  /* index or -1 */
/* same, close_key (if not 0) also closes it with -1 */
int  ui_menu_k(const char *title, const char *const *items, int n, int sel, uint8_t close_key);
int  ui_text_input(const char *title, char *buf, size_t n);            /* 1 = OK */
void ui_progress(const char *title, const char *what, uint32_t done, uint32_t total);
void ui_bar(int x, int y, int w, int h, uint32_t v, uint32_t max);     /* horizontal bar */
/* (k2.1, OPTIMIZATIONS.md §0) a screen's live signature: redraw only when it changed.  ui_sig mixes a value in,
 * ui_sig_mem the bytes of a block (a struct the screen shows); start from UI_SIG0 */
#define UI_SIG0 0x811c9dc5u
static inline uint32_t ui_sig(uint32_t h, uint32_t v) { return (h ^ v) * 0x01000193u; }
uint32_t ui_sig_mem(uint32_t h, const void *p, uint32_t n);

#endif
