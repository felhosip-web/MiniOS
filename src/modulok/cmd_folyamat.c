#include "kernel/kit.h"
#include "kernel/proc.h"
#include "kernel/progs.h"
#include "kernel/elf.h"
#include "kernel/shell.h"
#include "kernel/monfs.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

/* "program arg1 arg2" -> argv (a sor helyben darabolodik) */
static int split_args(char *line, char **argv, int max) {
    int argc = 0;
    while (*line && argc < max) {
        while (*line == ' ') *line++ = 0;
        if (!*line) break;
        argv[argc++] = line;
        while (*line && *line != ' ') line++;
    }
    return argc;
}

static const char *err_text(int e) {
    switch (-e) {
    case E_NOENT: return "nincs ilyen program (kereses: /bin, /app, / vagy teljes utvonal)";
    case E_NOMEM: return "nincs eleg memoria / tul sok folyamat / tul nagy program";
    case E_INVAL: return "ervenytelen program";
    case E_NAMETOOLONG: return "tul hosszu utvonal";
    default:      return "hiba";
    }
}

static void futtat(const char *arg, int fg) {
    char line[96];
    u32 n = 0;
    for (; arg[n] && n < sizeof(line) - 1; n++) line[n] = arg[n];
    line[n] = 0;

    char *argv[PROC_MAX_ARGS];
    int argc = split_args(line, argv, PROC_MAX_ARGS);
    if (argc == 0) { kprintf("Hasznalat: %s <program> [argumentumok]   (lista: programok)\n", fg ? "futtat" : "hatter"); return; }

    int pid = proc_spawn_path(argv[0], argc, argv, fg);
    if (pid < 0) {
        kprintf("Nem indithato: %s (%s, kod %d)\n", argv[0], err_text(pid), pid);
        if (elf_error()[0]) kprintf("  ok: %s\n", elf_error());
        return;
    }
    if (!fg) { kprintf("Hatterben elindult: %s (PID %d)\n", argv[0], pid); return; }

    struct proc_exit ex;
    proc_wait((u32)pid, &ex);                             /* a shell alszik, amig a folyamat kilep */
    if (ex.reason == EXIT_FAULT)       kprintf("[PID %d] hiba miatt leallt (kod %d)\n", pid, ex.code);
    else if (ex.reason == EXIT_KILLED) kprintf("[PID %d] leallitva (Ctrl+C / kill)\n", pid);
    else                               kprintf("[PID %d] kilepett (kod %d)\n", pid, ex.code);
}

static void cmd_futtat(const char *arg) { futtat(arg, 1); }
COMMAND("futtat|run", "<prg> [arg]", "Alkalmazas futtatasa (Ctrl+C: leallit)", cmd_futtat);

static void cmd_hatter(const char *arg) { futtat(arg, 0); }
COMMAND("hatter|bg", "<prg> [arg]", "Alkalmazas inditasa a hatterben", cmd_hatter);

static void cmd_folyamatok(const char *arg) { (void)arg; proc_dump(); }
COMMAND("folyamatok|procs", "", "Folyamatok (Ring 3) listaja", cmd_folyamatok);

static void cmd_programok(const char *arg) {
    (void)arg;
    kprintf("Beagyazott alkalmazasok (a /bin-be telepulnek):\n");
    for (unsigned i = 0; i < builtin_prog_count; i++)
        kprintf("  %-10s %u bajt\n", builtin_progs[i].name, (u32)(builtin_progs[i].end - builtin_progs[i].start));
}
COMMAND("programok|progs", "", "Elerheto alkalmazasok", cmd_programok);

static void cmd_ring3_teszt(const char *arg) { (void)arg; futtat("hello Ring3", 1); }
COMMAND("ring3_teszt|r3test", "", "Ring 3 teszt: a hello program futtatasa", cmd_ring3_teszt);

static void cmd_ring3_hiba(const char *arg) { (void)arg; futtat("hiba kernel", 1); }
COMMAND("ring3_hiba|r3fault", "", "Hibas program: a kernel nem omlik ossze", cmd_ring3_hiba);

static void cmd_autostart(const char *arg) {
    (void)arg;
    int n = shell_autostart();
    if (n < 0) kprintf("Nincs /etc/autostart a csatolt lemezen.\n");
    else kprintf("autostart: %d sor vegrehajtva\n", n);
}
COMMAND("autostart|rc", "", "A csatolt lemez /etc/autostart fajljanak futtatasa", cmd_autostart);
