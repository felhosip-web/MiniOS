#ifndef GDT_TSS_H
#define GDT_TSS_H

#include "kernel/types.h"

#define SEL_KCODE  0x08u
#define SEL_KDATA  0x10u
#define SEL_UCODE  0x1Bu  // index 3 (0x18) | RPL 3
#define SEL_UDATA  0x23u  // index 4 (0x20) | RPL 3
#define SEL_TSS    0x28u  // index 5 (0x28) | RPL 0

struct tss_entry {
    u32 prev_tss;
    u32 esp0;
    u32 ss0;
    u32 esp1;
    u32 ss1;
    u32 esp2;
    u32 ss2;
    u32 cr3;
    u32 eip;
    u32 eflags;
    u32 eax, ecx, edx, ebx;
    u32 esp, ebp, esi, edi;
    u32 es, cs, ss, ds, fs, gs;
    u32 ldt;
    u16 trap;
    u16 iomap_base;
} __attribute__((packed));

void gdt_tss_init(void);
void tss_set_kernel_stack(u32 kstack_top);

#endif
