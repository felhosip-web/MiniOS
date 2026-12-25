#include "kernel/idt.h"
#include "kernel/io.h"
#include "kernel/kit.h"

struct idt_entry {
    u16 off_lo; u16 sel; u8 zero; u8 flags; u16 off_hi;
} __attribute__((packed));
struct idtr { u16 limit; u32 base; } __attribute__((packed));

static struct idt_entry idt[256];

void idt_set_gate(int n, void *handler, unsigned char flags) {
    u32 a = (u32)handler;
    idt[n].off_lo = a & 0xFFFF;
    idt[n].sel    = 0x08;
    idt[n].zero   = 0;
    idt[n].flags  = flags;
    idt[n].off_hi = a >> 16;
}

void idt_set(int n, void *handler) {
    idt_set_gate(n, handler, 0x8E);
}

static void pic_remap(void) {
    outb(0x20, 0x11); outb(0xA0, 0x11);
    outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 0x04); outb(0xA1, 0x02);
    outb(0x21, 0x01); outb(0xA1, 0x01);
    outb(0x21, 0xFF); outb(0xA1, 0xFF);
}

void pic_unmask(int irq) {
    u16 port = irq < 8 ? 0x21 : 0xA1;
    outb(port, inb(port) & ~(1 << (irq & 7)));
}

void pic_eoi(int irq) {
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

void idt_init(void) {
    pic_remap();
    struct idtr r = { sizeof idt - 1, (u32)idt };
    __asm__ volatile("lidt %0" : : "m"(r));
}

MODULE(1, "idt", "megszakitas-tabla es PIC", idt_init);
