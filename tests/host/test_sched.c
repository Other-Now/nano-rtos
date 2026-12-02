/* Host unit tests for the portable scheduler (kernel/sched.c).
 * Built with -fsanitize=address,undefined. */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kernel.h"
#include "port_impl.h"

int host_crit_depth, host_pend_count;
static jmp_buf panic_jmp;
static const char *panic_why, *panic_who;

uint32_t *port_stack_init(uint32_t *top, void (*entry)(void *), void *arg,
                          void (*exit_fn)(void))
{
    (void)entry; (void)arg; (void)exit_fn;
    return top - 16;
}
void port_tick_init(void) { }
void port_start_first(void) { }
void port_panic(const char *why, const char *who)
{
    panic_why = why;
    panic_who = who;
    longjmp(panic_jmp, 1);
}

static int fails, checks;
#define CHECK(c)                                                            \
    do {                                                                    \
        checks++;                                                           \
        if (!(c)) {                                                         \
            fails++;                                                        \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);           \
        }                                                                   \
    } while (0)

static void noop(void *a) { (void)a; }

#define W 64
static uint32_t stacks[8][W];
static k_task_t tk[8];

static k_task_t *mk(int i, const char *name, uint8_t prio)
{
    k_task_create(&tk[i], name, noop, NULL, stacks[i], W, prio);
    return &tk[i];
}

/* What PendSV does: current = next. */
static void host_switch(void) { k_sched.current = k_sched.next; }

static void reset(void)
{
    memset(tk, 0, sizeof tk);
    host_pend_count = 0;
    k_init();
}

static void test_priority_pick(void)
{
    puts("priority_pick");
    reset();
    mk(0, "lo", 1);
    k_task_t *hi = mk(1, "hi", 5);
    mk(2, "mid", 3);
    k_start();
    CHECK(k_sched.current == hi);
    CHECK(host_pend_count == 0);            /* nothing pends before start */
    CHECK(host_crit_depth == 0);
}

static void test_yield_round_robin(void)
{
    puts("yield_round_robin");
    reset();
    k_task_t *a = mk(0, "a", 2), *b = mk(1, "b", 2), *c = mk(2, "c", 2);
    k_start();
    CHECK(k_sched.current == a);
    k_yield(); host_switch(); CHECK(k_sched.current == b);
    k_yield(); host_switch(); CHECK(k_sched.current == c);
    k_yield(); host_switch(); CHECK(k_sched.current == a);
    CHECK(host_pend_count == 3);
}

static void test_yield_alone_is_noop(void)
{
    puts("yield_alone_is_noop");
    reset();
    k_task_t *a = mk(0, "a", 2);
    mk(1, "low", 1);
    k_start();
    k_yield();
    CHECK(host_pend_count == 0);            /* no peer at prio 2: stay */
    CHECK(k_sched.next == a);
}

static void test_tick_time_slice(void)
{
    puts("tick_time_slice");
    reset();
    k_task_t *a = mk(0, "a", 2), *b = mk(1, "b", 2);
    k_start();
    k_tick(); host_switch(); CHECK(k_sched.current == b);
    k_tick(); host_switch(); CHECK(k_sched.current == a);
    CHECK(a->run_ticks == 1 && b->run_ticks == 1);
}

static void test_sleep_order_and_wrap(void)
{
    puts("sleep_order_and_wrap");
    reset();
    k_ticks = 0xFFFFFFFEu;                  /* wraps after 2 ticks */
    k_task_t *a = mk(0, "a", 3), *b = mk(1, "b", 3), *c = mk(2, "c", 3);
    k_start();
    CHECK(k_sched.current == a);
    k_sleep(5); host_switch();              /* a wakes at 3 */
    CHECK(k_sched.current == b);
    k_sleep(2); host_switch();              /* b wakes at 0 */
    CHECK(k_sched.current == c);
    k_sleep(5); host_switch();              /* c wakes at 3, after a (FIFO) */
    CHECK(k_sched.current->prio == 0);      /* idle */

    k_tick();                               /* now = 0xFFFFFFFF */
    CHECK(b->state == K_SLEEPING);
    k_tick(); host_switch();                /* now = 0: b wakes */
    CHECK(k_ticks == 0 && b->state == K_READY && k_sched.current == b);
    k_sleep(100); host_switch();
    for (int i = 0; i < 3; i++)
        k_tick();                           /* now = 3: a then c */
    host_switch();
    CHECK(a->state == K_READY && c->state == K_READY);
    CHECK(k_sched.current == a);            /* a was inserted first */
    k_yield(); host_switch();
    CHECK(k_sched.current == c);
}

static void test_sem_priority_order(void)
{
    puts("sem_priority_order");
    reset();
    k_sem_t s;
    k_sem_init(&s, 0);
    k_task_t *l1 = mk(0, "l1", 1), *h = mk(1, "h", 4), *l2 = mk(2, "l2", 1),
             *m = mk(3, "m", 2), *g = mk(4, "giver", 0);
    k_start();
    /* Block in the order h, m, l1, l2 (each is current when it blocks). */
    CHECK(k_sched.current == h);  k_sem_take(&s); host_switch();
    CHECK(k_sched.current == m);  k_sem_take(&s); host_switch();
    CHECK(k_sched.current == l1); k_sem_take(&s); host_switch();
    CHECK(k_sched.current == l2); k_sem_take(&s); host_switch();
    CHECK(k_sched.current->prio == 0);      /* idle or giver */
    while (k_sched.current != g) { k_yield(); host_switch(); }

    k_sem_give(&s); host_switch(); CHECK(k_sched.current == h);
    k_sem_take(&s); host_switch();          /* h blocks again ... */
    CHECK(s.waiters == h);                  /* ... and jumps ahead of m, l1, l2 */
    k_sem_give(&s); host_switch(); CHECK(k_sched.current == h);
    k_sleep(1000); host_switch();
    while (k_sched.current != g) { k_yield(); host_switch(); }
    k_sem_give(&s); host_switch(); CHECK(k_sched.current == m);
    k_sleep(1000); host_switch();
    while (k_sched.current != g) { k_yield(); host_switch(); }
    k_sem_give(&s); host_switch(); CHECK(k_sched.current == l1);  /* FIFO among equals */
    CHECK(s.waiters == l2);
    CHECK(s.count == 0);                    /* tokens handed over, never counted */
}

static void test_sem_count(void)
{
    puts("sem_count");
    reset();
    k_sem_t s;
    k_sem_init(&s, 0);
    mk(0, "a", 2);
    k_start();
    k_sem_give(&s);
    k_sem_give(&s);
    CHECK(s.count == 2 && host_pend_count == 0);
    CHECK(k_sem_try(&s) == 1);
    k_sem_take(&s);                         /* does not block */
    CHECK(host_pend_count == 0);
    CHECK(k_sem_try(&s) == 0);
}

static void test_create_after_start_preempts(void)
{
    puts("create_after_start_preempts");
    reset();
    mk(0, "a", 2);
    k_start();
    k_task_t *h = mk(1, "h", 6);
    CHECK(host_pend_count == 1 && k_sched.next == h);
    mk(2, "l", 1);                          /* lower: next stays h */
    CHECK(k_sched.next == h);
}

static void test_canary_panic(void)
{
    puts("canary_panic");
    reset();
    k_task_t *a = mk(0, "victim", 2);
    k_start();
    a->stack_base[0] = 0;                   /* simulate overflow */
    panic_why = NULL;
    if (setjmp(panic_jmp) == 0)
        k_tick();
    CHECK(panic_why && strcmp(panic_why, "stack overflow") == 0);
    CHECK(panic_who && strcmp(panic_who, "victim") == 0);
    host_crit_depth = 0;                    /* the panic left the crit open */
}

static void test_stack_free(void)
{
    puts("stack_free");
    reset();
    k_task_t *a = mk(0, "a", 2);
    /* the host port claims 16 words of frame at the top, none written */
    CHECK(k_stack_free(a) == W - 1);
    a->stack_base[W - 10] = 0;
    CHECK(k_stack_free(a) == W - 11);
}

static void test_bad_params(void)
{
    puts("bad_params");
    reset();
    panic_why = NULL;
    if (setjmp(panic_jmp) == 0)
        k_task_create(&tk[0], "toobig", noop, NULL, stacks[0], W, K_NPRIO);
    CHECK(panic_why != NULL);
}

int main(void)
{
    test_priority_pick();
    test_yield_round_robin();
    test_yield_alone_is_noop();
    test_tick_time_slice();
    test_sleep_order_and_wrap();
    test_sem_priority_order();
    test_sem_count();
    test_create_after_start_preempts();
    test_canary_panic();
    test_stack_free();
    test_bad_params();
    printf("test_sched: %d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
