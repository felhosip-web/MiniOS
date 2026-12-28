#ifndef IRQ_H
#define IRQ_H
#include "kernel/types.h"
static inline u32 irq_lock(void) { return 0; }
static inline void irq_unlock(u32 f) { (void)f; }
#endif
