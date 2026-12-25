#include "kernel/loader.h"
#include "kernel/abi.h"
#include "kernel/mem.h"
#include "kernel/monfs.h"

static int is_elf_file(const char *path) {
    int fd = monfs_open(path);
    if (fd < 0) return 0;
    u8 m[4];
    int r = monfs_read(fd, m, 4);
    monfs_close(fd);
    return r == 4 && m[0] == 0x7F && m[1] == 'E' && m[2] == 'L' && m[3] == 'F';
}

int loader_resolve(const char *name, char *path, u32 pathsz) {
    if (!name || !*name || pathsz < 8) return -E_INVAL;
    u32 nl = 0;
    int has_slash = 0;
    for (; name[nl]; nl++) if (name[nl] == '/') has_slash = 1;

    if (has_slash) {                                       /* kifejezett utvonal */
        if (nl + 1 > pathsz) return -E_NAMETOOLONG;
        for (u32 i = 0; i <= nl; i++) path[i] = name[i];
        return 0;                                          /* a letezest/ELF-et a betoltes ellenorzi */
    }
    static const char *const dirs[] = { "/bin/", "/app/", "/" };
    for (u32 d = 0; d < 3; d++) {
        u32 n = 0;
        for (const char *p = dirs[d]; *p; p++) { if (n + 1 >= pathsz) return -E_NAMETOOLONG; path[n++] = *p; }
        if (n + nl + 1 > pathsz) return -E_NAMETOOLONG;
        for (u32 i = 0; i <= nl; i++) path[n + i] = name[i];
        if (is_elf_file(path)) return 0;
    }
    return -E_NOENT;
}

int loader_read_file(const char *path, u32 cap, u8 **buf, u32 *size) {
    int fd = monfs_open(path);
    if (fd < 0) return -E_NOENT;
    u8 *b = kmalloc(cap);
    if (!b) { monfs_close(fd); return -E_NOMEM; }
    u32 got = 0;
    for (;;) {
        u32 want = cap - got;
        if (want > 4096) want = 4096;
        if (want == 0) {                                   /* tele a puffer: van-e meg adat? */
            u8 extra;
            int more = monfs_read(fd, &extra, 1);
            monfs_close(fd);
            if (more > 0) { kfree(b); return -E_NOMEM; }   /* a fajl nagyobb a megengedettnel */
            *buf = b; *size = got;
            return 0;
        }
        int r = monfs_read(fd, b + got, want);
        if (r < 0) { monfs_close(fd); kfree(b); return -E_IO; }
        if (r == 0) break;
        got += (u32)r;
    }
    monfs_close(fd);
    *buf = b; *size = got;
    return 0;
}

int script_run(const u8 *text, u32 len, void (*exec)(char *line)) {
    int n = 0;
    u32 i = 0;
    while (i < len) {
        char line[96];
        u32 l = 0;
        while (i < len && text[i] != '\n') { if (l < sizeof(line) - 1) line[l++] = (char)text[i]; i++; }
        i++;                                               /* a sorvege */
        while (l && (line[l - 1] == '\r' || line[l - 1] == ' ' || line[l - 1] == '\t')) l--;
        line[l] = 0;
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (!*s || *s == '#') continue;
        exec(s);
        n++;
    }
    return n;
}
