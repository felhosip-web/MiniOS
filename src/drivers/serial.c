#include "drivers/serial.h"
#include "kernel/idt.h"
#include "kernel/io.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "kernel/task.h"
#include "kernel/bootlog.h"

#define COM1       0x3F8u
#define COM1_IER   (COM1 + 1)
#define COM1_IIR   (COM1 + 2)
#define COM1_FCR   (COM1 + 2)
#define COM1_LCR   (COM1 + 3)
#define COM1_MCR   (COM1 + 4)
#define COM1_LSR   (COM1 + 5)
#define COM1_SCR   (COM1 + 7)
#define IRQ_SERIAL 4
#define VEC_SERIAL (0x20 + IRQ_SERIAL)    /* IRQ4 -> 0x24 */

#define RX_SIZE 64

static int serial_ready = 0;
static volatile u8 rx_buf[RX_SIZE];
static volatile u8 rx_head = 0, rx_tail = 0;

/* A billentyuzet es a soros port kozos varakozasi soron alszik a shell. */
extern struct waitq console_waitq;

struct interrupt_frame { u32 eip, cs, eflags; };

static IRQ_HANDLER_USED void irq4_handler(struct interrupt_frame *frame) {
    (void)frame;
    /* IIR bit 0 = 1: nincs fuggo megszakitas. */
    for (;;) {
        u8 iir = inb(COM1_IIR);
        if (iir & 1) break;
        if ((iir & 0x0C) == 0x04 || (iir & 0x0C) == 0x0C) {
            while (inb(COM1_LSR) & 1) {
                u8 c = inb(COM1);
                u8 next = (u8)((rx_head + 1) % RX_SIZE);
                if (next != rx_tail) { rx_buf[rx_head] = c; rx_head = next; }
            }
        } else {
            break;                          /* modem-allapot valtozas: nem erdekel */
        }
    }
    task_wake(&console_waitq);
    pic_eoi(IRQ_SERIAL);
}

extern void irq4_entry_asm(void);
#ifndef MINIOS_HOST
IRQ_WRAPPER(irq4_entry_asm, irq4_handler)
#endif

void serial_init(void) {
    /* UART jelenlet ellenorzese (SCR visszaolvasasa): ha nincs COM1, nem engedelyezzuk az IRQ4-et. */
    outb(COM1_SCR, 0xAA);
    if (inb(COM1_SCR) != 0xAA) return;
    outb(COM1_SCR, 0x55);
    if (inb(COM1_SCR) != 0x55) return;

    outb(COM1_LCR, 0x80);                   /* DLAB=1: baud-oszto */
    outb(COM1, 0x0C);                       /* 9600 baud (1.8432 MHz / 12 / 16) */
    outb(COM1_IER, 0x00);
    outb(COM1_LCR, 0x03);                   /* 8N1, DLAB=0 */
    outb(COM1_FCR, 0x07);                   /* FIFO engedelyezese + torles */
    outb(COM1_MCR, 0x0B);                   /* DTR, RTS, OUT2 (IRQ engedely) */
    outb(COM1_IER, 0x01);                   /* RDA: fogadott bajt megszakitasa */
    serial_ready = 1;
    pic_eoi(IRQ_SERIAL);
    idt_set(VEC_SERIAL, irq4_entry_asm);
    pic_unmask(IRQ_SERIAL);
    bootlog_step("serial", "COM1 soros konzol (9600 8N1, IRQ4) aktiv");
}

static void serial_raw(char c) {
    /* Korlatos varakozas: ha nincs soros port / UART tele van, ne fagyasza a kernel. */
    for (int i = 0; i < 100000; i++) {
        if (inb(COM1_LSR) & 0x20) { outb(COM1, (u8)c); return; }
    }
}

void serial_putc(char c) {
    if (!serial_ready) return;
    if (c == '\n') { serial_raw('\r'); serial_raw('\n'); }
    else serial_raw(c);
}

int serial_has_data(void) {
    return serial_ready && rx_head != rx_tail;
}

char serial_pop_char(void) {
    char c = (char)rx_buf[rx_tail];
    rx_tail = (u8)((rx_tail + 1) % RX_SIZE);
    return c;
}

MODULE(2, "serial", "COM1 soros konzol (kimenet + bemenet, IRQ4)", serial_init);
