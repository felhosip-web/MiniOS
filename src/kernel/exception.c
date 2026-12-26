#include "kernel/exception.h"
#include "kernel/idt.h"
#include "kernel/kit.h"
#include "kernel/panic.h"

struct interrupt_frame { u32 eip, cs, eflags; };

static inline u32 read_cr2(void) {
    u32 v;
    __asm__ volatile("mov %%cr2, %0" : "=r"(v));
    return v;
}

#define EXC_NOERR(n) \
    __attribute__((interrupt)) static void exc_##n(struct interrupt_frame *f) \
    { exception_panic(n, 0, 0, f->eip, f->cs, f->eflags, (n == 14) ? read_cr2() : 0); }
#define EXC_ERR(n) \
    __attribute__((interrupt)) static void exc_##n(struct interrupt_frame *f, u32 err) \
    { exception_panic(n, 1, err, f->eip, f->cs, f->eflags, (n == 14) ? read_cr2() : 0); }

EXC_NOERR(0)  EXC_NOERR(1)  EXC_NOERR(2)  EXC_NOERR(3)
EXC_NOERR(4)  EXC_NOERR(5)  EXC_NOERR(6)  EXC_NOERR(7)
EXC_ERR(8)    EXC_NOERR(9)  EXC_ERR(10)   EXC_ERR(11)
EXC_ERR(12)   EXC_ERR(13)   EXC_ERR(14)   EXC_NOERR(15)
EXC_NOERR(16) EXC_ERR(17)   EXC_NOERR(18) EXC_NOERR(19)
EXC_NOERR(20) EXC_ERR(21)   EXC_NOERR(22) EXC_NOERR(23)
EXC_NOERR(24) EXC_NOERR(25) EXC_NOERR(26) EXC_NOERR(27)
EXC_NOERR(28) EXC_NOERR(29) EXC_ERR(30)   EXC_NOERR(31)

static void *const handlers[32] = {
    exc_0,  exc_1,  exc_2,  exc_3,  exc_4,  exc_5,  exc_6,  exc_7,
    exc_8,  exc_9,  exc_10, exc_11, exc_12, exc_13, exc_14, exc_15,
    exc_16, exc_17, exc_18, exc_19, exc_20, exc_21, exc_22, exc_23,
    exc_24, exc_25, exc_26, exc_27, exc_28, exc_29, exc_30, exc_31
};

void exceptions_init(void) {
    for (int i = 0; i < 32; i++) idt_set(i, handlers[i]);
}

MODULE(2, "kivetelek", "CPU kivetelkezelok", exceptions_init);
