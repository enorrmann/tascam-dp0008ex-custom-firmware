/*
 * Lock-free single-producer / single-consumer byte ring.
 *
 * One task (or ISR) writes, one reads; no locks, no allocation.  The size
 * must be a power of two.  head/tail are free-running 32-bit counters, so
 * used = head - tail is always right, even across the wrap.
 * Used by the SD stream service (disk task writes, audio reads) and by the
 * command queues between the UI and the audio engine.
 */
#ifndef RINGBUF_H
#define RINGBUF_H

#include <stdint.h>
#include <string.h>

struct ringbuf {
    uint8_t *buf;
    uint32_t size;               /* power of two */
    volatile uint32_t head;      /* written by the producer only */
    volatile uint32_t tail;      /* written by the consumer only */
};

static inline void rb_init(struct ringbuf *r, void *mem, uint32_t size)
{
    r->buf = (uint8_t *)mem;
    r->size = size;
    r->head = r->tail = 0;
}

static inline uint32_t rb_used(const struct ringbuf *r) { return r->head - r->tail; }
static inline uint32_t rb_free(const struct ringbuf *r) { return r->size - (r->head - r->tail); }

/* Consumer side: drop everything (only the consumer may call it). */
static inline void rb_flush(struct ringbuf *r) { r->tail = r->head; }

/* Producer: copy up to n bytes in, returns what fit. */
static inline uint32_t rb_write(struct ringbuf *r, const void *src, uint32_t n)
{
    uint32_t f = rb_free(r), h, first;
    if (n > f) n = f;
    h = r->head & (r->size - 1);
    first = r->size - h;
    if (first > n) first = n;
    memcpy(r->buf + h, src, first);
    memcpy(r->buf, (const uint8_t *)src + first, n - first);
    __asm volatile ("" ::: "memory");   /* data before the index */
    r->head += n;
    return n;
}

/* Producer, zero copy: contiguous free space at the write position. */
static inline uint8_t *rb_write_ptr(struct ringbuf *r, uint32_t *contig)
{
    uint32_t h = r->head & (r->size - 1), f = rb_free(r), c = r->size - h;
    *contig = c < f ? c : f;
    return r->buf + h;
}
static inline void rb_write_commit(struct ringbuf *r, uint32_t n)
{
    __asm volatile ("" ::: "memory");
    r->head += n;
}

/* Consumer: copy up to n bytes out, returns what was there. */
static inline uint32_t rb_read(struct ringbuf *r, void *dst, uint32_t n)
{
    uint32_t u = rb_used(r), t, first;
    if (n > u) n = u;
    t = r->tail & (r->size - 1);
    first = r->size - t;
    if (first > n) first = n;
    memcpy(dst, r->buf + t, first);
    memcpy((uint8_t *)dst + first, r->buf, n - first);
    __asm volatile ("" ::: "memory");
    r->tail += n;
    return n;
}

/* Consumer, zero copy. */
static inline const uint8_t *rb_read_ptr(struct ringbuf *r, uint32_t *contig)
{
    uint32_t t = r->tail & (r->size - 1), u = rb_used(r), c = r->size - t;
    *contig = c < u ? c : u;
    return r->buf + t;
}
static inline void rb_read_commit(struct ringbuf *r, uint32_t n)
{
    __asm volatile ("" ::: "memory");
    r->tail += n;
}

#endif
