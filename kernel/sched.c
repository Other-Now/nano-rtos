/* nano-rtos scheduler: ready queue, sleep list, semaphores, tick.
 *
 * Portable C. Everything CPU-specific (critical sections, pending a context
 * switch, building the initial stack frame) comes from port_impl.h, which is
 * the Cortex-M3 port on target and a stub in the host unit tests.
 *
 * Data structures
 *   ready[p]   circular doubly-linked ring per priority; head = next to run.
 *              The running task stays in its ring (head) while it runs.
 *   ready_bits bit p set <=> ready[p] non-empty; highest = 31 - clz(bits),
 *              which is one CLZ instruction on Cortex-M3: O(1) pick.
 *   sleepers   singly-linked, sorted by wake_tick (wrap-safe compare).
 *   sem->waiters singly-linked, sorted by priority, FIFO among equals.
 *
 * The scheduler never switches by itself. reschedule() decides k_sched.next
 * and, if it differs from current, pends PendSV. The switch happens when the
 * caller leaves its critical section (thread) or returns from the ISR.
 */
#include "kernel.h"
#include "port_impl.h"

k_sched_t k_sched;
volatile uint32_t k_ticks;
uint32_t k_switch_requests;
k_task_t *k_tasks[K_MAX_TASKS];
uint32_t k_ntasks;

static k_task_t *ready[K_NPRIO];
static uint32_t ready_bits;
static k_task_t *sleepers;

static k_task_t idle_task;
static uint32_t idle_stack[K_IDLE_STACK_WORDS] __attribute__((aligned(8)));

/* ---- ready queue --------------------------------------------------------- */

static void ready_insert(k_task_t *t)          /* at the tail of its ring */
{
    k_task_t *head = ready[t->prio];
    if (!head) {
        t->next = t->prev = t;
        ready[t->prio] = t;
        ready_bits |= 1u << t->prio;
    } else {
        k_task_t *tail = head->prev;
        t->prev = tail;
        t->next = head;
        tail->next = t;
        head->prev = t;
    }
    t->state = K_READY;
}

static void ready_remove(k_task_t *t)
{
    if (t->next == t) {
        ready[t->prio] = NULL;
        ready_bits &= ~(1u << t->prio);
    } else {
        t->prev->next = t->next;
        t->next->prev = t->prev;
        if (ready[t->prio] == t)
            ready[t->prio] = t->next;
    }
    t->next = t->prev = NULL;
}

static inline k_task_t *highest_ready(void)
{
    /* idle (prio 0) is always ready, so ready_bits != 0 and clz is defined */
    return ready[31u - (uint32_t)__builtin_clz(ready_bits)];
}

static void reschedule(void)                   /* caller holds the crit */
{
    k_task_t *n = highest_ready();
    k_sched.next = n;
    if (k_sched.current && n != k_sched.current) {
        k_switch_requests++;
        port_pend_switch();
    }
}

/* ---- tasks --------------------------------------------------------------- */

static void k_task_exit(void)                  /* LR of every new task */
{
    uint32_t s = port_crit_enter();
    k_task_t *t = k_sched.current;
    ready_remove(t);
    t->state = K_DEAD;
    reschedule();
    port_crit_exit(s);
    for (;;) { }
}

static void idle_entry(void *arg)
{
    (void)arg;
    for (;;)
        port_idle();
}

void k_init(void)
{
    for (uint32_t p = 0; p < K_NPRIO; p++)
        ready[p] = NULL;
    ready_bits = 0;
    sleepers = NULL;
    k_sched.current = k_sched.next = NULL;
    k_ticks = 0;
    k_switch_requests = 0;
    k_ntasks = 0;
    k_task_create(&idle_task, "idle", idle_entry, NULL, idle_stack,
                  K_IDLE_STACK_WORDS, 0);
}

void k_task_create(k_task_t *t, const char *name, void (*entry)(void *),
                   void *arg, uint32_t *stack, uint32_t words, uint8_t prio)
{
    if (prio >= K_NPRIO || words < K_MIN_STACK_WORDS || k_ntasks >= K_MAX_TASKS)
        k_panic("bad task params", name);

    for (uint32_t i = 0; i < words; i++)
        stack[i] = K_STACK_FILL;
    stack[0] = K_STACK_CANARY;

    t->name = name;
    t->prio = prio;
    t->stack_base = stack;
    t->stack_words = words;
    t->run_ticks = 0;
    t->wake_tick = 0;
    t->sp = port_stack_init(stack + words, entry, arg, k_task_exit);

    uint32_t s = port_crit_enter();
    k_tasks[k_ntasks++] = t;
    ready_insert(t);
    reschedule();
    port_crit_exit(s);
}

void k_start(void)
{
    k_sched.current = k_sched.next = highest_ready();
    port_tick_init();
    port_start_first();
}

void k_yield(void)
{
    uint32_t s = port_crit_enter();
    k_task_t *t = k_sched.current;
    if (t->next != t)                  /* peers at this priority: go to back */
        ready[t->prio] = t->next;
    reschedule();
    port_crit_exit(s);                 /* PendSV is taken here if pended */
}

/* ---- sleep and tick ------------------------------------------------------ */

static inline int tick_reached(uint32_t now, uint32_t when)
{
    return (int32_t)(now - when) >= 0;      /* correct across 2^32 wrap */
}

void k_sleep(uint32_t ticks)
{
    if (ticks == 0) {
        k_yield();
        return;
    }
    uint32_t s = port_crit_enter();
    k_task_t *t = k_sched.current;
    ready_remove(t);
    t->state = K_SLEEPING;
    t->wake_tick = k_ticks + ticks;

    k_task_t **pp = &sleepers;             /* after equal wake ticks: FIFO */
    while (*pp && tick_reached(t->wake_tick, (*pp)->wake_tick))
        pp = &(*pp)->next;
    t->next = *pp;
    *pp = t;

    reschedule();
    port_crit_exit(s);
}

void k_tick(void)
{
    uint32_t s = port_crit_enter();
    uint32_t now = ++k_ticks;
    k_task_t *cur = k_sched.current;

    cur->run_ticks++;
    if (cur->stack_base[0] != K_STACK_CANARY)
        k_panic("stack overflow", cur->name);

    while (sleepers && tick_reached(now, sleepers->wake_tick)) {
        k_task_t *t = sleepers;
        sleepers = t->next;
        ready_insert(t);
    }

    /* time slice: if the running task has peers at its priority, rotate */
    if (cur->state == K_READY && ready[cur->prio] == cur && cur->next != cur)
        ready[cur->prio] = cur->next;

    reschedule();
    port_crit_exit(s);
}

/* ---- semaphores ---------------------------------------------------------- */

void k_sem_init(k_sem_t *s, int32_t initial)
{
    s->count = initial;
    s->waiters = NULL;
}

int k_sem_try(k_sem_t *s)
{
    int got = 0;
    uint32_t c = port_crit_enter();
    if (s->count > 0) {
        s->count--;
        got = 1;
    }
    port_crit_exit(c);
    return got;
}

void k_sem_take(k_sem_t *s)
{
    uint32_t c = port_crit_enter();
    if (s->count > 0) {
        s->count--;
        port_crit_exit(c);
        return;
    }
    k_task_t *t = k_sched.current;
    ready_remove(t);
    t->state = K_BLOCKED;

    k_task_t **pp = &s->waiters;
    while (*pp && (*pp)->prio >= t->prio)
        pp = &(*pp)->next;
    t->next = *pp;
    *pp = t;

    reschedule();
    port_crit_exit(c);
    /* We only get here after k_sem_give handed us the token directly
     * (it does not touch count when it wakes a waiter). */
}

void k_sem_give(k_sem_t *s)
{
    uint32_t c = port_crit_enter();
    k_task_t *t = s->waiters;
    if (t) {
        s->waiters = t->next;
        ready_insert(t);
        reschedule();
    } else {
        s->count++;
    }
    port_crit_exit(c);
}

/* ---- diagnostics --------------------------------------------------------- */

uint32_t k_stack_free(const k_task_t *t)
{
    uint32_t n = 0;
    for (uint32_t i = 1; i < t->stack_words && t->stack_base[i] == K_STACK_FILL; i++)
        n++;
    return n;
}

void k_panic(const char *why, const char *who)
{
    port_panic(why, who);
}
