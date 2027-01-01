#ifndef SERIAL_H
#define SERIAL_H
/* COM1 (0x3F8) soros konzol: QEMU -nographic / -serial stdio es valodi gep diagnosztikahoz. */
void serial_init(void);
void serial_putc(char c);                  /* vga_putc/SCR mirorozza ide a kimenetet */
int  serial_has_data(void);                /* irq_lock alatt hivando */
char serial_pop_char(void);                /* irq_lock alatt hivando */
#endif
