#ifndef TASK_H
#define TASK_H
#include "kernel/types.h"

#define KERNEL_STACK_TOP 0x90000u     /* az indulasi (kernel) verem teteje */
#define MAX_TASKS       16
#define TASK_STACK_SIZE 8192

struct waitq { const char *nev; };

void task_init(void);
int  task_create(const char *nev, void (*fn)(void *), void *arg);
int  task_create_owned(const char *nev, void (*fn)(void *), void *arg, void *owner);
void task_set_switch_hook(void (*hook)(void *owner, u32 kstack_top));
void *task_current_owner(void);        /* a futo feladat folyamata (NULL = kernel szal) */
u32  task_current_pid(void);
int  task_poke(u32 pid);               /* alvo/varakozo feladat felebresztese */
int  task_yield(void);
void task_preempt(void);
void task_sleep_ms(u32 ms);
void task_mark_dead_current(void);     /* irq_lock alatt: a jelenlegi taszk azonnal T_DEAD, owner = 0 */
void task_exit(void) __attribute__((noreturn));
int  task_kill(u32 pid);
void task_dump(void);
void task_info(u32 pid);
void task_wait(struct waitq *q);
int  task_wake(struct waitq *q);
void task_preempt_disable(void);      /* preemptcio tiltasa; megszakitasokat NEM tilt (hasznald irq_lock()-tal) */
void task_preempt_enable(void);
void task_set_preempt(int on);
int  task_get_preempt(void);
u32  task_forced_switches(void);
#endif
