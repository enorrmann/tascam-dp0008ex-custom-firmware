/* PADLOOP: the SP-404MKII's controls (SP404.md), as the UI's logic knows them, and what a device gives for them.
 * app.c and the screens work on SP_* only; one file a device maps its panel to them (keymap_dp008.c here, the Zoom
 * R24's its own): the keys, their LEDs, the soft keys.  The dial is VALUE's turn (EV_JOG); the pads REC1-8.
 */
#ifndef SPKEYS_H
#define SPKEYS_H
#include <stdint.h>

enum {
    SP_NONE = -1,
    /* the SP's buttons */
    SP_SHIFT, SP_VALUE, SP_EXIT, SP_REMAIN, SP_HOLD, SP_DEL, SP_COPY,
    SP_REC, SP_RESAMPLE, SP_MARK, SP_PTN_SELECT, SP_PTN_EDIT, SP_REC_SET, SP_START_END, SP_PITCH,
    SP_BPM_SYNC, SP_GATE, SP_LOOP, SP_REVERSE, SP_ROLL, SP_EXT_SRC, SP_BUS_FX,
    SP_FX1, SP_FX2, SP_FX3, SP_FX4, SP_FX5, SP_MFX,   /* FILTER+DRIVE .. DJFX LOOPER (DIRECT FX 1-5: here BUS FX held +
                                           * pads 1-5), MFX */
    SP_BANK_DN, SP_BANK_UP,               /* the bank buttons, as - / + */
    SP_PADS_HI,                           /* held with SHIFT: SHIFT + pad 9-16 (8 pads); alone: the soft keys' page */
    /* the device's own (no SP button) */
    SP_PLAY, SP_STOP, SP_REW, SP_FF,      /* the pattern's transport */
    SP_UP, SP_DOWN,                       /* a list's rows */
    SP_PROJECT,                           /* the project menu */
    SP_FOOT,                              /* the footswitch: the looper */
    SP_N
};

/* the keys as the screens name them */
#define T_VALUE  "MENU"                   /* VALUE pressed (the jog has no push) */
#define T_EXIT   "HOME"
#define T_SHIFT  "ASSIGN"
#define T_REC    "REC"
#define T_REMAIN "IO"
#define T_PTNSEL "PHANTOM"
#define T_DEL    "F4"                     /* on a screen of its own */
#define T_ROWS   "ASSIGN+<< >>"           /* SP_UP / SP_DOWN on a screen of its own */

/* where the UI is: keys that change with it (<<| |>>: the banks, or a page's rows) */
enum { CTX_TOP, CTX_PAGE, CTX_MODAL };
void sp_context(int ctx);

int  sp_key(uint8_t code);                /* a key pressed: its SP control now (remembered until it is let go) */
int  sp_key_up(uint8_t code);             /* a key let go: the control its press was */
int  sp_code(int sp);                     /* a key's panel code for it, 0 none */
int  sp_down(int sp);                     /* its key held, as of the last event taken (sp_key, sp_key_up) */
void sp_sync(void);                       /* no event waits: the keys held as the panel has them (a dialog took some) */
int  sp_pad(uint8_t code);                /* a pad's key: 0..7, -1 no pad */
int  sp_pad_down(int k);                  /* on the panel now */
uint32_t sp_state(void);                  /* all the panel's keys now: another value when one moved */
int  sp_soft(int i);                      /* soft key i (0..3) now */
void sp_soft_page(void);                  /* the soft keys' other page */
void sp_led(int sp, int mode);            /* its key's LED (LED_OFF / LED_ON / LED_BLINK / LED_FAST), if it has one */
void dev_pad_led(int k, int mode);        /* pad k's LED */

#endif
