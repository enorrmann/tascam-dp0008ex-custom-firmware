/*
 * MCF5249 on-chip registers, as mapped on the TASCAM DP-008EX.
 *
 * The flash reset handler (0xFFE00040) sets MBAR = 0x40000000 and
 * MBAR2 = 0x80000000, RAMBAR0 = 0xA0000000, RAMBAR1 = 0xA0010000.
 * Offsets follow the MCF5249 user manual (and Rockbox mcf5249.h, which
 * uses the same chip with MBAR at 0x40000000).
 */
#ifndef MCF5249_H
#define MCF5249_H

#include <stdint.h>

#define MBAR    0x40000000UL
#define MBAR2   0x80000000UL

#define REG8(a)   (*(volatile uint8_t  *)(a))
#define REG16(a)  (*(volatile uint16_t *)(a))
#define REG32(a)  (*(volatile uint32_t *)(a))

/* ---- SIM (MBAR) ---- */
#define RSR     REG8 (MBAR + 0x000)
#define SYPCR   REG8 (MBAR + 0x001)   /* write-once after reset */
#define SWIVR   REG8 (MBAR + 0x002)
#define SWSR    REG8 (MBAR + 0x003)
#define MPARK   REG8 (MBAR + 0x00c)
#define IPR     REG32(MBAR + 0x040)
#define IMR     REG32(MBAR + 0x044)   /* 1 = masked */
#define ICR(n)  REG8 (MBAR + 0x04c + (n))  /* 0 SWT, 1 T0, 2 T1, 3 I2C, 4 UART0, 5 UART1, 6-9 DMA0-3, 10 QSPI */

#define IMR_SWT     (1UL << 8)
#define IMR_TIMER0  (1UL << 9)
#define IMR_TIMER1  (1UL << 10)
#define IMR_I2C     (1UL << 11)
#define IMR_UART0   (1UL << 12)
#define IMR_UART1   (1UL << 13)
#define IMR_DMA(n)  (1UL << (14 + (n)))
#define IMR_QSPI    (1UL << 18)

/* ICR: AVEC | IL(level) | IP(prio) */
#define ICR_AVEC     0x80
#define ICR_IL(l)    (((l) & 7) << 2)
#define ICR_IP(p)    ((p) & 3)

/* ---- chip selects ---- */
#define CSAR2   REG16(MBAR + 0x098)
#define CSMR2   REG32(MBAR + 0x09c)
#define CSCR2   REG16(MBAR + 0x0a2)

/* ---- timers ---- */
#define TMR0    REG16(MBAR + 0x140)
#define TRR0    REG16(MBAR + 0x144)
#define TCN0    REG16(MBAR + 0x14c)
#define TER0    REG8 (MBAR + 0x151)
#define TMR1    REG16(MBAR + 0x180)
#define TRR1    REG16(MBAR + 0x184)
#define TCN1    REG16(MBAR + 0x18c)
#define TER1    REG8 (MBAR + 0x191)
#define TER_REF 0x02
#define TER_CAP 0x01

/* ---- UART0 ---- */
#define USR0    REG8 (MBAR + 0x1c4)
#define UTB0    REG8 (MBAR + 0x1cc)
#define USR_TXRDY 0x04

/* ---- UART1: link to the effects DSP (stock FUN_ffe01090, FUN_0000ec30) ---- */
#define UMR1_1  REG8 (MBAR + 0x1c0)
#define USR1    REG8 (MBAR + 0x1c4)   /* read: status, write: UCSR */
#define UCR1    REG8 (MBAR + 0x1c8)
#define UTB1    REG8 (MBAR + 0x1cc)   /* write: TX, read: RX */
#define UIMR1   REG8 (MBAR + 0x1d4)
#define UBG1_1  REG8 (MBAR + 0x1d8)
#define UBG2_1  REG8 (MBAR + 0x1dc)
#define USR_RXRDY 0x01
#define USR_TXEMP 0x08

/* ---- DMA (MCF5249 UM ch. 14; channel n at MBAR + 0x300 + 0x40 n) ---- */
#define SAR_DMA(n) REG32(MBAR + 0x300 + 0x40 * (n))
#define DAR_DMA(n) REG32(MBAR + 0x304 + 0x40 * (n))
#define DCR_DMA(n) REG32(MBAR + 0x308 + 0x40 * (n))
#define BCR_DMA(n) REG32(MBAR + 0x30c + 0x40 * (n))   /* BCR24BIT = 1: [23:0]; = 0: [31:16] */
#define DSR_DMA(n) REG8 (MBAR + 0x310 + 0x40 * (n))
#define DIVR_DMA(n) REG8(MBAR + 0x314 + 0x40 * (n))
#define MPARK_BCR24BIT 0x01
/* DCR (Table 14-17/18) */
#define DCR_INT    (1UL << 31)
#define DCR_EEXT   (1UL << 30)                      /* peripheral request enabled */
#define DCR_CS     (1UL << 29)                      /* one transfer per request */
#define DCR_AA     (1UL << 28)
#define DCR_BWC(x) ((uint32_t)(x) << 25)          /* 0: the DMA has priority over the core; 1-5: yields (UM 14-19) */
#define DCR_SINC   (1UL << 22)
#define DCR_SSIZE(x) ((uint32_t)(x) << 20)          /* 0 long, 1 byte, 2 word, 3 line (16 B) */
#define DCR_DINC   (1UL << 19)
#define DCR_DSIZE(x) ((uint32_t)(x) << 17)
#define DCR_START  (1UL << 16)
/* DSR (Table 14-22) */
#define DSR_CE     0x40
#define DSR_BES    0x20
#define DSR_BED    0x10
#define DSR_REQ    0x04
#define DSR_BSY    0x02
#define DSR_DONE   0x01
/* request routing (MBAR2, Tables 14-7..12, 17-35/36) */
#define DMAROUTE   REG32(MBAR2 + 0x188)             /* byte per channel, DMA0 = bits 7:0 */
#define DMACONFIG  REG8 (MBAR2 + 0x09f)             /* bit n: DMAnReq = 0 PDIR2 full, 1 PDOR3 empty */
#define DMAREQ_AUDIO1 0x80                          /* audio DMA0req */
#define DMAREQ_AUDIO2 0x81                          /* audio DMA1req */

/* ---- QSPI ---- */
#define QMR     REG16(MBAR + 0x400)
#define QDLYR   REG16(MBAR + 0x404)
#define QWR     REG16(MBAR + 0x408)
#define QIR     REG16(MBAR + 0x40c)
#define QAR     REG16(MBAR + 0x410)
#define QDR     REG16(MBAR + 0x414)
#define QDLYR_SPE 0x8000
#define QIR_SPIF  0x0001
#define QAR_TX    0x00
#define QAR_CMD   0x20

/* ---- GPIO (MBAR2) ---- */
#define GPIO_READ      REG32(MBAR2 + 0x000)
#define GPIO_OUT       REG32(MBAR2 + 0x004)
#define GPIO_ENABLE    REG32(MBAR2 + 0x008)
#define GPIO_FUNCTION  REG32(MBAR2 + 0x00c)
#define INTERRUPTEN    REG32(MBAR2 + 0x094)
#define GPIO1_READ     REG32(MBAR2 + 0x0b0)
#define GPIO1_OUT      REG32(MBAR2 + 0x0b4)
#define GPIO1_ENABLE   REG32(MBAR2 + 0x0b8)
#define GPIO1_FUNCTION REG32(MBAR2 + 0x0bc)
#define GPIO_INT_STAT  REG32(MBAR2 + 0x0c0)
#define GPIO_INT_EN    REG32(MBAR2 + 0x0c4)
#define INTERRUPTEN3   REG32(MBAR2 + 0x0e4)
#define INTPRI(n)      REG32(MBAR2 + 0x140 + 4 * (n))   /* n = 0..7 */
#define INTBASE        REG8 (MBAR2 + 0x16b)
#define PLLCR          REG32(MBAR2 + 0x180)

/* ---- audio interface (MBAR2): stock FUN_ffe01234 / FUN_ffe0128c ---- */
#define IIS1CONFIG     REG32(MBAR2 + 0x010)
#define IIS2CONFIG     REG32(MBAR2 + 0x014)
#define IIS3CONFIG     REG32(MBAR2 + 0x018)
#define IIS4CONFIG     REG32(MBAR2 + 0x01c)
#define EBU1CONFIG     REG32(MBAR2 + 0x020)
#define EBU1TXCH1      REG32(MBAR2 + 0x028)
#define DATAINCONTROL  REG32(MBAR2 + 0x030)
#define AUDIOGLOB      REG16(MBAR2 + 0x0ce)
#define PDOR3          REG32(MBAR2 + 0x074)   /* write: L[31:16] R[15:0], DMA capable */
#define PDIR2          REG32(MBAR2 + 0x074)   /* read:  same format, DMA capable */
#define AUDIO_FIFO(o)  ((volatile int32_t *)(MBAR2 + (o)))   /* 0x34 0x44 0x54 0x64 0x74, 4 words each */
#define IDECONFIG1     REG32(MBAR2 + 0x18c)
#define IDECONFIG2     REG32(MBAR2 + 0x190)
#define ADCONFIG       REG16(MBAR2 + 0x402)
#define ADVALUE        REG16(MBAR2 + 0x406)

#endif
