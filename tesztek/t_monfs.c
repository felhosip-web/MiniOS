#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include "kernel/monfs.h"
#include "drivers/bdev.h"

#define NBLK 2048
static unsigned char disk[NBLK][4096];
u32 bdev_block_count(void) { return NBLK; }
int bdev_read(u32 b, void *buf)        { if (b >= NBLK) return -1; memcpy(buf, disk[b], 4096); return 0; }
int bdev_write(u32 b, const void *buf) { if (b >= NBLK) return -1; memcpy(disk[b], buf, 4096); return 0; }
int bdev_release_block(u32 b) { (void)b; return 0; }
int bdev_init_ramdisk(u32 n) { (void)n; return 0; }
u32 bdev_allocated_blocks(void) { return 0; }

void kprintf(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); }
void bootlog_ok(const char *a, const char *f, ...)   { (void)a; (void)f; }
void bootlog_warn(const char *a, const char *f, ...) { (void)a; (void)f; }
void bootlog_step(const char *a, const char *f, ...) { (void)a; (void)f; }
void bootlog_fail(const char *a, const char *f, ...) { (void)a; (void)f; }

static int fails = 0;
#define EXPECT(c, msg) do { if (!(c)) { printf("HIBA: %s (sor %d)\n", msg, __LINE__); fails++; } } while (0)

int main(void) {
    EXPECT(monfs_format(16, 4) == 0, "format");
    EXPECT(monfs_fsck() == 0, "fsck formatalas utan");

    int ino = monfs_create("/hello.txt", 0);
    EXPECT(ino > 0, "create /hello.txt");
    EXPECT(monfs_create("/hello.txt", 0) < 0, "ketszeri create elbukik");
    EXPECT(monfs_mkdir("/mappa") > 0, "mkdir");
    EXPECT(monfs_create("/mappa/b.txt", 0) > 0, "create alkonyvtarban");

    int fd = monfs_open("/hello.txt");
    EXPECT(fd >= 0, "open");
    const char *msg = "Szia, MonFS!";
    EXPECT(monfs_write(fd, msg, strlen(msg)) == (int)strlen(msg), "write");
    monfs_close(fd);

    fd = monfs_open("/hello.txt");
    char buf[64] = {0};
    EXPECT(monfs_read(fd, buf, sizeof buf) == (int)strlen(msg), "read hossz");
    EXPECT(strcmp(buf, msg) == 0, "read tartalom");
    monfs_close(fd);

    /* nagy fajl: 8 direkt blokk (32 KB) utan indirekt blokkok is kellenek */
    ino = monfs_create("/nagy.bin", 0);
    EXPECT(ino > 0, "create nagy");
    fd = monfs_open("/nagy.bin");
    static unsigned char big[200 * 1024], back[200 * 1024];
    for (unsigned i = 0; i < sizeof big; i++) big[i] = (unsigned char)(i * 7 + (i >> 8));
    int w = monfs_write(fd, big, sizeof big);
    EXPECT(w == (int)sizeof big, "nagy write (indirekt blokkok)");
    monfs_close(fd);
    fd = monfs_open("/nagy.bin");
    int r = monfs_read(fd, back, sizeof back);
    EXPECT(r == (int)sizeof back, "nagy read hossz");
    EXPECT(memcmp(big, back, sizeof big) == 0, "nagy fajl tartalma egyezik");
    monfs_close(fd);
    EXPECT(monfs_fsck() == 0, "fsck irasok utan");

    /* ujracsatolas: perzisztencia */
    monfs_unmount();
    EXPECT(monfs_mount() == 0, "ujracsatolas");
    fd = monfs_open("/hello.txt");
    memset(buf, 0, sizeof buf);
    EXPECT(fd >= 0 && monfs_read(fd, buf, sizeof buf) > 0 && strcmp(buf, msg) == 0, "adat megmaradt ujracsatolas utan");
    monfs_close(fd);

    /* torles */
    EXPECT(monfs_unlink("/hello.txt") == 0, "unlink");
    EXPECT(monfs_open("/hello.txt") < 0, "torolt fajl nem nyithato");
    EXPECT(monfs_unlink("/nagy.bin") == 0, "nagy fajl torlese");
    EXPECT(monfs_fsck() == 0, "fsck torles utan (a blokkok felszabadultak)");

    /* konyvtar listazas */
    fd = monfs_open("/");
    struct monfs_dirent de; int n = 0;
    while (monfs_readdir(fd, &de) > 0) { printf("  dirent: %.*s\n", de.name_len, de.name); n++; }
    monfs_close(fd);
    EXPECT(n >= 3, "gyokerkonyvtar tartalma (., .., mappa)");

    /* sok fajl: inode-ok fogyasztasa/visszaadasa */
    char path[32]; int created = 0;
    for (int i = 0; i < 100; i++) { snprintf(path, sizeof path, "/f%03d", i); if (monfs_create(path, 0) > 0) created++; }
    EXPECT(created == 100, "100 fajl letrehozasa");
    for (int i = 0; i < 100; i++) { snprintf(path, sizeof path, "/f%03d", i); monfs_unlink(path); }
    EXPECT(monfs_fsck() == 0, "fsck 100 fajl torlese utan");

    printf(fails ? "monfs: %d HIBA\n" : "monfs: minden teszt rendben\n", fails);
    return fails != 0;
}
int diskmgr_load_config(void) { return 0; }
