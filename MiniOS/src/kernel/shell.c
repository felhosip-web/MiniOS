#include "kernel/shell.h"
#include "kernel/kit.h"
#include "kernel/config.h"
#include "kernel/version.h"
#include "kernel/loader.h"
#include "kernel/mem.h"
#include "drivers/screen.h"
#include "drivers/keyboard.h"
#include "lib/kprintf.h"

static void readline(char *buf, int max) {
    int len = 0;
    for (;;) {
        char c = keyboard_getchar();
        if (c == '\n') { scr_putc('\n'); buf[len] = 0; return; }
        if (c == '\b') {
            if (len > 0) { len--; scr_putc('\b'); }
        } else if (c >= ' ' && len < max - 1) {
            buf[len++] = c;
            scr_putc(c);
        }
    }
}

static void execute(char *line) {
    char *arg = line;
    while (*arg && *arg != ' ') arg++;
    if (*arg) { *arg++ = 0; while (*arg == ' ') arg++; }
    if (!line[0]) return;

    const struct command *c = kit_find_command(line);
    if (!c) { kprintf("Ismeretlen parancs: %s  ('sugo' a listahoz)\n", line); return; }
    c->fn(arg);
}

/* Indulaskor a csatolt lemez /etc/autostart fajljanak soronkenti vegrehajtasa:
   egy sor egy shell parancs (pl. "hatter /app/szolgaltatas", "futtat /app/teszt 5").
   Ures sorok es a '#' kezdetu sorok kimaradnak. */
static void autostart_line(char *line) {
    kprintf("[autostart] %s\n", line);
    execute(line);
}

int shell_autostart(void) {
    u8 *buf; u32 size;
    if (loader_read_file("/etc/autostart", 4096, &buf, &size) != 0) return -1;   /* nincs: rendben */
    int n = script_run(buf, size, autostart_line);
    kfree(buf);
    return n;
}

void shell_run(void) {
    char line[80];
    scr_set_cursor_shape(VGA_CURSOR_UNDERLINE);
    kprintf("\n%s v%s - %s\n", OS_NAME, kernel_version, OS_MOTTO);
    kprintf("Gepelj 'sugo'-t a parancsok listajahoz.\n");
    shell_autostart();
    for (;;) {
        kprintf("%s", OS_PROMPT);
        readline(line, sizeof line);
        execute(line);
    }
}
