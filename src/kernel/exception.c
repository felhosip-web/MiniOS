#include "kernel/exception.h"
#include "kernel/idt.h"
#include "kernel/io.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "drivers/vga.h"
#include "kernel/proc.h"
#include "lib/kprintf.h"

struct interrupt_frame { u32 eip, cs, eflags; };

static const char *names[32] = {
    "Divide Error (#DE)", "Debug (#DB)", "NMI", "Breakpoint (#BP)",
    "Overflow (#OF)", "BOUND Range Exceeded (#BR)", "Invalid Opcode (#UD)",
    "Device Not Available (#NM)", "Double Fault (#DF)",
    "Coprocessor Segment Overrun", "Invalid TSS (#TS)",
    "Segment Not Present (#NP)", "Stack-Segment Fault (#SS)",
    "General Protection Fault (#GP)", "Page Fault (#PF)", "Reserved",
    "x87 FPU Error (#MF)", "Alignment Check (#AC)", "Machine Check (#MC)",
    "SIMD FP Exception (#XM)", "Virtualization (#VE)", "Control Protection (#CP)",
    "Reserved", "Reserved", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved",
    "Security Exception (#SX)", "Reserved"
};

static void __attribute__((noreturn))
panic(u32 vec, int has_err, u32 err, struct interrupt_frame *f) {
    __asm__ volatile("cli");
    irq_kernel_state();

    /* Felhasznaloi program hibaja: nem a kernel hibas, csak a folyamatot lojuk ki.
       (proc_fault nem ter vissza, ha van folyamat.) */
    if ((f->cs & 3) == 3) {
        u32 cr2 = 0;
        if (vec == 14) __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        proc_fault(vec, has_err ? err : 0u, f->eip, cr2);
    }

    vga_hw_set_cursor_shape(VGA_CURSOR_HIDDEN);
    vga_set_color(vga_attr(VGA_WHITE, VGA_RED));
    vga_clear();
    vga_print("*** KERNEL PANIC ***\n\n");
    vga_print("Kivetel: "); vga_print_dec(vec);
    vga_print(" - "); vga_print(names[vec]); vga_print("\n\n");

    if (has_err) {
        vga_print("Hibakod: 0x"); vga_print_hex(err); vga_putc('\n');
        if (vec == 13) {
            vga_print("  GDT/szelektor index: "); vga_print_dec(err >> 3); vga_putc('\n');
        }
    }
    vga_print("EIP:     0x"); vga_print_hex(f->eip);    vga_putc('\n');
    vga_print("CS:      0x"); vga_print_hex(f->cs);     vga_putc('\n');
    vga_print("EFLAGS:  0x"); vga_print_hex(f->eflags); vga_putc('\n');

    if (vec == 14) {
        u32 cr2;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        vga_print("CR2:     0x"); vga_print_hex(cr2);
        vga_print("  (a hibas cim)\n");
        vga_print("  ok: ");
        vga_print(err & 1 ? "jogsertes" : "nincs lekepezve");
        vga_print(err & 2 ? ", iras\n" : ", olvasas\n");
    }

    vga_print("\nBarmely billentyure ujrainditas...");

    for (;;) {
        while (!(inb(0x64) & 1)) ;
        if (!(inb(0x60) & 0x80)) break;
    }
    outb(0x64, 0xFE);
    for (;;) __asm__ volatile("hlt");
}

#define EXC_NOERR(n) \
    __attribute__((interrupt)) static void exc_##n(struct interrupt_frame *f) \
    { panic(n, 0, 0, f); }
#define EXC_ERR(n) \
    __attribute__((interrupt)) static void exc_##n(struct interrupt_frame *f, u32 err) \
    { panic(n, 1, err, f); }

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
