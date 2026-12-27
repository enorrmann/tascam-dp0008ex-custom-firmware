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
 * (2.1) The LED word (qspi_led, from the tick's panel scan) goes first in the engine's queue: one run of its own
 * between two of the client's, no wait, no task.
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
static volatile uint32_t led_word;                 /* (2.1) 0x10000 | the LED word to send; 0: none */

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

/* (masked at QSPI_IPL, the hardware free) the next run: the LED word first, then the client's; 1 = one started */
static int start_next(void)
{
    if (led_word) {
        uint16_t w = (uint16_t)led_word;
        led_word = 0;
        qspi_run(QSPI_LED, &w, 1);
        return 1;
    }
    return eng_start ? eng_start() : 0;
}

__attribute__((interrupt_handler)) void qspi_isr(void)
{
    QIR = QIR_SPIF;                                /* clear, no interrupt until the next run */
    qspi_irqs++;
    eng_busy = 0;
    if (!eng_hold)
        eng_busy = (uint8_t)start_next();
}

/* (2.1) the LED shift register's word, from the tick: sent by the engine (now, when the bus is idle); 0 while a task
 * holds the bus (qspi_lock: a transfer of several, the power-off) */
int qspi_led(uint16_t w)
{
    uint32_t sr;
    if (mtx && mtx->owner)
        return 0;
    sr = ipl_raise(QSPI_IPL);
    led_word = 0x10000u | w;
    if (!eng_busy && !eng_hold)
        eng_busy = (uint8_t)start_next();
    ipl_restore(sr);
    return 1;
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
    if (!eng_busy && !eng_hold)
        eng_busy = (uint8_t)start_next();
    ipl_restore(sr);
}

int qspi_async_busy(void)
{
    return eng_busy;
}

void qspi_init(void)
{
    volatile uint32_t *vbr = kernel_vbr;     /* the kernel's vectors (start.S) */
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

/* (2.2, 2026-12-25) The codec's control port is clocked by the codec itself (TI SLAS529A, Figure 32: MC's cycle and MS
 * high at least 3 / (128 fS), 531 ns at 44.1 kHz).  Since 2.0 the engine's next run (the LCD at 8.8 MHz, the other clock
 * polarity) began about a microsecond after a codec frame's last bit; what the codec made of it nobody can read back
 * (the port is write only).  LOOPER, the unit: its input dead, muted or at the rails from the moment the input's
 * registers were written at boot, the output always right (the registers above the gains': the ADC's).  Now the bus is
 * left alone before and after a codec frame: 300 reads of QIR, 10 us at the very least. */
static void bus_quiet(void)
{
    uint32_t n;
    for (n = 300; n; n--)
        (void)QIR;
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
    if (dev == QSPI_CODEC)
        bus_quiet();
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
    if (dev == QSPI_CODEC)
        bus_quiet();                               /* (MS high, nothing clocked, before the engine goes on) */
    QIR = QIR_SPIF;
    eng_hold = 0;
    eng_busy = (uint8_t)start_next();              /* the engine goes on */
    ipl_restore(sr);
    return r;
}
