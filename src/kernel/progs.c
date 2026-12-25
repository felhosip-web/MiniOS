#include "kernel/progs.h"
#include "kernel/kit.h"
#include "kernel/monfs.h"
#include "kernel/bootlog.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

const struct builtin_prog *progs_find(const char *name) {
    for (unsigned i = 0; i < builtin_prog_count; i++)
        if (streq(builtin_progs[i].name, name)) return &builtin_progs[i];
    return 0;
}

/* A beagyazott programokat a /bin konyvtarba telepiti (a MonFS-nek mar csatolva kell lennie). */
static void progs_install(void) {
    monfs_mkdir("/bin");                                  /* mar letezhet */
    unsigned ok = 0;
    for (unsigned i = 0; i < builtin_prog_count; i++) {
        const struct builtin_prog *b = &builtin_progs[i];
        char path[32];
        u32 n = 0;
        const char *pre = "/bin/";
        while (*pre) path[n++] = *pre++;
        for (const char *c = b->name; *c && n < sizeof(path) - 1; c++) path[n++] = *c;
        path[n] = 0;

        monfs_unlink(path);                               /* frissites: a regi valtozat torlese */
        if (monfs_create(path, 0) < 0) continue;
        int fd = monfs_open(path);
        if (fd < 0) continue;
        u32 size = (u32)(b->end - b->start);
        int w = monfs_write(fd, b->start, size);
        monfs_close(fd);
        if (w == (int)size) ok++;
    }
    bootlog_ok("programok", "%u/%u alkalmazas telepitve a /bin konyvtarba", ok, builtin_prog_count);
}
MODULE(5, "programok", "beagyazott alkalmazasok telepitese (/bin)", progs_install);
