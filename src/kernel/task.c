#include "kernel/task.h"
#include "kernel/kit.h"
#include "kernel/irq.h"
#include "kernel/mem.h"
#include "drivers/pit.h"
#include "lib/kprintf.h"

#define TIMESLICE_TICKS 2

enum { T_FREE, T_READY, T_RUNNING, T_SLEEP, T_DEAD, T_WAIT };

static const char *const allapot[] =
    { "szabad", "kesz", "fut", "alszik", "kilepett", "varakozik" };

struct task {
    u32   esp;
    u32   pid;
    u32   wake;
    u32   switches;
    u8    state;
    char  name[16];
    void (*fn)(void *);
    void *arg;
    void *stack;
    struct waitq *wq;
    void *owner;                       /* a feladatot birtokolo folyamat (NULL = kernel szal) */
};

static struct task task_table[MAX_TASKS];
static int current = 0;
static u32 next_pid = 1;
static int preempt_on = 0;
static u32 slice_left = TIMESLICE_TICKS;
static u32 forced_switches = 0;
static u32 preempt_disabled = 0;
static void (*switch_hook)(void *owner, u32 kstack_top) = 0;   /* CR3 + TSS.esp0 valtas */

void task_switch(u32 *old_esp, u32 new_esp);
__asm__(
    ".pushsection .text\n"
    ".globl task_switch\n"
    "task_switch:\n"
    "    movl 4(%esp), %eax\n"
    "    movl 8(%esp), %edx\n"
    "    pushl %ebp\n"
    "    pushl %ebx\n"
    "    pushl %esi\n"
    "    pushl %edi\n"
    "    movl %esp, (%eax)\n"
    "    movl %edx, %esp\n"
    "    popl %edi\n"
    "    popl %esi\n"
    "    popl %ebx\n"
    "    popl %ebp\n"
    "    ret\n"
    ".popsection\n"
);

void task_init(void) {
    for (int i = 0; i < MAX_TASKS; i++) task_table[i].state = T_FREE;
    struct task *t = &task_table[0];
    t->pid = next_pid++;
    t->state = T_RUNNING;
    t->wq = 0;
    t->owner = 0;
    t->name[0] = 's'; t->name[1] = 'h'; t->name[2] = 'e';
    t->name[3] = 'l'; t->name[4] = 'l'; t->name[5] = 0;
    current = 0;
    slice_left = TIMESLICE_TICKS;
    preempt_on = 1;
}

static void reap(void) {
    for (int i = 1; i < MAX_TASKS; i++) {
        struct task *t = &task_table[i];
        if (t->state == T_DEAD && i != current) {
            kfree(t->stack);
            t->stack = 0;
            t->state = T_FREE;
        }
    }
}

static void task_trampoline(void) {
    __asm__ volatile("sti");
    struct task *t = &task_table[current];
    t->fn(t->arg);
    task_exit();
}

int task_create_owned(const char *nev, void (*fn)(void *), void *arg, void *owner) {
    u32 fl = irq_lock();
    int idx = -1;
    for (int i = 1; i < MAX_TASKS; i++)
        if (task_table[i].state == T_FREE) { idx = i; break; }
    if (idx < 0) { irq_unlock(fl); return -1; }

    void *stack = kmalloc(TASK_STACK_SIZE);
    if (!stack) { irq_unlock(fl); return -1; }

    struct task *t = &task_table[idx];
    t->stack = stack;
    t->fn = fn;
    t->arg = arg;
    t->pid = next_pid++;
    t->switches = 0;
    t->wq = 0;
    t->owner = owner;                  /* a READY allapot ELOTT beallitva: az utemezo mar latja */
    int i = 0;
    for (; nev[i] && i < 15; i++) t->name[i] = nev[i];
    t->name[i] = 0;

    u32 *sp = (u32 *)((u8 *)stack + TASK_STACK_SIZE);
    *--sp = 0;
    *--sp = (u32)task_trampoline;
    *--sp = 0;
    *--sp = 0;
    *--sp = 0;
    *--sp = 0;
    t->esp = (u32)sp;
    t->state = T_READY;
    int pid = (int)t->pid;
    irq_unlock(fl);
    return pid;
}

int task_create(const char *nev, void (*fn)(void *), void *arg) {
    return task_create_owned(nev, fn, arg, 0);
}

static int schedule(void) {
    reap();

    struct task *old = &task_table[current];
    if (old->state == T_RUNNING) old->state = T_READY;

    u32 now = pit_uptime_ms();
    int next = -1;
    for (int i = 1; i <= MAX_TASKS; i++) {
        int idx = (current + i) & (MAX_TASKS - 1);
        struct task *t = &task_table[idx];
        if (t->state == T_SLEEP && (i32)(now - t->wake) >= 0) t->state = T_READY;
        if (t->state == T_READY) { next = idx; break; }
    }
    if (next < 0) return 0;

    struct task *nw = &task_table[next];
    nw->state = T_RUNNING;
    if (next == current) return 0;

    nw->switches++;
    slice_left = TIMESLICE_TICKS;
    current = next;
    if (switch_hook)                                   /* uj cimter (CR3) es kernel verem (TSS.esp0) */
        switch_hook(nw->owner, nw->stack ? (u32)nw->stack + TASK_STACK_SIZE : KERNEL_STACK_TOP);
    task_switch(&old->esp, nw->esp);
    return 1;
}

int task_yield(void) {
    u32 fl = irq_lock();
    int r = schedule();
    irq_unlock(fl);
    return r;
}

void task_preempt(void) {
    if (!preempt_on || preempt_disabled) return;
    if (slice_left > 1) { slice_left--; return; }
    slice_left = TIMESLICE_TICKS;
    if (schedule()) forced_switches++;
}

void task_wait(struct waitq *q) {
    struct task *t = &task_table[current];
    t->wq = q;
    t->state = T_WAIT;
    while (t->state == T_WAIT) {
        if (!schedule())
            __asm__ volatile("sti; hlt; cli" ::: "memory");
    }
}

int task_wake(struct waitq *q) {
    u32 fl = irq_lock();
    int n = 0;
    for (int i = 0; i < MAX_TASKS; i++) {
        struct task *t = &task_table[i];
        if (t->state == T_WAIT && t->wq == q) {
            t->state = T_READY;
            t->wq = 0;
            n++;
        }
    }
    irq_unlock(fl);
    return n;
}

void task_sleep_ms(u32 ms) {
    struct task *t = &task_table[current];
    u32 fl = irq_lock();
    t->wake = pit_uptime_ms() + ms;
    t->state = T_SLEEP;
    irq_unlock(fl);
    while (t->state == T_SLEEP) {
        task_yield();
        if (t->state == T_SLEEP) __asm__ volatile("sti; hlt" ::: "memory");
    }
}

void task_mark_dead_current(void) {                       /* irq_lock alatt hivando */
    struct task *t = &task_table[current];
    t->wq = 0;
    t->owner = 0;                                         /* ne maradjon zombi/ujrahasznosított folyamatra mutato */
    t->state = T_DEAD;
}

void task_exit(void) {
    u32 fl = irq_lock();
    task_mark_dead_current();
    irq_unlock(fl);
    for (;;) {
        task_yield();
        __asm__ volatile("sti; hlt" ::: "memory");
    }
}

int task_kill(u32 pid) {
    u32 fl = irq_lock();
    for (int i = 1; i < MAX_TASKS; i++) {
        struct task *t = &task_table[i];
        if (t->state != T_FREE && t->state != T_DEAD && t->pid == pid) {
            if (i == current) { irq_unlock(fl); task_exit(); }
            t->wq = 0;
            t->owner = 0;
            t->state = T_DEAD;
            irq_unlock(fl);
            return 0;
        }
    }
    irq_unlock(fl);
    return -1;
}

void task_dump(void) {
    u32 fl = irq_lock();
    kprintf("  %-4s %-12s %-9s %s\n", "PID", "NEV", "ALLAPOT", "VALTASOK");
    for (int i = 0; i < MAX_TASKS; i++) {
        struct task *t = &task_table[i];
        if (t->state == T_FREE) continue;
        kprintf("  %-4u %-12s %-9s %u\n", t->pid, t->name, allapot[t->state], t->switches);
    }
    irq_unlock(fl);
}

void task_info(u32 pid) {
    u32 fl = irq_lock();
    int idx = -1, n_kesz = 0, n_alszik = 0, n_var = 0;
    for (int i = 0; i < MAX_TASKS; i++) {
        struct task *t = &task_table[i];
        if (t->state == T_READY) n_kesz++;
        if (t->state == T_SLEEP) n_alszik++;
        if (t->state == T_WAIT)  n_var++;
        if (t->state != T_FREE && t->state != T_DEAD &&
            (pid ? t->pid == pid : i == current))
            idx = i;
    }
    if (idx < 0) { irq_unlock(fl); kprintf("Nincs ilyen PID: %u\n", pid); return; }

    struct task *t = &task_table[idx];
    u32 sp;
    if (idx == current) __asm__ volatile("mov %%esp, %0" : "=r"(sp));
    else                sp = t->esp;
    u32 top = t->stack ? (u32)t->stack + TASK_STACK_SIZE : KERNEL_STACK_TOP;

    kprintf("Folyamat-info:\n");
    kprintf("  PID:       %u%s\n", t->pid, idx == current ? "  (az aktualis folyamat)" : "");
    kprintf("  nev:       %s\n", t->name);
    kprintf("  allapot:   %s\n", allapot[t->state]);
    if (t->state == T_WAIT && t->wq)
        kprintf("  var erre:  %s\n", t->wq->nev);
    if (t->state == T_SLEEP)
        kprintf("  ebredes:   %d ms mulva\n", (i32)(t->wake - pit_uptime_ms()));
    kprintf("  valtasok:  %u\n", t->switches);
    if (t->stack)
        kprintf("  verem:     %u B hasznalt / %u B\n", top - sp, (u32)TASK_STACK_SIZE);
    else
        kprintf("  verem:     %u B hasznalt (inditasi verem, teteje 0x%08X)\n", top - sp, top);
    kprintf("  rendszer:  kesz %d, alvo %d, varakozo %d\n", n_kesz, n_alszik, n_var);
    irq_unlock(fl);
}

void task_set_switch_hook(void (*hook)(void *owner, u32 kstack_top)) { switch_hook = hook; }

void *task_current_owner(void) { return task_table[current].owner; }
u32   task_current_pid(void)   { return task_table[current].pid; }

/* Felebreszti az alvo / varakozo feladatot (pl. leallitashoz): 1, ha volt mit. */
int task_poke(u32 pid) {
    u32 fl = irq_lock();
    int r = 0;
    for (int i = 1; i < MAX_TASKS; i++) {
        struct task *t = &task_table[i];
        if (t->pid == pid && (t->state == T_SLEEP || t->state == T_WAIT)) {
            t->wq = 0;
            t->state = T_READY;
            r = 1;
        }
    }
    irq_unlock(fl);
    return r;
}

void task_preempt_disable(void) { preempt_disabled++; }
void task_preempt_enable(void)  { if (preempt_disabled) preempt_disabled--; }

void task_set_preempt(int on)   { preempt_on = on; slice_left = TIMESLICE_TICKS; }
int  task_get_preempt(void)     { return preempt_on; }
u32  task_forced_switches(void) { return forced_switches; }

MODULE(4, "feladatok", "preemptiv utemezo", task_init);
