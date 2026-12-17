/*
 * QSPI master, shared by the LCD (CS1), the LED shift register (CS0) and the audio codec (CS2, 1.59).
 * Setups copied from the stock firmware (FUN_0000d3a4 / d3f0 / d438 and the
 * queue start/wait FUN_0000d4c0 / FUN_0000d478).
 *
 * Two ways in (2.0):
 *  - qspi_xfer: polled, up to 16 words, for the LEDs, the LCD's set-up and the panic / power-off paths;
 *  - the async engine: one client (lcd.c) gives a start function; each queue run ends in the QSPI interrupt
 *    (level QSPI_IPL, autovector), which calls the client again for the next run. No CPU waits on the bus:
 *    a frame (1 KB) is ~40 runs of ~400 cycles of interrupt each, against ~2 ms of polling before.
 * A polled transfer masks the engine's interrupt, lets a run in flight end, takes the hardware, then gives
 * it back (the client goes on from where it was).
 */
#include "kernel.h"
#include "FreeRTOS.h"
#include "semphr.h"

#define QIR_SPIFE 0x0100
#define QSPI_IPL  4                                /* above the tick (3), below the audio (6, 7) */

static SemaphoreHandle_t mtx;
static int cur = -1;
static int (*eng_start)(void);                     /* the async client: starts a run (1) or has nothing (0) */
static volatile uint8_t eng_busy;                  /* a run of the engine in flight */
static volatile uint8_t eng_hold;                  /* a polled transfer owns the hardware */
volatile uint32_t qspi_irqs;

static const struct { uint16_t qmr, qdlyr, qcr; } setup[] = {
    [QSPI_LCD_CMD]  = { QSPI_LCD_CMD_QMR,  QSPI_LCD_QDLYR, QSPI_LCD_QCR },
    [QSPI_LCD_DATA] = { QSPI_LCD_DATA_QMR, QSPI_LCD_QDLYR, QSPI_LCD_QCR },
    [QSPI_LED]      = { QSPI_LED_QMR,      QSPI_LED_QDLYR, QSPI_LED_QCR },
    [QSPI_CODEC]    = { QSPI_CODEC_QMR,    QSPI_CODEC_QDLYR, QSPI_CODEC_QCR },
};

/* raises the interrupt mask to at least lvl; returns the old SR */
static inline uint32_t ipl_raise(uint32_t lvl)
{
    uint32_t sr, n;
    __asm volatile ("move.w %%sr,%0" : "=d"(sr));
    if (((sr >> 8) & 7) >= lvl)
        return sr;
    n = (sr & ~0x0700u) | (lvl << 8);
    __asm volatile ("move.w %0,%%sr" : : "d"(n) : "memory");
    return sr;
}
static inline void ipl_restore(uint32_t sr)
{
    __asm volatile ("move.w %0,%%sr" : : "d"(sr) : "memory");
}

static void qsetup(enum qspi_dev dev)
{
    int i;
    if (cur == (int)dev)
        return;
    QMR = setup[dev].qmr;
    QDLYR = setup[dev].qdlyr;
    QAR = QAR_CMD;
    for (i = 0; i < 16; i++)
        QDR = setup[dev].qcr;
    cur = dev;
}

/* the engine: called by the client's start function, with the engine's interrupt masked */
void qspi_run(enum qspi_dev dev, const uint16_t *w, int n)
{
    int i;
    qsetup(dev);
    QWR = (uint16_t)(((n - 1) << 8) | 0x1000);   /* ENDQP = n-1, CSIV */
    QAR = QAR_TX;
    for (i = 0; i < n; i++)
        QDR = w[i];
    QIR = QIR_SPIFE | QIR_SPIF;                    /* clear, interrupt at the end */
    QDLYR = setup[dev].qdlyr | QDLYR_SPE;
}

/* the same, the words from n longs (big endian: high half first): long loads, half the SDRAM reads */
void qspi_run32(enum qspi_dev dev, const uint32_t *l, int n)
{
    int i;
    qsetup(dev);
    QWR = (uint16_t)(((2 * n - 1) << 8) | 0x1000);
    QAR = QAR_TX;
    for (i = 0; i < n; i++) {
        uint32_t v = l[i];
        QDR = (uint16_t)(v >> 16);
        QDR = (uint16_t)v;
    }
    QIR = QIR_SPIFE | QIR_SPIF;
    QDLYR = setup[dev].qdlyr | QDLYR_SPE;
}

__attribute__((interrupt_handler)) void qspi_isr(void)
{
    QIR = QIR_SPIF;                                /* clear, no interrupt until the next run */
    qspi_irqs++;
    eng_busy = 0;
    if (!eng_hold && eng_start)
        eng_busy = (uint8_t)eng_start();
}

void qspi_async_client(int (*start)(void))
{
    uint32_t sr = ipl_raise(QSPI_IPL), spin;
    if (!start && eng_busy) {                      /* stopping: the run in flight ends first */
        for (spin = 200000; !(QIR & QIR_SPIF) && --spin; )
            ;
        QIR = QIR_SPIF;
        eng_busy = 0;
    }
    eng_start = start;
    ipl_restore(sr);
}

void qspi_async_kick(void)
{
    uint32_t sr = ipl_raise(QSPI_IPL);
    if (!eng_busy && !eng_hold && eng_start)
        eng_busy = (uint8_t)eng_start();
    ipl_restore(sr);
}

int qspi_async_busy(void)
{
    return eng_busy;
}

void qspi_init(void)
{
    volatile uint32_t *vbr = (volatile uint32_t *)KERNEL_BASE;     /* the kernel's vectors (start.S) */
    if (!mtx)
        mtx = xSemaphoreCreateMutex();
    cur = -1;
    QIR = QIR_SPIF;
    vbr[24 + QSPI_IPL] = (uint32_t)qspi_isr;
    ICR(10) = ICR_AVEC | ICR_IL(QSPI_IPL) | ICR_IP(0);
    IMR &= ~IMR_QSPI;
}

int qspi_lock(uint32_t timeout)
{
    if (!scheduler_running() || !mtx)
        return 1;
    return xSemaphoreTake(mtx, timeout) == pdTRUE;
}

void qspi_unlock(void)
{
    if (scheduler_running() && mtx)
        xSemaphoreGive(mtx);
}

int qspi_xfer(enum qspi_dev dev, const uint16_t *w, int n)
{
    int i, r = 0;
    uint32_t spin, sr;

    if (n <= 0 || n > 16)
        return -1;
    sr = ipl_raise(QSPI_IPL);
    eng_hold = 1;
    if (eng_busy) {                                /* the engine's run ends (<= ~40 us), its interrupt not taken */
        for (spin = 200000; !(QIR & QIR_SPIF) && --spin; )
            ;
        eng_busy = 0;
    }
    qsetup(dev);
    QWR = (uint16_t)(((n - 1) << 8) | 0x1000);   /* ENDQP = n-1, CSIV */
    QAR = QAR_TX;
    for (i = 0; i < n; i++)
        QDR = w[i];
    QIR = QIR_SPIF;                                /* clear, no interrupt */
    QDLYR = setup[dev].qdlyr | QDLYR_SPE;
    for (spin = 200000; !(QIR & QIR_SPIF); )
        if (!--spin) {
            r = -2;
            break;
        }
    QIR = QIR_SPIF;
    eng_hold = 0;
    if (eng_start)                                 /* the engine goes on */
        eng_busy = (uint8_t)eng_start();
    ipl_restore(sr);
    return r;
}
