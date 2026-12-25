#ifndef IDT_H
#define IDT_H
void idt_init(void);
void idt_set(int vector, void *handler);
void idt_set_gate(int vector, void *handler, unsigned char flags);
void pic_unmask(int irq);
void pic_eoi(int irq);
#endif
