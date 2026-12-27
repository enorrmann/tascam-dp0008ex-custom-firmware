/* SPDX-License-Identifier: MIT
 * LOOPER: what ui/app.c takes from ui/boot.c. */
#ifndef APP_H
#define APP_H
void boot_check(void);                    /* CHECK=1 builds, before the audio starts (lp_init done) */
void boot_prefetch(void);                 /* the engine's samples by DMA3 */
#endif
