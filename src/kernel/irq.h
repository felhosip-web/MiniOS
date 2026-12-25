#ifndef IRQ_H
#define IRQ_H
#include "kernel/types.h"

static inline u32 irq_lock(void) {
    u32 f;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(f) : : "memory");
    return f;
}
static inline void irq_unlock(u32 f) {
    __asm__ volatile("push %0; popf" : : "r"(f) : "memory", "cc");
}
#endif
