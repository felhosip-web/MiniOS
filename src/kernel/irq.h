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

#ifndef MINIOS_HOST
/* Ring 3-bol erkezo megszakitas/kivetelnel a CPU nem allitja at DS/ES/FS/GS-t,
   es a felhasznalo DF flagje is itt maradhat: allitsuk vissza a kernel allapotot,
   mielott barmilyen C kod (pl. memset/memcpy) lefutna. */
static inline void irq_kernel_state(void) {
    __asm__ volatile("cld\n\t"
                     "movw $0x10, %%ax\n\t"
                     "movw %%ax, %%ds\n\t"
                     "movw %%ax, %%es\n\t"
                     "movw %%ax, %%fs\n\t"
                     "movw %%ax, %%gs\n\t"
                     : : : "ax", "memory");
}
#endif
#endif
