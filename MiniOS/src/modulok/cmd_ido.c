#include "kernel/kit.h"
#include "kernel/task.h"
#include "drivers/pit.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

static void cmd_ido(const char *arg) {
    (void)arg;
    kprintf("Fut: %u mp (%u tick)\n", pit_uptime_ms() / 1000, pit_ticks());
}
COMMAND("ido|uptime", "", "Mennyi ideje fut a rendszer", cmd_ido);

static void cmd_var(const char *arg) {
    u32 s = parse_uint(arg);
    kprintf("Alszom %u masodpercet...\n", s);
    task_sleep_ms(s * 1000);
    kprintf("Felebredtem\n");
}
COMMAND("var|sleep", "<mp>", "Varakozas (a CPU alszik)", cmd_var);
