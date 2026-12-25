#include "kernel/kit.h"
#include "kernel/config.h"
#include "kernel/version.h"
#include "kernel/io.h"
#include "drivers/screen.h"
#include "drivers/keyboard.h"
#include "lib/kprintf.h"

static void cmd_sugo(const char *arg) {
    (void)arg;
    u32 n;
    const struct command *c = kit_commands(&n);
    kprintf("Elerheto parancsok (%u):\n", n);
    int sor = 1;
    for (u32 i = 0; i < n; i++) {
        if (sor >= 23) {
            kprintf("-- tovabb: barmely billentyu --\n");
            keyboard_getchar();
            sor = 0;
        }
        kprintf("  %-18s %-8s %s\n", c[i].nev, c[i].args, c[i].leiras);
        sor++;
    }
}
COMMAND("sugo|help", "", "Parancsok listaja", cmd_sugo);

static void cmd_torol(const char *arg) { (void)arg; scr_clear(scr_get_attr()); }
COMMAND("torol|clear", "", "Kepernyo torlese", cmd_torol);

static void cmd_visszhang(const char *arg) { kprintf("%s\n", arg); }
COMMAND("visszhang|echo", "<szoveg>", "Szoveg kiirasa", cmd_visszhang);

static void cmd_verzio(const char *arg) {
    (void)arg;
    kprintf("%s v%s\n", OS_NAME, kernel_version);
    kprintf("  build:   #%u  %s\n", kernel_build_no, kernel_build_date);
    kprintf("  git:     %s\n", kernel_git);
    kprintf("  fordito: gcc %s\n", kernel_compiler);
}
COMMAND("verzio|ver", "", "Verzio es build adatok", cmd_verzio);

static void cmd_modulok(const char *arg) {
    (void)arg;
    u32 n;
    const struct module *m = kit_modules(&n);
    for (u32 i = 0; i < n; i++) kprintf("  %-13s %s\n", m[i].nev, m[i].leiras);
}
COMMAND("modulok|modules", "", "Betoltott modulok", cmd_modulok);

static void cmd_ujrainditas(const char *arg) { (void)arg; outb(0x64, 0xFE); }
COMMAND("ujrainditas|reboot", "", "Ujrainditas", cmd_ujrainditas);
