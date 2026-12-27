/*
 * System layer of the kernel: boot sequence (panel, SD, FAT), the
 * application task, global keys (POWER hold = power off) and the system
 * menu (status, USB mode, log, SD speed test, stock update / restart,
 * power off), which the application opens with the MENU key.
 */
#ifndef SYS_H
#define SYS_H

#include <stdint.h>
#include "kernel.h"

typedef void (*app_main_fn)(void);

void sys_start(const char *app_name, app_main_fn app);   /* before the scheduler */

/* Events for the application: like panel_get(), plus POWER hold handling. */
int  sys_get_event(struct panel_event *e, uint32_t timeout_ms);

int      sys_storage_ok(void);           /* card mounted */
uint32_t sys_storage_gen(void);          /* changes on every unmount / mount */
void     sys_menu(void);                 /* modal system menu */
/* (2.4) for the launcher: the USB mode's screen; the card looked for again (1 = mounted) */
void     sys_usb_mode(void);
int      sys_storage_retry(void);
/* the app's pad handler (REC1-8 press/release), so pads still sound on the
 * system screens that capture audio (Prueba de audio) */
void     sys_set_shutdown_hook(void (*fn)(void));   /* runs before power off (card mounted) */
void     sys_set_pad_handler(void (*fn)(const struct panel_event *e));
/* application entries in the system menu (up to 4, after Status):
 * label(buf) writes the text (e.g. "Import 16-bit: OFF"), fn runs when picked */
void     sys_add_app_item(void (*label)(char *buf, int n), void (*fn)(void));
void     sys_shutdown(void) __attribute__((noreturn));

#endif
