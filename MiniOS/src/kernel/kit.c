#include "kernel/kit.h"
#include "kernel/bootlog.h"
#include "lib/kprintf.h"

extern const struct module  modules_start[],  modules_end[];
extern const struct command commands_start[], commands_end[];
extern const struct taskdef tasks_start[],    tasks_end[];

void kit_init_modules(void) {
    bootlog_step("kit", "modulok betoltese (%u db)", (u32)(modules_end - modules_start));
    for (const struct module *m = modules_start; m < modules_end; m++) {
        m->init();
        bootlog_ok("mod", "%-13s %s", m->nev, m->leiras);
    }
    bootlog_ok("kit", "%u modul, %u parancs, %u feladat kesz",
               (u32)(modules_end - modules_start),
               (u32)(commands_end - commands_start),
               (u32)(tasks_end - tasks_start));
}

const struct module *kit_modules(u32 *count) {
    *count = modules_end - modules_start;
    return modules_start;
}

const struct command *kit_commands(u32 *count) {
    *count = commands_end - commands_start;
    return commands_start;
}

const struct taskdef *kit_tasks(u32 *count) {
    *count = tasks_end - tasks_start;
    return tasks_start;
}

static int name_match(const char *pattern, const char *name) {
    for (;;) {
        const char *n = name;
        while (*pattern && *pattern != '|' && *n && *pattern == *n) { pattern++; n++; }
        if ((*pattern == 0 || *pattern == '|') && *n == 0) return 1;
        while (*pattern && *pattern != '|') pattern++;
        if (!*pattern) return 0;
        pattern++;
    }
}

const struct command *kit_find_command(const char *nev) {
    for (const struct command *c = commands_start; c < commands_end; c++)
        if (name_match(c->nev, nev)) return c;
    return 0;
}

const struct taskdef *kit_find_task(const char *nev) {
    for (const struct taskdef *d = tasks_start; d < tasks_end; d++)
        if (name_match(d->nev, nev)) return d;
    return 0;
}
