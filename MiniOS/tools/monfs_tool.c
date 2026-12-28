/* monfs_tool - MiniOS (MonFS) lemezkep kezelese a fejleszto gepen.
   Ugyanazt a monfs.c / monfsck.c kodot hasznalja, mint a kernel, igy a formatum garantaltan egyezik. */
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tools/hoststub.h"
#include "kernel/monfs.h"
#include "kernel/monfsck.h"

static void usage(void) {
    fprintf(stderr,
        "Hasznalat: monfs_tool [-o <bajt-eltolas>] <kep> <parancs> [argumentumok]\n"
        "  mkfs [MB] [inode-blokkok]        uj kep letrehozasa (alap: 16 MB, 8 inode-blokk) es MonFS formazas\n"
        "  info                             a fajlrendszer adatai\n"
        "  ls [-r] [/utvonal]               konyvtar tartalma (-r: az egesz fa)\n"
        "  put <hostfajl> </cel/utvonal>    fajl masolasa a kepre (a hianyzo konyvtarakat letrehozza, felulir)\n"
        "  get </utvonal> <hostfajl>        fajl kimasolasa a kepbol\n"
        "  cat </utvonal>                   fajl tartalma a kimenetre\n"
        "  mkdir </utvonal>                 konyvtar (a szulokkel egyutt)\n"
        "  rm </utvonal>                    fajl vagy ures konyvtar torlese\n"
        "  fsck [javit|auto]                ellenorzes / javitas (mint a MiniOS 'fsck' parancsa)\n"
        "  -o: a MonFS kezdete a kepen belul (pl. egy particio kezdete bajtban)\n");
    exit(2);
}

static void die(const char *m, const char *a) { fprintf(stderr, "HIBA: %s%s%s\n", m, a ? ": " : "", a ? a : ""); exit(1); }

static int mkdir_p(const char *path) {
    char buf[256];
    if (strlen(path) >= sizeof buf) return -1;
    strcpy(buf, path);
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        monfs_mkdir(buf);                      /* mar letezo konyvtar: rendben */
        *p = '/';
    }
    int fd = monfs_open(buf);
    if (fd >= 0) { monfs_close(fd); return 0; }
    return monfs_mkdir(buf) >= 0 ? 0 : -1;
}

static long file_size(const char *path) {
    int fd = monfs_open(path);
    if (fd < 0) return -1;
    char b[4096]; long n = 0; int r;
    while ((r = monfs_read(fd, b, sizeof b)) > 0) n += r;
    monfs_close(fd);
    return n;
}

static void list(const char *path, int recursive, int depth) {
    int fd = monfs_open(path);
    if (fd < 0) die("nincs ilyen utvonal", path);
    struct monfs_dirent de;
    char names[512][MONFS_NAME_MAX + 1]; unsigned char types[512]; int n = 0;
    while (n < 512 && monfs_readdir(fd, &de) > 0) {
        if (de.name_len == 1 && de.name[0] == '.') continue;
        if (de.name_len == 2 && de.name[0] == '.' && de.name[1] == '.') continue;
        memcpy(names[n], de.name, de.name_len); names[n][de.name_len] = 0; types[n] = de.type; n++;
    }
    monfs_close(fd);
    for (int i = 0; i < n; i++) {
        char full[300];
        snprintf(full, sizeof full, "%s%s%s", path, strcmp(path, "/") ? "/" : "", names[i]);
        if (types[i] == MONFS_TYPE_DIR) {
            printf("%*s%s/\n", depth * 2, "", names[i]);
            if (recursive) list(full, 1, depth + 1);
        } else {
            printf("%*s%-24s %ld bajt\n", depth * 2, "", names[i], file_size(full));
        }
    }
}

int main(int argc, char **argv) {
    unsigned long long off = 0;
    int i = 1;
    if (argc > i + 1 && !strcmp(argv[i], "-o")) { off = strtoull(argv[i + 1], 0, 0); i += 2; }
    if (argc < i + 2) usage();
    const char *img = argv[i], *cmd = argv[i + 1];
    char **a = argv + i + 2;
    int na = argc - i - 2;

    if (!strcmp(cmd, "mkfs")) {
        int mb = na > 0 ? atoi(a[0]) : 16, ib = na > 1 ? atoi(a[1]) : 8;
        if (mb < 1 || mb > 1024 || ib < 1 || ib > 128) die("ervenytelen meret / inode-blokk szam", 0);
        if (hs_open_image(img, off, mb) != 0) die("a kep nem hozhato letre", img);
        if (monfs_format(32, (u32)ib) != 0) die("a formazas sikertelen", 0);
        printf("Kesz: %s (%d MB, MonFS, %d inode-blokk = %d inode)\n", img, mb, ib, ib * 32 - 1);
        hs_close_image();
        return 0;
    }
    int rc = hs_open_image(img, off, 0);
    if (rc != 0) die("a kep nem nyithato meg", img);
    if (monfs_mount() != 0) die("a kep nem tartalmaz (ervenyes) MonFS-t ezen az eltolason", img);

    if (!strcmp(cmd, "info")) {
        const struct monfs_superblock *sb = monfs_x_sb();
        printf("MonFS: %u blokk (%u MB), %u inode, adatteruletek: %u. blokktol, naplo: %u blokk\n",
               sb->total_blocks, sb->total_blocks / 256, sb->inode_count, sb->data_start, sb->journal_blocks);
    } else if (!strcmp(cmd, "ls")) {
        int r = (na > 0 && !strcmp(a[0], "-r")); const char *p = na > r ? a[r] : "/";
        list(p, r, 0);
    } else if (!strcmp(cmd, "put")) {
        if (na != 2 || a[1][0] != '/') usage();
        FILE *f = fopen(a[0], "rb"); if (!f) die("a hostfajl nem olvashato", a[0]);
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        unsigned char *buf = malloc(n ? n : 1);
        if (fread(buf, 1, n, f) != (size_t)n) die("olvasasi hiba", a[0]);
        fclose(f);
        char dir[256]; strncpy(dir, a[1], 255); dir[255] = 0;
        char *sl = strrchr(dir, '/');
        if (sl && sl != dir) { *sl = 0; if (mkdir_p(dir) != 0) die("a cel konyvtar nem hozhato letre", dir); }
        int fd = monfs_open(a[1]);
        if (fd >= 0) { monfs_close(fd); if (monfs_unlink(a[1]) != 0) die("a meglevo fajl nem irhato felul", a[1]); }
        if (monfs_create(a[1], 0) < 0) die("a fajl nem hozhato letre (nincs hely / inode?)", a[1]);
        fd = monfs_open(a[1]);
        long done = 0;
        while (done < n) {
            int w = monfs_write(fd, buf + done, (u32)(n - done > 4096 ? 4096 : n - done));
            if (w <= 0) die("irasi hiba (betelt a lemez?)", a[1]);
            done += w;
        }
        monfs_close(fd); free(buf);
        printf("OK: %s (%ld bajt)\n", a[1], n);
    } else if (!strcmp(cmd, "get") || !strcmp(cmd, "cat")) {
        int cat = !strcmp(cmd, "cat");
        if (na != (cat ? 1 : 2)) usage();
        int fd = monfs_open(a[0]); if (fd < 0) die("nincs ilyen fajl", a[0]);
        FILE *o = cat ? stdout : fopen(a[1], "wb"); if (!o) die("a kimeneti fajl nem irhato", a[1]);
        unsigned char b[4096]; int r;
        while ((r = monfs_read(fd, b, sizeof b)) > 0) fwrite(b, 1, r, o);
        if (!cat) fclose(o);
        monfs_close(fd);
    } else if (!strcmp(cmd, "mkdir")) {
        if (na != 1) usage();
        if (mkdir_p(a[0]) != 0) die("a konyvtar nem hozhato letre", a[0]);
    } else if (!strcmp(cmd, "rm")) {
        if (na != 1) usage();
        if (monfs_unlink(a[0]) != 0) die("nem torolheto (nincs ilyen / nem ures konyvtar)", a[0]);
    } else if (!strcmp(cmd, "fsck")) {
        int mode = FSCK_CHECK;
        if (na > 0 && (!strcmp(a[0], "javit") || !strcmp(a[0], "-i"))) mode = FSCK_ASK;
        else if (na > 0 && (!strcmp(a[0], "auto") || !strcmp(a[0], "-y"))) mode = FSCK_AUTO;
        else if (na > 0) usage();
        rc = monfsck_run(mode, 0);
        hs_close_image();
        return rc == 0 ? 0 : 1;
    } else usage();

    hs_close_image();
    return 0;
}
