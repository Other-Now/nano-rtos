/* Host tests for the SPSC ring: empty/full edges, FIFO order, counter wrap. */
#include <stdio.h>
#include "ringbuf.h"

static int fails, checks;
#define CHECK(c)                                                            \
    do {                                                                    \
        checks++;                                                           \
        if (!(c)) {                                                         \
            fails++;                                                        \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);           \
        }                                                                   \
    } while (0)

int main(void)
{
    uint8_t mem[8], b = 0;
    ringbuf_t r;

    rb_init(&r, mem, 8);
    CHECK(rb_count(&r) == 0);
    CHECK(!rb_pop(&r, &b));
    for (int i = 0; i < 8; i++)
        CHECK(rb_push(&r, (uint8_t)i));
    CHECK(!rb_push(&r, 99));                 /* full at exactly size */
    CHECK(rb_count(&r) == 8);
    for (int i = 0; i < 8; i++) {
        CHECK(rb_pop(&r, &b));
        CHECK(b == i);
    }
    CHECK(!rb_pop(&r, &b));

    /* Free-running counters near 2^32: wrap must not change behaviour. */
    rb_init(&r, mem, 8);
    r.head = r.tail = 0xFFFFFFFCu;
    uint8_t next_in = 0, next_out = 0;
    for (int round = 0; round < 1000; round++) {
        int n = round % 9;                   /* 0..8 */
        for (int i = 0; i < n; i++)
            CHECK(rb_push(&r, next_in++));
        CHECK(rb_count(&r) == (uint32_t)n);
        for (int i = 0; i < n; i++) {
            CHECK(rb_pop(&r, &b));
            CHECK(b == next_out++);
        }
    }
    CHECK(r.head < 0xFFFFFFFCu);             /* we really wrapped */

    printf("test_ringbuf: %d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
