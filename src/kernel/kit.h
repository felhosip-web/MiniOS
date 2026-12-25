#ifndef KIT_H
#define KIT_H
#include "kernel/types.h"

struct module  { const char *nev; const char *leiras; void (*init)(void); };
struct command { const char *nev; const char *args; const char *leiras;
                 void (*fn)(const char *arg); };
struct taskdef { const char *nev; const char *leiras; void (*fn)(void *arg); };

#define MODULE(SZINT, NEV, LEIRAS, INIT) \
    static const struct module __mod_##INIT \
    __attribute__((used, aligned(4), section(".modules." #SZINT))) = { NEV, LEIRAS, INIT }

#define COMMAND(NEV, ARGS, LEIRAS, FN) \
    static const struct command __cmd_##FN \
    __attribute__((used, aligned(4), section(".commands"))) = { NEV, ARGS, LEIRAS, FN }

#define TASK(NEV, LEIRAS, FN) \
    static const struct taskdef __task_##FN \
    __attribute__((used, aligned(4), section(".tasks"))) = { NEV, LEIRAS, FN }

void kit_init_modules(void);
const struct module  *kit_modules(u32 *count);
const struct command *kit_commands(u32 *count);
const struct command *kit_find_command(const char *nev);
const struct taskdef *kit_tasks(u32 *count);
const struct taskdef *kit_find_task(const char *nev);
#endif
