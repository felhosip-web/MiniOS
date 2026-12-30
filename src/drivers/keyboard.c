#include "drivers/keyboard.h"
#include "kernel/idt.h"
#include "kernel/io.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "kernel/task.h"
#include "kernel/proc.h"

#define KB_SIZE 64
#define KEYS    58

static volatile u8 kb_buf[KB_SIZE];
static volatile u8 kb_head, kb_tail;
static struct waitq kb_waitq = { "billentyuzet" };
static volatile int irq_ctrl;                          /* a Ctrl allapota az IRQ oldalan */

static const char keymap[] =
    "\0\033" "1234567890-=\b\t" "qwertyuiop[]\n\0" "asdfghjkl;'`\0\\"
    "zxcvbnm,./\0*\0 ";
static const char keymap_shift[] =
    "\0\033" "!@#$%^&*()_+\b\t" "QWERTYUIOP{}\n\0" "ASDFGHJKL:\"~\0|"
    "ZXCVBNM<>?\0*\0 ";

struct interrupt_frame { u32 eip, cs, eflags; };

/* A szegmenseket es DF-et az assembly burkolo menti/allitja be/allitja vissza. */
static IRQ_HANDLER_USED void irq1_handler(struct interrupt_frame *frame) {
    (void)frame;
    u8 sc = inb(0x60);
    if (sc == 0x1D) irq_ctrl = 1;                      /* Ctrl le */
    else if (sc == 0x9D) irq_ctrl = 0;                 /* Ctrl fel */
    else if (sc == 0x2E && irq_ctrl) proc_sigint();    /* Ctrl+C: az elopteri folyamat leallitasa */

    u8 next = (kb_head + 1) % KB_SIZE;
    if (next != kb_tail) { kb_buf[kb_head] = sc; kb_head = next; }
    task_wake(&kb_waitq);
    pic_eoi(1);
}

extern void irq1_entry_asm(void);
#ifndef MINIOS_HOST
IRQ_WRAPPER(irq1_entry_asm, irq1_handler)
#endif

void keyboard_init(void) {
    idt_set(0x21, irq1_entry_asm);
    while (inb(0x64) & 1) inb(0x60);
    pic_unmask(1);
}

/* Scancode a pufferbol; -1, ha kozben *abort bealt. Az ellenorzes + elalvas egyben tortenik. */
static int kb_pop(volatile int *abort) {
    for (;;) {
        u32 f = irq_lock();
        if (kb_head != kb_tail) {
            u8 sc = kb_buf[kb_tail];
            kb_tail = (kb_tail + 1) % KB_SIZE;
            irq_unlock(f);
            return sc;
        }
        if (abort && *abort) { irq_unlock(f); return -1; }
        task_wait(&kb_waitq);
        irq_unlock(f);
        if (abort && *abort) return -1;
    }
}

int keyboard_getchar_abortable(volatile int *abort) {
    static int shift = 0, ctrl = 0;
    for (;;) {
        int sc = kb_pop(abort);
        if (sc < 0) return -1;
        if (sc == 0x2A || sc == 0x36) { shift = 1; continue; }
        if (sc == 0xAA || sc == 0xB6) { shift = 0; continue; }
        if (sc == 0x1D) { ctrl = 1; continue; }
        if (sc == 0x9D) { ctrl = 0; continue; }
        if (sc & 0x80) continue;
        if (ctrl) continue;                            /* Ctrl+billentyu nem karakter */
        if (sc < KEYS) {
            char c = shift ? keymap_shift[sc] : keymap[sc];
            if (c) return (unsigned char)c;
        }
    }
}

char keyboard_getchar(void) { return (char)keyboard_getchar_abortable(0); }

MODULE(4, "billentyuzet", "PS/2 billentyuzet (IRQ1)", keyboard_init);
