#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include "kernel/monfs.h"
#include "drivers/bdev.h"

#define NBLK 1024
static unsigned char disk[NBLK][4096], snap[NBLK][4096], snap2[NBLK][4096];
static int wcount = 0, crash_at = -1, crashed = 0;
u32 bdev_block_count(void) { return NBLK; }
int bdev_read(u32 b, void *buf) { if (b >= NBLK) return -1; memcpy(buf, disk[b], 4096); return 0; }
int bdev_write(u32 b, const void *buf) {
    if (b >= NBLK) return -1;
    if (crash_at >= 0 && wcount >= crash_at) { crashed = 1; return -1; }   /* az aram kiesett */
    wcount++; memcpy(disk[b], buf, 4096); return 0;
}
int bdev_release_block(u32 b) { (void)b; return 0; }
int bdev_init_ramdisk(u32 n) { (void)n; return 0; }
u32 bdev_allocated_blocks(void) { return 0; }
void kprintf(const char *f, ...) { (void)f; }
void bootlog_ok(const char *a, const char *f, ...)   { (void)a; (void)f; }
void bootlog_warn(const char *a, const char *f, ...) { (void)a; (void)f; }
void bootlog_step(const char *a, const char *f, ...) { (void)a; (void)f; }
void bootlog_fail(const char *a, const char *f, ...) { (void)a; (void)f; }
int diskmgr_load_config(void) { return 0; }

/* ---------- fuggetlen konzisztencia-ellenorzo a nyers lemezen ---------- */
static char why[200];
static int bit(const unsigned *bm, u32 b) { return (bm[b / 32] >> (b % 32)) & 1; }
static int check_fs(void) {
    struct monfs_superblock *sb = (struct monfs_superblock *)disk[0];
    if (sb->magic != MONFS_MAGIC) { strcpy(why, "magic"); return -1; }
    static unsigned char used[NBLK];
    memset(used, 0, sizeof used);
    for (u32 b = 0; b < sb->data_start; b++) used[b] = 1;
    static unsigned char ref[4096];
    memset(ref, 0, sizeof ref);
    unsigned bm[NBLK / 32 + 1];
    for (u32 i = 0; i < (u32)(NBLK / 32); i++) bm[i] = ((unsigned *)disk[sb->bitmap_start])[i];

    #define MARK(blk, ino) do { u32 _b = (blk); \
        if (_b < sb->data_start || _b >= sb->total_blocks) { sprintf(why, "inode %u: blokk %u tartomanyon kivul", ino, _b); return -1; } \
        if (used[_b]) { sprintf(why, "inode %u: blokk %u KETTOS FOGLALAS", ino, _b); return -1; } \
        used[_b] = 1; cnt++; } while (0)

    for (u32 ino = 1; ino < sb->inode_count; ino++) {
        struct monfs_inode *tab = (struct monfs_inode *)disk[sb->inode_start + ino / MONFS_INODES_PER_BLK];
        struct monfs_inode in = tab[ino % MONFS_INODES_PER_BLK];
        if (in.mode == MONFS_TYPE_FREE) continue;
        u32 cnt = 0;
        for (int i = 0; i < MONFS_DIRECT; i++) if (in.direct[i]) MARK(in.direct[i], ino);
        if (in.double_indirect) {
            MARK(in.double_indirect, ino);
            u32 *l1 = (u32 *)disk[in.double_indirect];
            for (u32 p = 0; p < 1024; p++) if (l1[p]) {
                MARK(l1[p], ino);
                u32 *l2 = (u32 *)disk[l1[p]];
                for (u32 q = 0; q < 1024; q++) if (l2[q]) MARK(l2[q], ino);
            }
        }
        if (cnt != in.blocks) { sprintf(why, "inode %u: blocks=%u, de tenylegesen %u blokk", ino, in.blocks, cnt); return -1; }
        if (in.mode == MONFS_TYPE_DIR) {
            for (int i = 0; i < MONFS_DIRECT; i++) if (in.direct[i]) {
                struct monfs_dirent *e = (struct monfs_dirent *)disk[in.direct[i]];
                for (u32 k = 0; k < MONFS_DIRENTS_PER_BLK; k++) if (e[k].inode) {
                    if (e[k].inode >= sb->inode_count) { sprintf(why, "dirent: inode %u tartomanyon kivul", e[k].inode); return -1; }
                    struct monfs_inode *t2 = (struct monfs_inode *)disk[sb->inode_start + e[k].inode / MONFS_INODES_PER_BLK];
                    if (t2[e[k].inode % MONFS_INODES_PER_BLK].mode == MONFS_TYPE_FREE) {
                        sprintf(why, "dirent \"%.*s\" -> szabad inode %u (LOGO MUTATO)", e[k].name_len, e[k].name, e[k].inode); return -1; }
                    if (!(e[k].name_len == 1 && e[k].name[0] == '.') && !(e[k].name_len == 2 && e[k].name[0] == '.' && e[k].name[1] == '.'))
                        ref[e[k].inode]++;
                }
            }
        }
    }
    for (u32 ino = 2; ino < sb->inode_count; ino++) {
        struct monfs_inode *tab = (struct monfs_inode *)disk[sb->inode_start + ino / MONFS_INODES_PER_BLK];
        if (tab[ino % MONFS_INODES_PER_BLK].mode != MONFS_TYPE_FREE && ref[ino] != 1) {
            sprintf(why, "inode %u: %u hivatkozas (arva vagy tobbszoros)", ino, ref[ino]); return -1; }
    }
    for (u32 b = sb->data_start; b < sb->total_blocks; b++) {
        if (bit(bm, b) && !used[b]) { sprintf(why, "blokk %u SZIVARGAS (foglalt, de senki sem hasznalja)", b); return -1; }
        if (!bit(bm, b) && used[b]) { sprintf(why, "blokk %u hasznalt, de a bitmap szerint szabad", b); return -1; }
    }
    return 0;
}

static int fails = 0, runs = 0;
static void reboot(void) { crash_at = -1; crashed = 0; if (monfs_mount() != 0) { printf("  mount sikertelen!\n"); fails++; } }
static void write_file(const char *path, const unsigned char *d, u32 n) {
    int fd = monfs_open(path); if (fd < 0) { monfs_create(path, 0); fd = monfs_open(path); }
    monfs_write(fd, d, n); monfs_close(fd);
}

typedef void (*op_t)(void);
typedef int  (*verify_t)(void);
static unsigned char pat[60000];

/* ---- muveletek ---- */
static void op_write3(void)  { int fd = monfs_open("/f"); monfs_write(fd, pat, 10000); monfs_close(fd); }
static void setup_f(void)    { monfs_create("/f", 0); }
static int  verify_write3(void) {                     /* a fajl a pattern egy elo-resze (blokkonkent atomi) */
    int fd = monfs_open("/f"); if (fd < 0) { strcpy(why, "/f eltunt"); return -1; }
    static unsigned char back[60000]; int n = monfs_read(fd, back, sizeof back); monfs_close(fd);
    if (n != 0 && n != 4096 && n != 8192 && n != 10000) { sprintf(why, "meret=%d (nem blokkhatar)", n); return -1; }
    if (n > 0 && memcmp(back, pat, n)) { strcpy(why, "tartalom serult"); return -1; }
    return 0;
}
static void op_create(void)  { monfs_create("/uj.txt", 0); }
static int  verify_create(void) { int fd = monfs_open("/uj.txt"); if (fd >= 0) monfs_close(fd); return 0; }  /* letezik vagy nem: mindkettő rendben */
static void op_mkdir(void)   { monfs_mkdir("/mappa"); }
static void setup_big(void)  { monfs_create("/g", 0); int fd = monfs_open("/g"); monfs_write(fd, pat, 8 * 4096); monfs_close(fd); }
static void op_dbl(void)     { int fd = monfs_open("/g"); monfs_write(fd, pat, 8 * 4096); /* a pos mar a vegen: duplan indirekt tartomany */
                               monfs_close(fd); fd = monfs_open("/g"); /* pos=0 */ 
                               static unsigned char skip[8*4096]; monfs_read(fd, skip, sizeof skip);
                               monfs_write(fd, pat + 8*4096, 3 * 4096); monfs_close(fd); }
static void setup_unl(void)  { monfs_create("/h", 0); int fd = monfs_open("/h"); monfs_write(fd, pat, 40000); monfs_close(fd); }
static void op_unlink(void)  { monfs_unlink("/h"); }
static int  verify_unlink(void) {                     /* vagy teljes egeszeben megvan, vagy teljesen eltunt */
    int fd = monfs_open("/h"); if (fd < 0) return 0;
    static unsigned char back[60000]; int n = monfs_read(fd, back, sizeof back); monfs_close(fd);
    if (n != 40000 || memcmp(back, pat, 40000)) { strcpy(why, "torles felbehagyva: a fajl fele maradt"); return -1; }
    return 0;
}
static int verify_none(void) { return 0; }

static void sweep(const char *nev, void (*setup)(void), op_t op, verify_t verify) {
    /* tiszta lemez + elokeszites */
    crash_at = -1; wcount = 0; memset(disk, 0, sizeof disk);
    monfs_format(32, 4); if (setup) setup();
    memcpy(snap, disk, sizeof disk);
    /* hany irast vegez a muvelet? */
    reboot(); wcount = 0; op(); int N = wcount;
    if (check_fs() != 0) { printf("[%s] HIBA a hibamentes futasnal is: %s\n", nev, why); fails++; return; }
    int bad = 0;
    for (int k = 0; k <= N; k++) {
        memcpy(disk, snap, sizeof disk);
        reboot();
        wcount = 0; crash_at = k; crashed = 0;
        op();
        reboot();                                    /* ujrainditas: mount + naplo-visszajatszas */
        runs++;
        if (check_fs() != 0 || verify() != 0) {
            if (bad < 3) printf("[%s] k=%d/%d: %s\n", nev, k, N, why); bad++; fails++;
        }
        /* az aram a visszajatszas (mount) kozben is kiesik: minden iras utan */
        memcpy(disk, snap, sizeof disk); reboot();
        wcount = 0; crash_at = k; op();              /* elso osszeomlas */
        memcpy(snap2, disk, sizeof disk);
        crash_at = -1; crashed = 0; wcount = 0; monfs_mount();
        int M = wcount;                              /* ennyi irast vegez a visszajatszas */
        for (int j = 0; j < M; j++) {
            memcpy(disk, snap2, sizeof disk);
            crashed = 0; wcount = 0; crash_at = j;
            monfs_mount();                           /* a j. irasnal kiesik az aram a visszajatszasban */
            reboot();                                /* ujra felall: teljes visszajatszas */
            runs++;
            if (check_fs() != 0 || verify() != 0) {
                if (bad < 3) printf("[%s] k=%d, visszajatszas j=%d/%d: %s\n", nev, k, j, M, why);
                bad++; fails++;
            }
        }
    }
    printf("[%s] %d osszeomlasi pont (0..%d irasnal), %d hiba\n", nev, N + 1, N, bad);
}

int main(void) {
    for (unsigned i = 0; i < sizeof pat; i++) pat[i] = (unsigned char)(i * 31 + (i >> 7) + 1);
    sweep("write 3 blokk",         setup_f,   op_write3, verify_write3);
    sweep("create fajl",           NULL,      op_create, verify_create);
    sweep("mkdir",                 NULL,      op_mkdir,  verify_none);
    sweep("write dupla-indirekt",  setup_big, op_dbl,    verify_none);
    sweep("unlink 40 KB fajl",     setup_unl, op_unlink, verify_unlink);
    printf(fails ? "\nOSSZESEN %d HIBA %d futasbol\n" : "\nminden osszeomlasi pont konzisztens (%d futas)\n", fails ? fails : runs, runs);
    return fails != 0;
}
