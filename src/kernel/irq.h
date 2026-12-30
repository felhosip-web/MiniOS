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

#ifdef MINIOS_HOST
#define IRQ_HANDLER_USED __attribute__((unused))
static inline void irq_kernel_state(void) {}
#else
#define IRQ_HANDLER_USED __attribute__((used))
#endif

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

/* A megszakitasok beleresi burkoloja: a CPU ring 3 -> ring 0 valtaskor NEM valtja
   at DS/ES/FS/GS-t, ezert a kernel-szegmenseket csak a C handler idejere allitjuk be,
   a megszakitott folyamat szelektorait pedig iret elott visszaallitjuk (lasd syscall.c).
   A handlernek sima C fuggvenynek kell lennie (struct interrupt_frame * paramaterszel),
   es `IRQ_HANDLER_USED`-dal kell jelolni, mert a call csak assemblybol hivodik. */
#define IRQ_WRAPPER(asm_name, c_handler) \
__asm__( \
    ".pushsection .text\n" \
    ".globl " #asm_name "\n" \
    #asm_name ":\n" \
    "    cld\n" \
    "    pushl %ds\n" \
    "    pushl %es\n" \
    "    pushl %fs\n" \
    "    pushl %gs\n" \
    "    movw $0x10, %ax\n" \
    "    movw %ax, %ds\n" \
    "    movw %ax, %es\n" \
    "    movw %ax, %fs\n" \
    "    movw %ax, %gs\n" \
    "    leal 16(%esp), %eax\n"         /* CPU-keret: EIP, CS, EFLAGS */ \
    "    pushl %eax\n" \
    "    call " #c_handler "\n" \
    "    addl $4, %esp\n" \
    "    popl %gs\n" \
    "    popl %fs\n" \
    "    popl %es\n" \
    "    popl %ds\n" \
    "    iret\n" \
    ".popsection\n");
#endif
#endif
