#ifndef SYSCALL_H
#define SYSCALL_H
#include "kernel/types.h"
#include "kernel/abi.h"

/* A syscall_entry_asm altal felepitett verem (alulrol felfele) */
struct syscall_regs {
    u32 gs, fs, es, ds;
    u32 edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
    u32 int_no, err_code;
    u32 eip, cs, eflags, useresp, ss;
} __attribute__((packed));

void syscall_init(void);
u32  syscall_dispatch(struct syscall_regs *r);
#endif
