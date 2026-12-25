#include "kernel/kit.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

static void cmd_osszeomlas(const char *t) {
    if (streq(t, "div0")) {
        __asm__ volatile("xor %%edx, %%edx; mov $1, %%eax;"
                         "xor %%ecx, %%ecx; div %%ecx" ::: "eax", "ecx", "edx");
    } else if (streq(t, "ud")) {
        __asm__ volatile("ud2");
    } else if (streq(t, "gp")) {
        __asm__ volatile("mov $0x28, %%ax; mov %%ax, %%ds" ::: "ax");
    } else if (streq(t, "pf")) {
        volatile u32 v = *(volatile u32 *)0xDEAD0000;
        (void)v;
    } else {
        kprintf("Hasznalat: osszeomlas <div0|ud|gp|pf>\n");
    }
}
COMMAND("osszeomlas|crash", "<tipus>", "Szandekos CPU hiba (teszt)", cmd_osszeomlas);
