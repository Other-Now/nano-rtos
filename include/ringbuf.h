/* Single-producer / single-consumer byte ring, lock-free on a single core.
 *
 * head and tail are free-running counters (never masked); the slot index is
 * counter & mask, the fill level is head - tail (correct across wrap because
 * the size is a power of two that divides 2^32). The producer only writes
 * head and the consumer only writes tail, so an ISR producer and a task
 * consumer need no lock. The compiler barrier stops the data store from being
 * reordered after the index store. Cortex-M3 does not reorder normal-memory
 * stores as seen by the same core, so no DMB is needed.
 */
#ifndef NANO_RTOS_RINGBUF_H
#define NANO_RTOS_RINGBUF_H

#include <stdint.h>

typedef struct {
    uint8_t *buf;
    uint32_t mask;                   /* size - 1, size a power of two */
    volatile uint32_t head;          /* written by producer only */
    volatile uint32_t tail;          /* written by consumer only */
} ringbuf_t;

#define RB_BARRIER() __asm volatile("" ::: "memory")

static inline void rb_init(ringbuf_t *r, uint8_t *buf, uint32_t size_pow2)
{
    r->buf = buf;
    r->mask = size_pow2 - 1u;
    r->head = r->tail = 0;
}

static inline uint32_t rb_count(const ringbuf_t *r)
{
    return r->head - r->tail;
}

static inline int rb_push(ringbuf_t *r, uint8_t b)
{
    uint32_t h = r->head;
    if (h - r->tail > r->mask)       /* full */
        return 0;
    r->buf[h & r->mask] = b;
    RB_BARRIER();
    r->head = h + 1u;
    return 1;
}

static inline int rb_pop(ringbuf_t *r, uint8_t *out)
{
    uint32_t t = r->tail;
    if (t == r->head)                /* empty */
        return 0;
    *out = r->buf[t & r->mask];
    RB_BARRIER();
    r->tail = t + 1u;
    return 1;
}

#endif
