/*
 * TASCAM DP-008EX board wiring, recovered from the stock firmware
 * DP008E22.101 (v1.01 b22).  Each line names the stock function it comes
 * from so it can be re-checked with `fwkit/fw.py dis ADDR`.
 */
#ifndef BOARD_H
#define BOARD_H

#include "mcf5249.h"

/* Memory */
#define SDRAM_BASE      0x00000000UL
#define SDRAM_SIZE      0x00800000UL       /* 8 MB (DMR0 = 0x007c0001) */
/* (2.1) Each variable the data macros put in SRAM gets a section of its own (.sram.data.c<N>, N = __COUNTER__:
 * unique in the file), as -fdata-sections does for the rest: --gc-sections drops what a port never reaches.  The code
 * stays one section a file: calls inside it are PC-relative (jsr d16(pc), 4 B), across sections absolute (6 B; PADLOOP
 * +284 B of SRAM0 when every function had its own); code a port may not use gets a named section of its own
 * (audio.c .sram.text.input: SLOOP drops the input's 272 B).  (A declaration before the definition carries no
 * SRAM_* data macro: two sections would conflict.) */
#define KSEC_S2(x) #x
#define KSEC_S(x)  KSEC_S2(x)
#define KSEC(s)    s ".c" KSEC_S(__COUNTER__)
/* on-chip SRAM0 (RAMBAR0 0xA0000000, 32 KB, see kernel.ld) for the audio hot path */
#define SRAM_CODE __attribute__((section(".sram.text"), noinline))
#define SRAM_DATA __attribute__((section(KSEC(".sram.data")), aligned(4)))
/* on-chip SRAM1 (RAMBAR1 0xA0010000, 64 KB): the only SRAM the DMA can reach;
 * uninitialised buffers (NOLOAD, not cleared), see kernel.ld */
#define SRAM1_BSS __attribute__((section(KSEC(".sram1.bss")), aligned(16)))
/* SRAM1's top 12 KB, loaded and copied at boot as SRAM0 (kernel.ld .sram1x): hot code / initialised hot data */
#define SRAM1_CODE __attribute__((section(".sram1.text"), noinline))
#define SRAM1_DATA __attribute__((section(KSEC(".sram1.data")), aligned(4)))
/* SRAM1 0xA0017000..0xA0017FEF, 4 KB, NOLOAD (not cleared): CPU-only hot state the owner initialises */
#define SRAM1M_BSS __attribute__((section(KSEC(".sram1m.bss")), aligned(4)))
/* (1.61) The live vector table, for the vbr[n] = handler writes: _vectors (the SDRAM) or its copy at the start of
 * SRAM0 (start.S, when tools/rtsram.py had room for it: the vector read of every interrupt off the SDRAM). */
extern volatile uint32_t *kernel_vbr;
#define KERNEL_BASE     0x00600000UL       /* see kernel.ld / kboot; below it the
                                              stock SD driver state (0x219ae0..) */

/* ---- LCD: ST7565-type 128x64, on QSPI CS1 ----
 * init FUN_000347fc, page write FUN_0003421c, column offset +4 (ADC reverse) */
#define LCD_W           128
#define LCD_H           64
#define LCD_COL_OFFSET  4
#define LCD_A0_BIT      (1UL << 30)        /* GPIO_OUT, FUN_00033fa8 (1 = data) */
#define LCD_RST_BIT     (1UL << 31)        /* GPIO_OUT, FUN_000347fc (0 = reset) */
#define LCD_CONTRAST    0x28               /* FUN_000341f0(0x28) at boot */

/* QSPI setups used by the stock firmware (FUN_0000d3a4/d3f0/d438) */
#define QSPI_LCD_CMD_QMR   0xa304          /* master, 8 bit, CPOL=1 CPHA=1, baud 4 */
#define QSPI_LCD_DATA_QMR  0x8304          /* same, 16 bit */
#define QSPI_LCD_QDLYR     0x0101
#define QSPI_LCD_QCR       0x7d00          /* BITSE DT DSCK, CS1 low */
#define QSPI_LED_QMR       0x8004          /* master, 16 bit, mode 0, baud 4 */
#define QSPI_LED_QDLYR     0x1500
#define QSPI_LED_QCR       0x5e00          /* BITSE DSCK, CS0 low */
/* (1.59) the audio codec on CS2: the stock FUN_0000d35c set-up, queue start FUN_0000d4c0 (a register byte, then
 * its value(s), the register auto-incremented) */
#define QSPI_CODEC_QMR     0xa024          /* master, 8 bit, mode 0, baud 36: 1.02 us a bit (the stock's 18: 510 ns, under the
                                            * codec's 3 / (128 fS) = 531 ns at 44.1 kHz; qspi.c bus_quiet) */
#define QSPI_CODEC_QDLYR   0x1500
#define QSPI_CODEC_QCR     0xdb00          /* CONT BITSE DSCK, CS2 low */

/* ---- key matrix: 8 rows x 4 columns (FUN_0003314c, FUN_000337d8) ----
 * row select = 3 bits on GPIO1_OUT (bit0 -> 18, bit1 -> 12, bit2 -> 14),
 * the same lines drive the analog mux of the faders/knobs (FUN_00033e20).
 * columns = GPIO1_READ bits 4, 5, 16, 20, active low.
 * key code = table 0x33268[row*4 + col]. */
#define ROW_MASK        ((1UL << 18) | (1UL << 12) | (1UL << 14))
#define ROW_BITS(r)     ((((r) & 1) ? (1UL << 18) : 0) | (((r) & 2) ? (1UL << 12) : 0) | \
                         (((r) & 4) ? (1UL << 14) : 0))
#define COL_MASK        0x00110030UL

/* ---- other panel inputs ---- */
#define JOG_A_BIT       (1UL << 31)        /* GPIO_READ, FUN_000332d8 */
#define JOG_B_BIT       (1UL << 23)        /* GPIO_READ */
#define POWER_KEY_BIT   (1UL << 13)        /* GPIO1_READ, 1 = pressed (FUN_00033b20) */
#define FOOT_BIT        (1UL << 21)        /* GPIO1_READ (FUN_000339cc, polarity setting) */
#define SW19_BIT        (1UL << 19)        /* GPIO_READ (FUN_00033a84, event 6) */
#define USB_DET_BIT     (1UL << 12)        /* GPIO_READ (FUN_0000d704) */
#define SD_DET_BIT      (1UL << 7)         /* GPIO_READ (FUN_0000cecc) */
#define SD_DOOR_BIT     (1UL << 6)         /* GPIO_READ (FUN_0000cee8, 0 = ?) */

/* ---- audio output mute: GPIO_OUT bit 7, 1 = muted (FUN_0000d6cc) ---- */
#define AUDIO_MUTE_BIT  (1UL << 7)
/* ---- (1.59) the codec's input: GPIO_OUT bit 14 (channel A) / 17 (channel B), 1 = the built-in mic, 0 = the
 *      INPUT jack (FUN_0000db10, the stock INPUT SETTING) ---- */
#define MIC_A_BIT       (1UL << 14)
#define MIC_B_BIT       (1UL << 17)
/* ---- effects DSP reset: GPIO_OUT bit 5, 0 = held in reset (FUN_0000d2dc,
 *      loader FUN_ffe01300 writes GPIO_OUT = 0x380) ---- */
#define DSP_RUN_BIT     (1UL << 5)

/* ---- power latch: GPIO1_OUT bit 17, 0 = keep on (FUN_0000d77c) ---- */
#define POWER_HOLD_BIT  (1UL << 17)
/* ---- LED next to the shift register (GPIO_OUT bit 8, FUN_000336c4) ---- */
#define LED_GPIO_BIT    (1UL << 8)
/* ---- LED shift register output enable: GPIO1_OUT bit 25, 0 = enabled.
 * The flash loader leaves it at 1; the stock app_entry clears it at the very
 * end (FUN_00033cc4 sends 0x7fff, then FUN_0000d64c(1)).  With the direct
 * boot the kernel starts before that point and has to do it itself. */
#define LED_OE_BIT      (1UL << 25)

/* ---- SD card: native SD through the MCF5249 flash media interface
 * (0x80000460-0x8000047c), driver in SRAM 0xa001d530 (see src/sd.c).
 * There is NO ATA device on the DP-008EX: the stock ATA code is unused
 * (IDECONFIG and CS2 stay unconfigured; v0.1-0.5 hung reading 0x2000001c). */

/* ---- tick timer: TIMER1 exactly as the stock RTOS (FUN_00052ce8) ----
 * prescaler 250, reference 0x116, bus clock -> about 1 ms. */
#define TICK_TMR        0xf93b
#define TICK_TRR        0x0116
#define TICK_IRQ_LEVEL  3                  /* ICR2 = 0x8c in the stock firmware */

/* ---- key codes (stock test mode name table at 0x352cc) ---- */
enum {
    K_F1 = 0x00, K_F2, K_F3, K_F4, K_MENU, K_TUNER, K_METRO, K_HISTORY,
    K_RECMODE, K_PHANTOM, K_ASSIGN, K_INPUT, K_REVERB, K_EQ, K_HOME, K_STOP,
    K_PLAY, K_REC, K_REW, K_FFWD, K_REPEAT, K_IO, K_UNREDO,
    K_REC1, K_REC2, K_REC3, K_REC4, K_REC5, K_REC6, K_REC7, K_REC8,
    K_POWER = 0x1f, K_FOOT = 0x21, K_NONE = 0x22,
    K_JOG = 0x40          /* virtual: jog wheel event, value = +/- steps */
};
/* panel labels that differ from the stock test-mode names (checked on the unit) */
#define K_TRACK_EDIT K_HISTORY             /* 0x07: key printed TRACK EDIT */

#endif
