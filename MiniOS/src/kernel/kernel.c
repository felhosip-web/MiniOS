#include "kernel/kit.h"
#include "kernel/io.h"
#include "kernel/shell.h"
#include "kernel/config.h"
#include "kernel/bootlog.h"
#include "drivers/screen.h"
#include "lib/kprintf.h"

extern char bss_begin[], bss_end[];

__attribute__((section(".text.entry")))
void kernel_main(void) {
    for (volatile u8 *p = (volatile u8 *)bss_begin; p < (volatile u8 *)bss_end; p++)
        *p = 0;

    outb(0x92, inb(0x92) | 2);
    scr_init();
    bootlog_step("boot", "%s kernel inditasa (.bss kesz, A20 aktiv)", OS_NAME);

    kit_init_modules();

    bootlog_step("irq", "megszakitasok engedelyezese (STI)");
    __asm__ volatile("sti");

    bootlog_ok("shell", "rendszerprompt inditasa");
    shell_run();
}
