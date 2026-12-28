#include "kernel/bootinfo.h"
#include "kernel/bootlog.h"
#include "kernel/kit.h"

static void bootinfo_init(void) {
    struct bootinfo *bi = bootinfo_get();
    if (!bootinfo_valid(bi)) {
        bootlog_warn("boot", "nincs ervenyes bootinfo (regi stage2?) - "
                             "alapertelmezett memoria-terkeppel folytatjuk");
        return;
    }
    bootlog_ok("boot", "bootinfo v%u, drive=0x%x, mem low=%u KB, high=%u KB, e820=%u, flags=0x%x",
               bi->version, bi->boot_drive, bi->mem_low_kb, bi->mem_high_kb, bi->e820_count, bi->flags);
}

MODULE(0, "bootinfo", "boot-atadas (stage2 -> kernel) ellenorzese", bootinfo_init);
