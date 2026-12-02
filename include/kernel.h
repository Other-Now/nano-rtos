/* nano-rtos kernel API.
 *
 * Model: fixed-priority preemptive scheduling (8 levels, higher number wins),
 * round-robin time slicing between tasks of equal priority (1 tick slice),
 * tick-based sleep, counting semaphores. No dynamic allocation: the caller
 * owns every TCB and stack.
 *
 * Rules the kernel relies on:
 *   - k_sleep / k_sem_take / k_yield are thread-only (never from an ISR).
 *   - k_sem_give is safe from thread context and from ISRs whose priority is
 *     at or below PORT_KERNEL_BASEPRI ("kernel-aware" interrupts).
 *   - Interrupts above that threshold are never masked by the kernel and must
 *     not call into it.
 */
#ifndef NANO_RTOS_KERNEL_H
#define NANO_RTOS_KERNEL_H

#include <stddef.h>
#include <stdint.h>

#define K_NPRIO            8u
#define K_MAX_TASKS        16u
#define K_MIN_STACK_WORDS  32u          /* 16 words of saved context + slack */
#define K_IDLE_STACK_WORDS 64u
#define K_STACK_FILL       0xA5A5A5A5u  /* untouched-stack pattern (high-water mark) */
#define K_STACK_CANARY     0xDEADBEEFu  /* lowest word of every stack */

enum { K_READY = 0, K_SLEEPING, K_BLOCKED, K_DEAD };

typedef struct k_task {
    uint32_t *sp;               /* MUST stay first: context.S uses offset 0 */
    struct k_task *next, *prev; /* ready ring, or singly-linked sleep/wait list */
    uint32_t wake_tick;
    uint32_t *stack_base;
    uint32_t stack_words;
    const char *name;
    uint32_t run_ticks;         /* ticks during which this task was current */
    uint8_t prio;
    uint8_t state;
} k_task_t;

typedef struct {
    int32_t count;
    k_task_t *waiters;          /* sorted by priority, FIFO among equals */
} k_sem_t;

/* current and next sit next to each other so PendSV reaches both from one
 * base register (offsets 0 and 4). */
typedef struct {
    k_task_t *current;
    k_task_t *next;
} k_sched_t;

extern k_sched_t k_sched;
extern volatile uint32_t k_ticks;
extern uint32_t k_switch_requests;   /* times a PendSV was pended */
extern k_task_t *k_tasks[K_MAX_TASKS];
extern uint32_t k_ntasks;

void k_init(void);
void k_task_create(k_task_t *t, const char *name, void (*entry)(void *),
                   void *arg, uint32_t *stack, uint32_t words, uint8_t prio);
void k_start(void);                 /* does not return on target */

void k_yield(void);
void k_sleep(uint32_t ticks);
void k_tick(void);                  /* from the tick ISR */

void k_sem_init(k_sem_t *s, int32_t initial);
void k_sem_take(k_sem_t *s);
int  k_sem_try(k_sem_t *s);         /* 1 = got it, 0 = would block */
void k_sem_give(k_sem_t *s);

uint32_t k_stack_free(const k_task_t *t);  /* words never written */
void k_panic(const char *why, const char *who) __attribute__((noreturn));

#endif
