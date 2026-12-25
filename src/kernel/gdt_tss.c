#include "kernel/gdt_tss.h"
#include "kernel/kit.h"
#include "lib/kprintf.h"

extern void *memset(void *d, int c, u32 n);

struct gdt_desc {
    u16 limit_lo;
    u16 base_lo;
    u8  base_mid;
    u8  access;
    u8  gran;
    u8  base_hi;
} __attribute__((packed));

struct gdt_ptr {
    u16 limit;
    u32 base;
} __attribute__((packed));

static struct gdt_desc gdt[6];
static struct tss_entry tss;

static void set_gdt_entry(int idx, u32 base, u32 limit, u8 access, u8 gran) {
    gdt[idx].limit_lo = limit & 0xFFFF;
    gdt[idx].base_lo  = base & 0xFFFF;
    gdt[idx].base_mid = (base >> 16) & 0xFF;
    gdt[idx].access   = access;
    gdt[idx].gran     = ((limit >> 16) & 0x0F) | (gran & 0xF0);
    gdt[idx].base_hi  = (base >> 24) & 0xFF;
}

void tss_set_kernel_stack(u32 kstack_top) {
    tss.esp0 = kstack_top;
}

void gdt_tss_init(void) {
    memset(gdt, 0, sizeof(gdt));
    memset(&tss, 0, sizeof(tss));

    // 0: Null
    set_gdt_entry(0, 0, 0, 0, 0);
    // 1 (0x08): Ring 0 Code
    set_gdt_entry(1, 0, 0xFFFFF, 0x9A, 0xCF);
    // 2 (0x10): Ring 0 Data
    set_gdt_entry(2, 0, 0xFFFFF, 0x92, 0xCF);
    // 3 (0x18 | 3 = 0x1B): Ring 3 Code (DPL=3)
    set_gdt_entry(3, 0, 0xFFFFF, 0xFA, 0xCF);
    // 4 (0x20 | 3 = 0x23): Ring 3 Data (DPL=3)
    set_gdt_entry(4, 0, 0xFFFFF, 0xF2, 0xCF);
    // 5 (0x28): TSS (available 32-bit TSS, DPL=0)
    u32 tss_base = (u32)&tss;
    u32 tss_lim  = (u32)sizeof(tss) - 1u;
    set_gdt_entry(5, tss_base, tss_lim, 0x89, 0x00);

    tss.ss0 = SEL_KDATA;
    u32 sp;
    __asm__ volatile("mov %%esp, %0" : "=r"(sp));
    tss.esp0 = sp;
    tss.iomap_base = sizeof(tss);

    struct gdt_ptr gp = { sizeof(gdt) - 1, (u32)gdt };
    __asm__ volatile(
        "lgdt %0\n"
        "mov $0x10, %%ax\n"
        "mov %%ax, %%ds\n"
        "mov %%ax, %%es\n"
        "mov %%ax, %%fs\n"
        "mov %%ax, %%gs\n"
        "mov %%ax, %%ss\n"
        "ljmp $0x08, $.reload_cs\n"
        ".reload_cs:\n"
        "mov $0x28, %%ax\n"
        "ltr %%ax\n"
        : : "m"(gp) : "ax", "memory"
    );
}

MODULE(2, "gdt_tss", "Ring 3 GDT szegmensek es TSS", gdt_tss_init);
