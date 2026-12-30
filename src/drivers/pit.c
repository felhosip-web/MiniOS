#include "drivers/pit.h"
#include "kernel/idt.h"
#include "kernel/io.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "kernel/task.h"
#include "kernel/proc.h"

#define PIT_BASE_HZ 1193182

static volatile u32 ticks = 0;
static u32 ms_per_tick = 10;

struct interrupt_frame { u32 eip, cs, eflags; };

/* A szegmenseket es DF-et az assembly burkolo menti/allitja be/allitja vissza. */
static IRQ_HANDLER_USED void irq0_handler(struct interrupt_frame *frame) {
    ticks++;
    pic_eoi(0);
    proc_tick(frame->cs);              /* felhasznaloi modban futo, leallitando folyamat kilovese */
    task_preempt();
}

extern void irq0_entry_asm(void);
#ifndef MINIOS_HOST
IRQ_WRAPPER(irq0_entry_asm, irq0_handler)
#endif

void pit_init(u32 hz) {
    u32 div = PIT_BASE_HZ / hz;
    ms_per_tick = 1000 / hz;
    outb(0x43, 0x36);
    outb(0x40, div & 0xFF);
    outb(0x40, div >> 8);
    idt_set(0x20, irq0_entry_asm);
    pic_unmask(0);
}

u32 pit_ticks(void)     { return ticks; }
u32 pit_uptime_ms(void) { return ticks * ms_per_tick; }

void pit_sleep_ms(u32 ms) {
    u32 target = ticks + (ms + ms_per_tick - 1) / ms_per_tick;
    while ((i32)(ticks - target) < 0)
        __asm__ volatile("hlt");
}

static void pit_modul_init(void) { pit_init(100); }
MODULE(4, "pit", "rendszeridozito, 100 Hz", pit_modul_init);
