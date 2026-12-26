#include "kernel/bootinfo.h"
#include "kernel/kit.h"
#include "lib/kprintf.h"

static void bootinfo_init(void) {
    struct bootinfo *bi = bootinfo_get();
    if (!bootinfo_valid(bi)) {
        kprintf("[boot] FIGYELEM: nincs ervenyes bootinfo (magic/verzio hianyzik)\n");
        return;
    }
    kprintf("[boot] bootinfo v%u, drive=0x%x, mem low=%u KB high=%u KB, e820=%u, flags=0x%x\n",
            bi->version, bi->boot_drive, bi->mem_low_kb, bi->mem_high_kb, bi->e820_count, bi->flags);
}

MODULE(0, "bootinfo", "boot-atadas (stage2 -> kernel) ellenorzese", bootinfo_init);
