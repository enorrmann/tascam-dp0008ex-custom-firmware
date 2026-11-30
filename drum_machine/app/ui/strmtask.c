/*
 * The stream service task (app/core/sstream.c): reads the card for every
 * streamed voice, the emptiest ring first.  Above the UI and the copies,
 * below audio (6).  Idle, it looks again every 2 ms: a ring of 8192 frames
 * read in 4096-frame pieces leaves ~90 ms of slack at 44.1 kHz.
 */
#include "app.h"
#include "sstream.h"
#include "FreeRTOS.h"
#include "task.h"

static void strm_task(void *arg)
{
    (void)arg;
    for (;;) {
        while (sstream_service())
            ;
        vTaskDelay(2);
    }
}

void strm_task_start(void)
{
    sstream_set_task(1);
    xTaskCreate(strm_task, "sstream", 1024, NULL, 5, NULL);
}
