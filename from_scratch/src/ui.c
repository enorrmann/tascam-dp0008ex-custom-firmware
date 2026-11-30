/*
 * User interface: boot checklist, menu and test/utility screens.
 *
 * Keys: jog (or <<| / |>>) moves, F1..F4 are the soft keys on the bottom
 * row, HOME goes back to the menu, POWER held 1.5 s switches off.
 */
#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ff.h"

enum { S_MENU, S_STATUS, S_FILES, S_VIEW, S_PANEL, S_FADERS, S_LEDS, S_LOG, S_REBOOT, S_USB, S_UPDATE, S_COUNT };

static int screen = S_MENU;
static int dirty = 1;

/* ------------------------------------------------------------------ */
/* shared state */
static char  last_key[TEXT_COLS + 1] = "-";
static uint32_t power_down_at;              /* ms when POWER went down, 0 = up */
static int   power_seen_up;

static int   storage_state;                 /* 0 none, 1 ata ok, 2 mounted */
static uint32_t free_mb = 0xffffffff;

/* ------------------------------------------------------------------ */
static void title(const char *t)
{
    gfx_fill(0, 0, LCD_W, FONT_H, 0);
    gfx_text(0, 0, t);
    gfx_line_inv(0);
}

/* Scrollable list in rows 1..6 */
#define LIST_ROWS 6
struct list { int sel, top, n; };

static void list_move(struct list *l, int d)
{
    if (!l->n) return;
    l->sel += d;
    if (l->sel < 0) l->sel = 0;
    if (l->sel >= l->n) l->sel = l->n - 1;
    if (l->sel < l->top) l->top = l->sel;
    if (l->sel >= l->top + LIST_ROWS) l->top = l->sel - LIST_ROWS + 1;
}

static int nav_delta(const struct panel_event *e)
{
    if (e->type == EV_JOG) return e->value;
    if (e->type == EV_PRESS || e->type == EV_REPEAT) {
        if (e->code == K_REW) return -1;
        if (e->code == K_FFWD) return 1;
    }
    return 0;
}

static int pressed(const struct panel_event *e, uint8_t code)
{
    return e->type == EV_PRESS && e->code == code;
}

/* ------------------------------------------------------------------ */
/* menu */
static const char *const menu_items[] = {
    "Estado", "Archivos SD", "Modo USB", "Panel / teclas", "Potes",
    "LEDs", "Log", "Modo update (TASCAM)", "Reiniciar (TASCAM)", "Apagar",
};
#define MENU_N (int)(sizeof menu_items / sizeof menu_items[0])
static struct list menu = { 0, 0, MENU_N };

static void menu_draw(void)
{
    int i;
    title(KERNEL_NAME " " KERNEL_VERSION);
    for (i = 0; i < LIST_ROWS && menu.top + i < MENU_N; i++) {
        gfx_printf(1, i + 1, "%s", menu_items[menu.top + i]);
        if (menu.top + i == menu.sel)
            gfx_line_inv(i + 1);
    }
    gfx_softkeys("", "", "", "ENTRA");
}

static void files_enter(void);
static void shutdown(void);

static void menu_event(const struct panel_event *e)
{
    int d = nav_delta(e);
    if (d) { list_move(&menu, d); return; }
    if (pressed(e, K_F4) || pressed(e, K_PLAY)) {
        switch (menu.sel) {
        case 0: screen = S_STATUS; break;
        case 1: files_enter(); break;
        case 2: screen = S_USB; break;
        case 3: screen = S_PANEL; break;
        case 4: screen = S_FADERS; break;
        case 5: screen = S_LEDS; break;
        case 6: screen = S_LOG; break;
        case 7: screen = S_UPDATE; break;
        case 8: screen = S_REBOOT; break;
        case 9: shutdown(); break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* status */
static void status_draw(void)
{
    uint32_t t = uptime_ms() / 1000;
    title("Estado");
    gfx_printf(0, 1, "Uptime %u:%02u:%02u", t / 3600, t / 60 % 60, t % 60);
    gfx_printf(0, 2, "Heap libre %uK", (unsigned)(xPortGetFreeHeapSize() / 1024));
    if (sd.present) {
        gfx_printf(0, 3, "SD %s %s", sd.name, sd.sdhc ? "SDHC" : "SD");
        gfx_printf(0, 4, "%u MB  r%u w%u", sd.sectors / 2048, sd_stat_reads(), sd_stat_writes());
    } else {
        gfx_printf(0, 3, "SD: no detectada");
    }
    if (storage_state == 2) {
        if (free_mb != 0xffffffff)
            gfx_printf(0, 5, "FAT ok, libre %uMB", free_mb);
        else
            gfx_printf(0, 5, "FAT ok (F3: libre)");
    } else {
        gfx_printf(0, 5, "FAT: sin montar");
    }
    gfx_printf(0, 6, "Jog %d %s", (int)panel_jog_total(), last_key);
    gfx_softkeys("VOLVER", "", "LIBRE", "");
}

static void status_event(const struct panel_event *e)
{
    if (pressed(e, K_F1)) screen = S_MENU;
    if (pressed(e, K_F3) && storage_state == 2) {
        DWORD nclst;
        FATFS *fs;
        title("Calculando...");
        lcd_flush();
        if (f_getfree("", &nclst, &fs) == FR_OK)
            free_mb = (uint32_t)nclst * fs->csize / 2048;
    }
}

/* ------------------------------------------------------------------ */
/* file browser (the UI keeps the current path: FF_FS_RPATH = 0) */
#define MAX_ENTRIES 160
#define NAME_LEN    48
static struct entry { char name[NAME_LEN]; uint32_t size; uint8_t dir; } entries[MAX_ENTRIES];
static struct list files;
static char cwd[96] = "/";
static FRESULT files_err;

static void files_load(void)
{
    DIR d;
    FILINFO fi;
    files.n = files.sel = files.top = 0;
    files_err = f_opendir(&d, cwd);
    if (files_err != FR_OK)
        return;
    while (files.n < MAX_ENTRIES && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        struct entry *en = &entries[files.n++];
        strncpy(en->name, fi.fname, NAME_LEN - 1);
        en->name[NAME_LEN - 1] = 0;
        en->size = fi.fsize;
        en->dir = (fi.fattrib & AM_DIR) != 0;
    }
    f_closedir(&d);
}

/* cwd + "/" + name into buf; 0 if it does not fit */
static int path_join(char *buf, size_t n, const char *name)
{
    size_t a = strlen(cwd), b = strlen(name);
    int slash = a > 1;
    if (a + slash + b + 1 > n)
        return 0;
    strcpy(buf, cwd);
    if (slash) strcat(buf, "/");
    strcat(buf, name);
    return 1;
}

static void files_enter(void)
{
    screen = S_FILES;
    if (storage_state == 2)
        files_load();
}

static void fmt_size(char *b, size_t n, uint32_t s)
{
    if (s < 10000)               snprintf(b, n, "%u", s);
    else if (s < 10000UL * 1024) snprintf(b, n, "%uK", s / 1024);
    else                         snprintf(b, n, "%uM", s / (1024 * 1024));
}

static void files_draw(void)
{
    int i;
    char sz[8];
    title(cwd);
    if (storage_state != 2) {
        gfx_printf(0, 2, "Tarjeta sin montar");
        gfx_printf(0, 3, "(ver Log)");
    } else if (files_err != FR_OK) {
        gfx_printf(0, 2, "Error: %s", fs_strerror(files_err));
    } else if (!files.n) {
        gfx_printf(0, 2, "(vacio)");
    }
    for (i = 0; i < LIST_ROWS && files.top + i < files.n; i++) {
        struct entry *en = &entries[files.top + i];
        if (en->dir)
            snprintf(sz, sizeof sz, "<DIR>");
        else
            fmt_size(sz, sizeof sz, en->size);
        gfx_printf(0, i + 1, "%-15.15s%6s", en->name, sz);
        if (files.top + i == files.sel)
            gfx_line_inv(i + 1);
    }
    gfx_softkeys("ARRIBA", "", "VER", "ABRE");
}

/* text viewer: first VIEW_MAX bytes of a file, wrapped */
#define VIEW_MAX 4096
static char view_buf[VIEW_MAX + 1];
static uint16_t view_line[VIEW_MAX / 2];
static int view_lines, view_top;
static char view_name[NAME_LEN];

static void view_open(const char *name)
{
    FIL f;
    UINT br = 0;
    int i, col = 0;
    char path[sizeof cwd + NAME_LEN];
    strncpy(view_name, name, NAME_LEN - 1);
    view_lines = view_top = 0;
    view_buf[0] = 0;
    if (path_join(path, sizeof path, name) && f_open(&f, path, FA_READ) == FR_OK) {
        f_read(&f, view_buf, VIEW_MAX, &br);
        f_close(&f);
    }
    view_buf[br] = 0;
    view_line[view_lines++] = 0;
    for (i = 0; i < (int)br; i++) {
        char c = view_buf[i];
        if (c == '\n' || col == TEXT_COLS) {
            if (view_lines < (int)(sizeof view_line / sizeof view_line[0]))
                view_line[view_lines++] = (uint16_t)(c == '\n' ? i + 1 : i);
            col = (c == '\n') ? 0 : 1;
        } else {
            col++;
        }
    }
    screen = S_VIEW;
}

static void view_draw(void)
{
    int i, j;
    title(view_name);
    for (i = 0; i < LIST_ROWS + 1 && view_top + i < view_lines; i++) {
        char l[TEXT_COLS + 1];
        const char *p = view_buf + view_line[view_top + i];
        for (j = 0; j < TEXT_COLS && p[j] && p[j] != '\n'; j++)
            l[j] = ((uint8_t)p[j] >= 0x20 && (uint8_t)p[j] < 0x7f) ? p[j] : (p[j] == '\r' ? ' ' : '.');
        l[j] = 0;
        gfx_text(0, (i + 1) * FONT_H, l);
    }
}

static void view_event(const struct panel_event *e)
{
    view_top += nav_delta(e);
    if (view_top > view_lines - 7) view_top = view_lines - 7;
    if (view_top < 0) view_top = 0;
    if (pressed(e, K_F1) || pressed(e, K_F3)) screen = S_FILES;
}

static void files_event(const struct panel_event *e)
{
    int d = nav_delta(e);
    if (d) { list_move(&files, d); return; }
    if (storage_state != 2) {
        if (pressed(e, K_F1)) screen = S_MENU;
        return;
    }
    if (pressed(e, K_F1)) {
        char *p = strrchr(cwd, '/');
        if (strcmp(cwd, "/") == 0 || !p) {
            screen = S_MENU;
        } else {
            if (p == cwd) p[1] = 0; else *p = 0;
            files_load();
        }
        return;
    }
    if (!files.n)
        return;
    struct entry *en = &entries[files.sel];
    if (pressed(e, K_F4) || pressed(e, K_PLAY)) {
        if (en->dir) {
            char path[sizeof cwd];
            if (path_join(path, sizeof path, en->name)) {
                strcpy(cwd, path);
                files_load();
            }
        } else {
            view_open(en->name);
        }
    }
    if (pressed(e, K_F3) && !en->dir)
        view_open(en->name);
}

/* ------------------------------------------------------------------ */
/* panel test */
static void panel_draw(void)
{
    uint32_t m = panel_misc_inputs();
    title("Panel (HOME sale)");
    gfx_printf(0, 1, "Ult: %s", last_key);
    gfx_printf(0, 2, "Jog total %d", (int)panel_jog_total());
    gfx_printf(0, 3, "Matriz %08x", (unsigned)panel_keys_down());
    gfx_printf(0, 4, "PWR %d FOOT %d SW19 %d", (int)(m & 1), (int)((m >> 1) & 1),
               (m & SW19_BIT) != 0);
    gfx_printf(0, 5, "SDdet %d tapa %d USB %d", (m & SD_DET_BIT) != 0, (m & SD_DOOR_BIT) != 0,
               (m & USB_DET_BIT) != 0);
    gfx_printf(0, 6, "JogAB %d%d scans %u", (m & JOG_A_BIT) != 0, (m & JOG_B_BIT) != 0,
               (unsigned)panel_scans());
    gfx_printf(0, 7, "GPIO %08x", (unsigned)GPIO_READ);
}

/* ------------------------------------------------------------------ */
/* faders: 28 controls, 4 per row, row label = first id */
static int fader_raw_mode;

static void faders_draw(void)
{
    int r, c, last = panel_fader_last(1000);
    panel_fader_log(1);
    if (!fader_raw_mode) {
        /* named view: one row per track */
        gfx_printf(0, 0, "P VOL PAN REV");
        for (r = 0; r < 7; r++)
            gfx_printf(0, r + 1, "%d %3d %3d %3d", r + 1, panel_pot(r, POT_VOL),
                       panel_pot(r, POT_PAN), panel_pot(r, POT_REV));
        gfx_printf(15, 0, "MASTER");
        gfx_printf(16, 1, "%3d", panel_master());
        gfx_printf(15, 3, "pista8");
        gfx_printf(14, 4, "V %3d", panel_pot(7, POT_VOL));
        gfx_printf(14, 5, "P %3d", panel_pot(7, POT_PAN));
        gfx_printf(14, 6, "R %3d", panel_pot(7, POT_REV));
        gfx_softkeys("VOLVER", "", "", "IDS");
        return;
    }
    for (r = 0; r < 7; r++) {
        gfx_printf(0, r, "%02d", r * 4);
        for (c = 0; c < 4; c++) {
            int id = r * 4 + c;
            gfx_printf(3 + c * 4 + (c ? 1 : 0), r, "%03x", panel_fader_raw(id));
            if (id == last)               /* just moved: highlight */
                gfx_invert((3 + c * 4 + (c ? 1 : 0)) * FONT_W - 1, r * FONT_H, 3 * FONT_W + 1, FONT_H);
        }
    }
    gfx_softkeys("VOLVER", "", "", "NOMBRE");
}

static void faders_event(const struct panel_event *e)
{
    if (pressed(e, K_F1)) { screen = S_MENU; panel_fader_log(0); }
    if (pressed(e, K_F4)) fader_raw_mode ^= 1;
}

/* ------------------------------------------------------------------ */
/* LEDs */
static int led_sel = 0;              /* 0..LED_COUNT-1, LED_COUNT = GPIO8 */
static int led_gpio_on;
static const char *const mode_name[] = { "apagado", "fijo", "parpadeo", "rapido" };

static void leds_draw(void)
{
    title("LEDs (jog elige)");
    if (led_sel < LED_COUNT) {
        gfx_printf(0, 2, "LED: %s", led_name(led_sel));
        gfx_printf(0, 3, "modo: %s", mode_name[led_get(led_sel)]);
    } else {
        gfx_printf(0, 2, "LED: GPIO8 (?)");
        gfx_printf(0, 3, "modo: %s", led_gpio_on ? "fijo" : "apagado");
    }
    gfx_printf(0, 5, "F2/F3 cambia modo");
    gfx_softkeys("VOLVER", "<MODO", "MODO>", "TODOS");
}

static void leds_event(const struct panel_event *e)
{
    int d = nav_delta(e), i;
    if (d) {
        led_sel += d;
        if (led_sel < 0) led_sel = 0;
        if (led_sel > LED_COUNT) led_sel = LED_COUNT;
    }
    if (pressed(e, K_F1)) screen = S_MENU;
    if (pressed(e, K_F2) || pressed(e, K_F3)) {
        if (led_sel < LED_COUNT) {
            int m = (led_get(led_sel) + (pressed(e, K_F3) ? 1 : 3)) & 3;
            led_set(led_sel, m);
        } else {
            led_gpio_on ^= 1;
            panel_led_gpio(led_gpio_on);
        }
    }
    if (pressed(e, K_F4)) {            /* all on, or all back to off */
        int any = 0;
        for (i = 0; i < LED_COUNT; i++) any |= led_get(i) != LED_OFF && i != LED_POWER;
        for (i = 0; i < LED_COUNT; i++)
            if (i != LED_POWER) led_set(i, any ? LED_OFF : LED_ON);
    }
}

/* ------------------------------------------------------------------ */
/* log */
static int log_top = -1;     /* -1 = follow the end */
static char log_msg[TEXT_COLS + 1];

/* 3 log lines per screen, each over 2 rows (lines are up to 39 chars) */
#define LOG_PER_SCREEN 3
static void log_draw(void)
{
    int n = klog_count(), i, top = log_top;
    if (top < 0 || top > n - LOG_PER_SCREEN) top = n - LOG_PER_SCREEN;
    if (top < 0) top = 0;
    title(log_msg[0] ? log_msg : "Log");
    for (i = 0; i < LOG_PER_SCREEN && top + i < n; i++) {
        const char *l = klog_line(top + i);
        gfx_printf(0, 1 + 2 * i, "%.21s", l);
        if (strlen(l) > TEXT_COLS)
            gfx_printf(1, 2 + 2 * i, "%.20s", l + TEXT_COLS);
    }
    gfx_softkeys("VOLVER", "", "", "GUARDA");
}

static void log_event(const struct panel_event *e)
{
    int d = nav_delta(e), n = klog_count();
    if (d) {
        if (log_top < 0) log_top = n - LOG_PER_SCREEN;
        log_top += d;
        if (log_top < 0) log_top = 0;
        if (log_top >= n - LOG_PER_SCREEN) log_top = -1;
    }
    if (pressed(e, K_F1)) { screen = S_MENU; log_msg[0] = 0; }
    if (pressed(e, K_F4)) {
        int fr = fs_log_append("/KERNEL.LOG");
        klog("guardar KERNEL.LOG: %s", fs_strerror(fr));
        snprintf(log_msg, sizeof log_msg, "KERNEL.LOG: %s", fs_strerror(fr));
    }
}

/* ------------------------------------------------------------------ */
/* before handing the machine back to the stock firmware */
static void leave_kernel(void)
{
    if (usb_active())
        usb_off();
    gfx_clear();
    gfx_text(18, 28, "Reiniciando...");
    lcd_flush();
    klog("reinicio a TASCAM");
    fs_unmount();
    sd_release();
    led_set(LED_POWER, LED_FAST);
    delay_ms(300);
}

/* ------------------------------------------------------------------ */
/* reboot */
static void reboot_draw(void)
{
    title("Reiniciar");
    gfx_printf(0, 2, "Vuelve al firmware");
    gfx_printf(0, 3, "Arranca el firmware");
    gfx_printf(0, 4, "TASCAM normal, sin");
    gfx_printf(0, 5, "apagar el equipo.");
    gfx_softkeys("NO", "", "", "SI");
}

static void reboot_event(const struct panel_event *e)
{
    if (pressed(e, K_F1)) screen = S_MENU;
    if (pressed(e, K_F4)) {
        leave_kernel();
        hw_reboot_stock(0);
    }
}

/* ------------------------------------------------------------------ */
/* UPDATE MODE of the stock firmware, without power cycling */
static void update_draw(void)
{
    title("Modo update");
    gfx_printf(0, 1, "Reinicia en el UPDATE");
    gfx_printf(0, 2, "MODE de TASCAM.");
    gfx_printf(0, 3, "El .101 tiene que");
    gfx_printf(0, 4, "estar en UTILITY");
    gfx_printf(0, 5, "(copialo con USB).");
    gfx_softkeys("NO", "", "", "SI");
}

static void update_event(const struct panel_event *e)
{
    if (pressed(e, K_F1)) screen = S_MENU;
    if (pressed(e, K_F4)) {
        leave_kernel();
        hw_reboot_stock(1);
    }
}

/* ------------------------------------------------------------------ */
/* USB mode: the card goes to the USB bridge, the kernel lets go of it */
static int usb_result = 1;     /* 1 = nothing yet, else usb_off() result */

static void usb_draw(void)
{
    title("Modo USB");
    if (usb_active()) {
        gfx_printf(0, 1, "La tarjeta esta en");
        gfx_printf(0, 2, "la PC (parte FAT).");
        gfx_printf(0, 4, "Expulsala en la PC");
        gfx_printf(0, 5, "y apreta SALIR.");
        gfx_printf(0, 6, "Cable: %s", usb_cable() ? "conectado" : "NO");
        gfx_softkeys("", "", "", "SALIR");
    } else {
        gfx_printf(0, 1, "Pasa la SD a la PC");
        gfx_printf(0, 2, "por USB.");
        gfx_printf(0, 4, "Cable: %s", usb_cable() ? "conectado" : "no detectado");
        if (usb_result != 1)
            gfx_printf(0, 5, "Ultima vuelta: %s", usb_result ? "ERROR" : "OK");
        gfx_softkeys("VOLVER", "", "", "USB");
    }
}

static void usb_event(const struct panel_event *e)
{
    if (usb_active()) {
        if (pressed(e, K_F4)) {
            title("Volviendo...");
            lcd_flush();
            usb_result = usb_off();
            storage_state = usb_result ? (sd.present ? 1 : 0) : 2;
            klog("USB: vuelta %d", usb_result);
        }
        return;                 /* HOME/others ignored while the PC has it */
    }
    if (pressed(e, K_F1))
        screen = S_MENU;
    if (pressed(e, K_F4)) {
        usb_on();
        storage_state = 0;
    }
}

/* ------------------------------------------------------------------ */
static void shutdown(void)
{
    if (usb_active())
        usb_off();
    led_set(LED_POWER, LED_FAST);
    gfx_clear();
    gfx_text(30, 28, "Apagando...");
    lcd_flush();
    klog("apagando");
    fs_unmount();
    delay_ms(300);
    hw_power_off();
}

static void (*const draw_fn[S_COUNT])(void) = {
    menu_draw, status_draw, files_draw, view_draw, panel_draw,
    faders_draw, leds_draw, log_draw, reboot_draw, usb_draw, update_draw,
};
static void (*const event_fn[S_COUNT])(const struct panel_event *) = {
    menu_event, status_event, files_event, view_event, NULL,
    faders_event, leds_event, log_event, reboot_event, usb_event, update_event,
};

/* ------------------------------------------------------------------ */
static void boot_line(int row, const char *what, const char *res)
{
    gfx_fill(0, row * FONT_H, LCD_W, FONT_H, 0);
    gfx_printf(0, row, "%-9s %.11s", what, res);
    lcd_flush();
}

static void storage_init(void)
{
    int r;
    char b[24];

    boot_line(3, "SD", "...");
    r = sd_init();
    if (r) {
        snprintf(b, sizeof b, "%s %d", sdh.step ? sdh.step : "?", r);
        boot_line(3, "SD", b);
        return;
    }
    storage_state = 1;
    snprintf(b, sizeof b, "%s %uMB", sd.name, (unsigned)(sd.sectors / 2048));
    boot_line(3, "SD", b);
    boot_line(4, "FAT", "...");
    r = fs_mount();
    if (r) {
        boot_line(4, "FAT", fs_strerror(r));
        return;
    }
    storage_state = 2;
    snprintf(b, sizeof b, "ok @%u", (unsigned)fs_volbase());
    boot_line(4, "FAT", b);

}

static void ui_task(void *arg)
{
    struct panel_event e;
    uint32_t t0;
    (void)arg;

    gfx_clear();
    title(KERNEL_NAME " " KERNEL_VERSION);
    boot_line(1, "FreeRTOS", tskKERNEL_VERSION_NUMBER);
    delay_ms(30);
    boot_line(2, "Panel", panel_scans() > 10 ? "ok" : "sin scan");

    storage_init();

    {
        char fl[16];
        flash_probe(fl, sizeof fl);
        boot_line(6, "Flash", fl);
    }
    gfx_printf(0, 7, "Tecla: menu");
    lcd_flush();
    t0 = uptime_ms();
    while (uptime_ms() - t0 < 4000) {
        if (panel_get(&e, 50) && e.type == EV_PRESS && e.code != K_POWER)
            break;
    }
    power_seen_up = (GPIO1_READ & POWER_KEY_BIT) == 0;

    for (;;) {
        if (dirty) {
            gfx_clear();
            draw_fn[screen]();
            lcd_flush();
            dirty = 0;
        }
        if (!panel_get(&e, 100)) {
            /* periodic refresh for live screens + POWER hold */
            if (power_down_at && uptime_ms() - power_down_at > 1500)
                shutdown();
            if (screen == S_STATUS || screen == S_PANEL || screen == S_FADERS || screen == S_LOG ||
                screen == S_USB)
                dirty = 1;
            continue;
        }
        if (e.type == EV_JOG)
            snprintf(last_key, sizeof last_key, "JOG %+d", e.value);
        else
            snprintf(last_key, sizeof last_key, "%s %s", key_name(e.code),
                     e.type == EV_PRESS ? "on" : e.type == EV_RELEASE ? "off" : "rep");
        dirty = 1;

        if (screen == S_PANEL && e.type != EV_JOG && key_led(e.code) >= 0 &&
            key_led(e.code) != LED_POWER)
            led_set(key_led(e.code), e.type == EV_RELEASE ? LED_OFF : LED_ON);
        if (e.code == K_POWER) {
            if (e.type == EV_RELEASE) { power_seen_up = 1; power_down_at = 0; }
            if (e.type == EV_PRESS && power_seen_up) power_down_at = uptime_ms() | 1;
            continue;
        }
        if (pressed(&e, K_HOME) && !usb_active()) {
            screen = S_MENU;
            panel_fader_log(0);
            continue;
        }
        if (event_fn[screen])
            event_fn[screen](&e);
    }
}

void ui_start(void)
{
    xTaskCreate(ui_task, "ui", 2048, NULL, 2, NULL);
}
