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
static u32 pit_hz = 100;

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
    if (hz == 0) hz = 100;
    if (hz > PIT_BASE_HZ) hz = PIT_BASE_HZ;
    u32 div = PIT_BASE_HZ / hz;
    if (div == 0) div = 1;
    if (div > 0xFFFF) div = 0xFFFF;
    pit_hz = PIT_BASE_HZ / div;            /* valos frekvencia (oszto-csonkolas utan) */
    ms_per_tick = 1000 / pit_hz;
    if (ms_per_tick == 0) ms_per_tick = 1;
    outb(0x43, 0x36);
    outb(0x40, div & 0xFF);
    outb(0x40, (div >> 8) & 0xFF);
    idt_set(0x20, irq0_entry_asm);
    pic_unmask(0);
}

u32 pit_ticks(void)     { return ticks; }
u32 pit_uptime_ms(void) {
    u32 t = ticks;
    u32 h = pit_hz ? pit_hz : 100u;
    /* 32 bites: nincs szukseg libgcc 64 bites osztasra. */
    return (t / h) * 1000u + ((t % h) * 1000u) / h;
}

void pit_sleep_ms(u32 ms) {
    u32 h = pit_hz ? pit_hz : 100u;
    u32 delta = (ms / 1000u) * h + ((ms % 1000u) * h + 999u) / 1000u;
    if (delta == 0 && ms > 0) delta = 1;
    u32 target = ticks + delta;
    while ((i32)(ticks - target) < 0)
        __asm__ volatile("hlt");
}

static void pit_modul_init(void) { pit_init(100); }
MODULE(4, "pit", "rendszeridozito, 100 Hz", pit_modul_init);
