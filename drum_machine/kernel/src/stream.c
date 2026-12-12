/*
 * SD stream service (see stream.h).
 *
 * The "stream" task owns the FIL objects of every stream.  Other tasks talk
 * to it through a request queue (open / close); the audio path only reads
 * the rings and may ask for a restart by setting a flag.  The task wakes up
 * when a reader has drained half a ring (task notification) or every 5 ms.
 */
#include <string.h>
#include "kernel.h"
#include "ringbuf.h"
#include "stream.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "ff.h"

struct strm {
    int      in_use;
    FIL      f;
    struct ringbuf rb;
    uint32_t start, end;            /* byte range in the file */
    uint32_t pos;                   /* next file byte to read */
    int      loop;
    uint32_t loop_off;
    int      eof;                   /* pos reached end (no loop) */
    volatile int restart;           /* request from the reader */
    volatile uint32_t restart_off;
};

enum { RQ_OPEN, RQ_CLOSE };
struct req {
    int type, id;
    const char *path;
    uint32_t off, len, ring_size, loop_off;
    void *ring;
    int loop;
    TaskHandle_t waiter;
    int *result;
};

static struct strm st[STREAM_MAX];
static QueueHandle_t rq;
static TaskHandle_t task;
static struct stream_stats stats;

static void fill(struct strm *s)
{
    for (;;) {
        uint32_t contig, n, want;
        UINT br = 0;
        uint8_t *p;
        uint32_t t0;
        if (s->pos >= s->end) {
            if (!s->loop) { s->eof = 1; return; }
            s->pos = s->loop_off;
            if (f_lseek(&s->f, s->pos) != FR_OK) { s->eof = 1; return; }
        }
        if (rb_free(&s->rb) < STREAM_CHUNK)
            return;
        p = rb_write_ptr(&s->rb, &contig);
        want = STREAM_CHUNK;
        if (want > contig) want = contig;
        if (want > s->end - s->pos) want = s->end - s->pos;
        t0 = TEST_US();
        if (f_read(&s->f, p, want, &br) != FR_OK || br == 0) {
            s->eof = 1;
            return;
        }
        n = TEST_US() - t0;
        if (n > stats.max_read_us) stats.max_read_us = n;
        rb_write_commit(&s->rb, br);
        s->pos += br;
        stats.reads++;
        stats.bytes += br;
    }
}

static void do_open(struct req *r)
{
    int i;
    struct strm *s = 0;
    for (i = 0; i < STREAM_MAX; i++)
        if (!st[i].in_use) { s = &st[i]; break; }
    if (!s) { *r->result = -1; return; }
    memset(s, 0, sizeof *s);
    if (f_open(&s->f, r->path, FA_READ) != FR_OK) { *r->result = -2; return; }
    if (f_lseek(&s->f, r->off) != FR_OK) { f_close(&s->f); *r->result = -3; return; }
    rb_init(&s->rb, r->ring, r->ring_size);
    s->start = s->pos = r->off;
    s->end = r->off + r->len;
    if (s->end > f_size(&s->f)) s->end = (uint32_t)f_size(&s->f);
    s->loop = r->loop;
    s->loop_off = r->loop_off;
    s->in_use = 1;
    stats.opened++;
    fill(s);
    *r->result = i;
}

static void stream_task(void *arg)
{
    struct req r;
    int i;
    (void)arg;
    for (;;) {
        while (xQueueReceive(rq, &r, 0) == pdTRUE) {
            if (r.type == RQ_OPEN) {
                do_open(&r);
                xTaskNotifyGive(r.waiter);
            } else if (r.type == RQ_CLOSE && r.id >= 0 && r.id < STREAM_MAX && st[r.id].in_use) {
                f_close(&st[r.id].f);
                st[r.id].in_use = 0;
            }
        }
        for (i = 0; i < STREAM_MAX; i++) {
            struct strm *s = &st[i];
            if (!s->in_use)
                continue;
            if (s->restart) {
                /* the reader asked for a jump: it no longer reads this ring
                 * until restart drops to 0, so flushing here is safe */
                s->pos = s->restart_off;
                s->eof = 0;
                f_lseek(&s->f, s->pos);
                s->rb.tail = s->rb.head;
                fill(s);
                s->restart = 0;
                continue;
            }
            if (!s->eof && rb_free(&s->rb) >= s->rb.size / 2)
                fill(s);
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
    }
}

void stream_service_start(void)
{
    rq = xQueueCreate(8, sizeof(struct req));
    xTaskCreate(stream_task, "stream", 1024, NULL, 5, &task);
}

int stream_open(const char *path, uint32_t offset, uint32_t length,
                void *ring_mem, uint32_t ring_size, int loop, uint32_t loop_offset)
{
    int result = -9;
    struct req r;
    if ((ring_size & (ring_size - 1)) || ring_size < 2 * STREAM_CHUNK)
        return -4;
    memset(&r, 0, sizeof r);
    r.type = RQ_OPEN;
    r.path = path;
    r.off = offset;
    r.len = length;
    r.ring = ring_mem;
    r.ring_size = ring_size;
    r.loop = loop;
    r.loop_off = loop_offset;
    r.waiter = xTaskGetCurrentTaskHandle();
    r.result = &result;
    xQueueSend(rq, &r, portMAX_DELAY);
    xTaskNotifyGive(task);
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000));
    return result;
}

void stream_close(int id)
{
    struct req r;
    memset(&r, 0, sizeof r);
    r.type = RQ_CLOSE;
    r.id = id;
    xQueueSend(rq, &r, portMAX_DELAY);
    xTaskNotifyGive(task);
}

uint32_t stream_read(int id, void *dst, uint32_t n)
{
    struct strm *s;
    uint32_t got, before;
    if (id < 0 || id >= STREAM_MAX || !st[id].in_use || st[id].restart)
        return 0;
    s = &st[id];
    before = rb_used(&s->rb);
    got = rb_read(&s->rb, dst, n);
    if (got < n && !s->eof)
        stats.underruns++;
    /* crossed into the second half: wake the refill */
    if (before >= s->rb.size / 2 && before - got < s->rb.size / 2)
        vTaskNotifyGiveFromISR(task, NULL);
    return got;
}

uint32_t stream_avail(int id)
{
    if (id < 0 || id >= STREAM_MAX || !st[id].in_use || st[id].restart)
        return 0;
    return rb_used(&st[id].rb);
}

int stream_done(int id)
{
    if (id < 0 || id >= STREAM_MAX || !st[id].in_use)
        return 1;
    return st[id].eof && !st[id].restart && rb_used(&st[id].rb) == 0;
}

void stream_restart(int id, uint32_t offset)
{
    if (id < 0 || id >= STREAM_MAX || !st[id].in_use)
        return;
    st[id].restart_off = offset;
    st[id].restart = 1;
    vTaskNotifyGiveFromISR(task, NULL);
}

void stream_get_stats(struct stream_stats *s)
{
    *s = stats;
}
