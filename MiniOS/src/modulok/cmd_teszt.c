#include "kernel/kit.h"
#include "kernel/panic.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

static void cmd_osszeomlas(const char *t) {
    if (streq(t, "panik")) {
        kprintf("Szandekos kernel-panik: a baratsagos panik-kepernyo jelenik meg.\n");
        kernel_panic("TESZT PANIK",
                     "A 'osszeomlas panik' parancs szandekosan allitotta le a kernelt.\n"
                     "  Ez csak teszt: a gep es az adatok nincsenek veszelyben.",
                     "Nyomj [R]-t az ujrainditashoz, vagy [S]-t a biztonsagos leallitashoz.");
    } else if (streq(t, "div0")) {
        kprintf("Szandekos CPU-hiba: osztas nullaval (panik-kepernyo).\n");
        __asm__ volatile("xor %%edx, %%edx; mov $1, %%eax;"
                         "xor %%ecx, %%ecx; div %%ecx" ::: "eax", "ecx", "edx");
    } else if (streq(t, "ud")) {
        kprintf("Szandekos CPU-hiba: ismeretlen utasitas (panik-kepernyo).\n");
        __asm__ volatile("ud2");
    } else if (streq(t, "gp")) {
        kprintf("Szandekos CPU-hiba: vedelmi hiba (panik-kepernyo).\n");
        __asm__ volatile("mov $0x28, %%ax; mov %%ax, %%ds" ::: "ax");
    } else if (streq(t, "pf")) {
        kprintf("Szandekos CPU-hiba: laphiba (panik-kepernyo).\n");
        volatile u32 v = *(volatile u32 *)0xDEAD0000;
        (void)v;
    } else {
        kprintf("Hasznalat: osszeomlas <div0|ud|gp|pf|panik>\n");
        kprintf("  Mindegyik szandekosan panikot okoz; [R] ujraindit, [S] leallit.\n");
    }
}
COMMAND("osszeomlas|crash", "<div0|ud|gp|pf|panik>",
        "Szandekos hiba / panik (baratsagos hiba-kepernyo tesztele)", cmd_osszeomlas);
