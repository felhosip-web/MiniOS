#include "kernel/kit.h"
#include "kernel/task.h"
#include "kernel/proc.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

static void cmd_inditas(const char *arg) {
    if (!*arg) {
        u32 n;
        const struct taskdef *d = kit_tasks(&n);
        kprintf("Elerheto feladatok:\n");
        for (u32 i = 0; i < n; i++) kprintf("  %-10s %s\n", d[i].nev, d[i].leiras);
        return;
    }
    const struct taskdef *d = kit_find_task(arg);
    if (!d) { kprintf("Nincs ilyen feladat: %s\n", arg); return; }
    int pid = task_create(d->nev, d->fn, 0);
    if (pid < 0) { kprintf("Nem sikerult elinditani (nincs hely)\n"); return; }
    kprintf("Elinditva: %s (PID %d)\n", d->nev, pid);
}
COMMAND("inditas|spawn", "[nev]", "Hatterfeladat inditasa / lista", cmd_inditas);

static void cmd_feladatok(const char *arg) { (void)arg; task_dump(); }
COMMAND("feladatok|ps", "", "Futo feladatok listaja", cmd_feladatok);

static void cmd_leallit(const char *arg) {
    u32 pid = parse_uint(arg);
    if (proc_kill(pid) == 0) { kprintf("Folyamat leallitasa kerve (PID %u)\n", pid); return; }
    if (task_kill(pid) == 0) kprintf("Feladat leallitva\n");
    else kprintf("Nincs ilyen feladat (a shell nem allithato le)\n");
}
COMMAND("leallit|kill", "<pid>", "Feladat leallitasa", cmd_leallit);

static void cmd_pidinfo(const char *arg) { task_info(parse_uint(arg)); }
COMMAND("pidinfo|pid", "[pid]", "Aktualis (vagy adott PID-u) folyamat adatai", cmd_pidinfo);

static void cmd_utemezes(const char *arg) {
    if (streq(arg, "be")) {
        task_set_preempt(1);
    } else if (streq(arg, "ki")) {
        task_set_preempt(0);
        kprintf("Figyelem: preempcio nelkul egy sosem lemondo feladat (pl. pocsek)\n");
        kprintf("lefagyasztja a rendszert. Ujrainditas: a QEMU ablak bezarasa.\n");
    }
    kprintf("Preemptiv utemezes: %s, kenyszeritett valtasok: %u\n",
            task_get_preempt() ? "be" : "ki", task_forced_switches());
}
COMMAND("utemezes|sched", "[be|ki]", "Preemptiv utemezes be/ki, allapot", cmd_utemezes);
