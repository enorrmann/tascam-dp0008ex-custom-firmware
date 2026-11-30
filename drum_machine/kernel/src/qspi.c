/*
 * QSPI master, shared by the LCD (CS1) and the LED shift register (CS0).
 * Setups copied from the stock firmware (FUN_0000d3a4 / d3f0 / d438 and the
 * queue start/wait FUN_0000d4c0 / FUN_0000d478).
 */
#include "kernel.h"
#include "FreeRTOS.h"
#include "semphr.h"

static SemaphoreHandle_t mtx;
static int cur = -1;

static const struct { uint16_t qmr, qdlyr, qcr; } setup[] = {
    [QSPI_LCD_CMD]  = { QSPI_LCD_CMD_QMR,  QSPI_LCD_QDLYR, QSPI_LCD_QCR },
    [QSPI_LCD_DATA] = { QSPI_LCD_DATA_QMR, QSPI_LCD_QDLYR, QSPI_LCD_QCR },
    [QSPI_LED]      = { QSPI_LED_QMR,      QSPI_LED_QDLYR, QSPI_LED_QCR },
};

void qspi_init(void)
{
    if (!mtx)
        mtx = xSemaphoreCreateMutex();
    cur = -1;
    QIR = QIR_SPIF;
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
    int i;
    uint32_t spin;

    if (n <= 0 || n > 16)
        return -1;
    if (cur != (int)dev) {
        QMR = setup[dev].qmr;
        QDLYR = setup[dev].qdlyr;
        QAR = QAR_CMD;
        for (i = 0; i < 16; i++)
            QDR = setup[dev].qcr;
        cur = dev;
    }
    QWR = (uint16_t)(((n - 1) << 8) | 0x1000);   /* ENDQP = n-1, CSIV */
    QAR = QAR_TX;
    for (i = 0; i < n; i++)
        QDR = w[i];
    QIR = QIR_SPIF;
    QDLYR = setup[dev].qdlyr | QDLYR_SPE;
    for (spin = 200000; !(QIR & QIR_SPIF); )
        if (!--spin)
            return -2;
    QIR = QIR_SPIF;
    return 0;
}
