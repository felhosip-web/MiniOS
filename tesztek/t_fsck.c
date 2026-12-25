/* Gazdagepes teszt: a MonFS fsck (teljes konyvtarfa) hibabeinjektalassal es fuzzinggal. */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "kernel/monfs.h"
#include "kernel/monfsck.h"
#include "drivers/bdev.h"

#define NBLK 1024
static unsigned char disk[NBLK][4096], snap[NBLK][4096];
static int wcount = 0, crash_at = -1, read_fail_blk = -1;
u32 bdev_block_count(void) { return NBLK; }
int bdev_read(u32 b, void *buf)        { if (b >= NBLK || (int)b == read_fail_blk) return -1; memcpy(buf, disk[b], 4096); return 0; }
int bdev_write(u32 b, const void *buf) { if (b >= NBLK) return -1; if (crash_at >= 0 && wcount >= crash_at) return -1; wcount++; if ((int)b == read_fail_blk) read_fail_blk = -1; memcpy(disk[b], buf, 4096); return 0; }
int bdev_release_block(u32 b) { (void)b; return 0; }
int bdev_init_ramdisk(u32 n) { (void)n; return 0; }
u32 bdev_allocated_blocks(void) { return 0; }
void bootlog_ok(const char *a, const char *f, ...)   { (void)a; (void)f; }
void bootlog_warn(const char *a, const char *f, ...) { (void)a; (void)f; }
void bootlog_step(const char *a, const char *f, ...) { (void)a; (void)f; }
void bootlog_fail(const char *a, const char *f, ...) { (void)a; (void)f; }
int diskmgr_load_config(void) { return 0; }
void *kmalloc(u32 n) { return malloc(n); }
int kfree(void *p) { free(p); return 0; }

static int verbose = 0;
void kprintf(const char *f, ...) { if (!verbose) return; va_list a; va_start(a, f); vprintf(f, a); va_end(a); }
static const char *keys = ""; static int kpos = 0;
char keyboard_getchar(void) { return keys[kpos] ? keys[kpos++] : 'q'; }

static int fails = 0, checks = 0;
#define EXPECT(c, ...) do { checks++; if (!(c)) { printf("HIBA (sor %d): ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* ---------- nyers lemez-segedek (fuggetlen az fsck-tol) ---------- */
static const struct monfs_superblock *SB(void) { return (const struct monfs_superblock *)disk[0]; }
static struct monfs_inode *rawino(u32 ino) {
    return &((struct monfs_inode *)disk[SB()->inode_start + ino / MONFS_INODES_PER_BLK])[ino % MONFS_INODES_PER_BLK];
}
static u32 rawblk(struct monfs_inode *in, u32 lbn) {
    if (lbn < MONFS_DIRECT) return in->direct[lbn];
    u32 rel = lbn - MONFS_DIRECT;
    if (!in->double_indirect) return 0;
    u32 v = ((u32 *)disk[in->double_indirect])[rel / 1024];
    return v ? ((u32 *)disk[v])[rel % 1024] : 0;
}
static struct monfs_dirent *rawent(u32 dir, const char *name, u32 *blk_out) {
    struct monfs_inode *in = rawino(dir);
    for (u32 l = 0; l < in->size / 4096; l++) {
        u32 b = rawblk(in, l); if (!b) continue;
        struct monfs_dirent *e = (struct monfs_dirent *)disk[b];
        for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++)
            if (e[i].inode && e[i].name_len == strlen(name) && !memcmp(e[i].name, name, e[i].name_len)) { if (blk_out) *blk_out = b; return &e[i]; }
    }
    return 0;
}
static u32 rawlookup(const char *path) {
    u32 cur = SB()->root_inode; char buf[128]; strncpy(buf, path, 127); buf[127] = 0;
    for (char *t = strtok(buf, "/"); t; t = strtok(0, "/")) {
        struct monfs_dirent *e = rawent(cur, t, 0); if (!e) return 0; cur = e->inode;
    }
    return cur;
}
static void bit_set(u32 b, int v) { unsigned char *bm = disk[SB()->bitmap_start]; if (v) bm[b >> 3] |= 1 << (b & 7); else bm[b >> 3] &= ~(1 << (b & 7)); }
static int  bit_get(u32 b) { return (disk[SB()->bitmap_start][b >> 3] >> (b & 7)) & 1; }

/* ---------- szigoru, fuggetlen konzisztencia-ellenorzo ---------- */
static char why[200];
static unsigned char seen_blk[NBLK], seen_ino[4096];
static int strict_dir(u32 dir, u32 parent, int depth) {
    if (depth > 32) { strcpy(why, "tul melyen / hurok"); return -1; }
    struct monfs_inode *in = rawino(dir);
    if (in->mode != MONFS_TYPE_DIR) { sprintf(why, "inode %u nem konyvtar", dir); return -1; }
    int dots = 0, dds = 0; char names[1000][29]; int nn = 0;
    for (u32 l = 0; l < in->size / 4096; l++) {
        u32 b = rawblk(in, l); if (!b) continue;
        struct monfs_dirent *e = (struct monfs_dirent *)disk[b];
        for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++) {
            if (!e[i].inode) continue;
            if (e[i].name_len < 1 || e[i].name_len > 28) { sprintf(why, "dir %u: hibas nev hossz", dir); return -1; }
            char nm[29]; memcpy(nm, e[i].name, e[i].name_len); nm[e[i].name_len] = 0;
            if (strchr(nm, '/')) { sprintf(why, "dir %u: '/' a nevben", dir); return -1; }
            if (!strcmp(nm, ".")) { dots++; if (e[i].inode != dir) { sprintf(why, "dir %u: '.' hibas", dir); return -1; } continue; }
            if (!strcmp(nm, "..")) { dds++; if (e[i].inode != parent) { sprintf(why, "dir %u: '..' hibas (%u != %u)", dir, e[i].inode, parent); return -1; } continue; }
            for (int k = 0; k < nn; k++) if (!strcmp(names[k], nm)) { sprintf(why, "dir %u: ketszer '%s'", dir, nm); return -1; }
            if (nn < 1000) strcpy(names[nn++], nm);
            u32 t = e[i].inode;
            if (t >= SB()->inode_count || rawino(t)->mode == MONFS_TYPE_FREE) { sprintf(why, "dir %u: '%s' szabad inode-ra mutat", dir, nm); return -1; }
            if (e[i].type != rawino(t)->mode) { sprintf(why, "dir %u: '%s' tipus", dir, nm); return -1; }
            if (seen_ino[t]) { sprintf(why, "inode %u tobbszor elerheto ('%s')", t, nm); return -1; }
            seen_ino[t] = 1;
            if (rawino(t)->mode == MONFS_TYPE_DIR && strict_dir(t, dir, depth + 1) != 0) return -1;
        }
    }
    if (dots != 1 || dds != 1) { sprintf(why, "dir %u: '.'=%d '..'=%d", dir, dots, dds); return -1; }
    return 0;
}
#define MARK(blk) do { u32 _b = (blk); if (_b < SB()->data_start || _b >= SB()->total_blocks) { sprintf(why, "inode %u: blokk %u tartomanyon kivul", ino, _b); return -1; } \
    if (seen_blk[_b]) { sprintf(why, "inode %u: blokk %u KETTOS", ino, _b); return -1; } seen_blk[_b] = 1; cnt++; } while (0)
static int strict(void) {
    const struct monfs_superblock *sb = SB();
    memset(seen_blk, 0, sizeof seen_blk); memset(seen_ino, 0, sizeof seen_ino);
    seen_ino[sb->root_inode] = 1;
    if (strict_dir(sb->root_inode, sb->root_inode, 0) != 0) return -1;
    for (u32 ino = 1; ino < sb->inode_count; ino++) {
        struct monfs_inode *in = rawino(ino);
        if (in->mode == MONFS_TYPE_FREE) continue;
        if (!seen_ino[ino]) { sprintf(why, "inode %u arva (nem erheto el)", ino); return -1; }
        if (in->links != 1 || in->indirect) { sprintf(why, "inode %u: links/indirect", ino); return -1; }
        u32 cnt = 0;
        for (int i = 0; i < MONFS_DIRECT; i++) if (in->direct[i]) MARK(in->direct[i]);
        if (in->double_indirect) {
            MARK(in->double_indirect);
            u32 *l1 = (u32 *)disk[in->double_indirect];
            for (u32 p = 0; p < 1024; p++) if (l1[p]) { MARK(l1[p]); u32 *l2 = (u32 *)disk[l1[p]]; for (u32 q = 0; q < 1024; q++) if (l2[q]) MARK(l2[q]); }
        }
        if (cnt != in->blocks) { sprintf(why, "inode %u: blocks %u != %u", ino, in->blocks, cnt); return -1; }
    }
    for (u32 b = 0; b < sb->total_blocks; b++) {
        int should = (b < sb->data_start) || seen_blk[b];
        if (bit_get(b) != should) { sprintf(why, "blokk %u bitterkep: %d, kellene %d", b, bit_get(b), should); return -1; }
    }
    return 0;
}

/* ---------- egeszseges, tobbszintes fa ---------- */
static void fill(unsigned char *p, u32 n, unsigned seed) { for (u32 i = 0; i < n; i++) p[i] = (unsigned char)(seed * 31 + i * 7 + (i >> 8)); }
static void mkfile(const char *path, u32 n, unsigned seed) {
    static unsigned char buf[80000]; fill(buf, n, seed);
    if (monfs_create(path, 0) < 0) { printf("create %s sikertelen\n", path); exit(9); }
    int fd = monfs_open(path); if (monfs_write(fd, buf, n) != (int)n) { printf("write %s sikertelen\n", path); exit(9); } monfs_close(fd);
}
static int verify_file(const char *path, u32 n, unsigned seed) {
    static unsigned char buf[80000], exp[80000]; fill(exp, n, seed);
    int fd = monfs_open(path); if (fd < 0) return 0;
    int r = monfs_read(fd, buf, sizeof buf); monfs_close(fd);
    return r == (int)n && !memcmp(buf, exp, n);
}
static void build_tree(void) {
    memset(disk, 0, sizeof disk);
    monfs_format(32, 8);
    monfs_mkdir("/a"); monfs_mkdir("/a/b"); monfs_mkdir("/a/b/c"); monfs_mkdir("/a/b/c/d"); monfs_mkdir("/many"); monfs_mkdir("/x");
    mkfile("/keep.txt", 3000, 1);
    mkfile("/a/f1", 5000, 2);
    mkfile("/a/b/f2", 100, 3);
    mkfile("/a/b/c/f3", 9000, 4);
    mkfile("/a/b/c/d/deep.bin", 70000, 5);         /* ~18 blokk: dupla indirekt tartomany is */
    mkfile("/x/y", 4096, 6);
    char p[40];
    for (int i = 0; i < 130; i++) { sprintf(p, "/many/f%03d", i); monfs_create(p, 0); }   /* tobb konyvtar-blokk */
}
static void check_data_intact(const char *ctx, int skip_flags) {
    (void)skip_flags;
    EXPECT(verify_file("/keep.txt", 3000, 1), "%s: /keep.txt tartalma serult", ctx);
}

/* ---------- egy hibaeset futtatasa ---------- */
static void run_case(const char *nev, void (*corrupt)(void), int expect_kind, int expect_clean, void (*after)(void)) {
    memcpy(disk, snap, sizeof disk);
    monfs_mount();
    corrupt();
    struct fsck_result r1, r2, r3;
    int rc = monfsck_run(FSCK_CHECK, &r1);
    EXPECT(r1.found > 0 && rc == 1, "[%s] az ellenorzes nem talalt hibat", nev);
    if (expect_kind >= 0) EXPECT(r1.kinds[expect_kind] > 0, "[%s] a vart hibatipus (%d) nincs a talaltak kozott", nev, expect_kind);
    rc = monfsck_run(FSCK_AUTO, &r2);
    if (expect_clean) {
        EXPECT(rc == 0 && r2.remaining == 0, "[%s] a javitas utan maradt hiba (%u)", nev, r2.remaining);
        EXPECT(strict() == 0, "[%s] a fuggetlen ellenorzo hibat talal: %s", nev, why);
        rc = monfsck_run(FSCK_CHECK, &r3);
        EXPECT(rc == 0 && r3.found == 0, "[%s] a javitas utan az fsck meg talal hibat (%u)", nev, r3.found);
        if (strcmp(nev, "gyoker nem konyvtar")) check_data_intact(nev, 0);
        if (after) after();
    } else {
        EXPECT(r2.unfixable > 0, "[%s] nem javithato hibat vartam", nev);
    }
}

/* ---------- hibaesetek ---------- */
static void c_bm_leak(void)   { for (u32 b = SB()->data_start; b < NBLK; b++) if (!bit_get(b)) { bit_set(b, 1); break; } }
static void c_bm_missing(void){ bit_set(rawino(rawlookup("/a/b/c/f3"))->direct[0], 0); }
static void c_bm_meta(void)   { bit_set(SB()->data_start - 1, 0); bit_set(SB()->inode_start, 0); }
static void c_blocks(void)    { rawino(rawlookup("/a/f1"))->blocks = 77; }
static void c_links(void)     { rawino(rawlookup("/a/b/f2"))->links = 5; }
static void c_dirsize0(void)  { rawino(rawlookup("/a/b"))->size = 0; }
static void c_dirsize_odd(void){ rawino(rawlookup("/a/b/c"))->size = 4097; }
static void c_filesize(void)  { rawino(rawlookup("/x/y"))->size = 1u << 20; }
static void c_dangling(void)  { u32 f = rawlookup("/a/f1"); (void)f; struct monfs_dirent *e = rawent(rawlookup("/a"), "f1", 0); memset(rawino(e->inode), 0, sizeof(struct monfs_inode)); }
static void c_oor_inode(void) { rawent(rawlookup("/a/b"), "f2", 0)->inode = 9999; }
static void c_type(void)      { rawent(rawlookup("/a/b/c"), "f3", 0)->type = MONFS_TYPE_DIR; }
static void c_name_empty(void){ rawent(rawlookup("/a/b/c/d"), "deep.bin", 0)->name_len = 0; }
static void c_name_slash(void){ struct monfs_dirent *e = rawent(rawlookup("/a"), "f1", 0); e->name[0] = 'a'; e->name[1] = '/'; e->name[2] = 'b'; e->name_len = 3; }
static void c_name_long(void) { rawent(rawlookup("/x"), "y", 0)->name_len = 40; }
static void c_dupname(void) {
    u32 blk; struct monfs_dirent *e = rawent(rawlookup("/x"), "y", &blk);        /* ugyanaz a nev ketszer ugyanabban a konyvtarban */
    struct monfs_dirent *base = (struct monfs_dirent *)disk[blk];
    for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++) if (!base[i].inode) { base[i] = *e; return; }
}
static void c_dot_wrong(void) { rawent(rawlookup("/a/b"), ".", 0)->inode = 1; }
static void c_dd_wrong(void)  { rawent(rawlookup("/a/b/c"), "..", 0)->inode = rawlookup("/x"); }
static void c_dot_missing(void){ memset(rawent(rawlookup("/a/b/c/d"), ".", 0), 0, sizeof(struct monfs_dirent)); }
static void c_dd_missing(void){ memset(rawent(rawlookup("/a/b/c/d"), "..", 0), 0, sizeof(struct monfs_dirent)); }
static void c_orph_file(void) { memset(rawent(rawlookup("/a/b/c"), "f3", 0), 0, sizeof(struct monfs_dirent)); }
static void c_orph_dir(void)  { memset(rawent(1, "a", 0), 0, sizeof(struct monfs_dirent)); }          /* /a teljes reszfaja arva */
static void c_orph_cycle(void){
    u32 a = rawlookup("/a"); u32 d = rawlookup("/a/b/c/d");
    memset(rawent(1, "a", 0), 0, sizeof(struct monfs_dirent));                                          /* /a leszakad... */
    struct monfs_dirent *dd = (struct monfs_dirent *)disk[rawino(d)->direct[0]];
    for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++) if (!dd[i].inode) { dd[i].inode = a; dd[i].type = MONFS_TYPE_DIR; dd[i].name_len = 4; memcpy(dd[i].name, "loop", 4); break; }   /* ...es korbe er */
}
static void c_hardlink(void) { struct monfs_dirent *src = rawent(rawlookup("/a"), "f1", 0); u32 x = rawlookup("/x"); struct monfs_dirent *dd = (struct monfs_dirent *)disk[rawino(x)->direct[0]];
    for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++) if (!dd[i].inode) { dd[i] = *src; dd[i].name_len = 2; memcpy(dd[i].name, "hl", 2); break; } }
static void c_dirloop(void)  { u32 c = rawlookup("/a/b/c"); struct monfs_dirent *dd = (struct monfs_dirent *)disk[rawino(c)->direct[0]];
    for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++) if (!dd[i].inode) { dd[i].inode = rawlookup("/a"); dd[i].type = MONFS_TYPE_DIR; dd[i].name_len = 2; memcpy(dd[i].name, "up", 2); break; } }
static void c_xlink(void)    { rawino(rawlookup("/a/b/f2"))->direct[0] = rawino(rawlookup("/a/f1"))->direct[0]; }
static void c_ptr_oor(void)  { rawino(rawlookup("/a/f1"))->direct[1] = 999999; }
static void c_ptr_meta(void) { rawino(rawlookup("/a/b/c/f3"))->direct[1] = 3; }
static void c_badmode(void)  { rawino(rawlookup("/x/y"))->mode = 7; }
static void c_root_file(void){ rawino(1)->mode = MONFS_TYPE_FILE; }
static void c_indirect(void) { rawino(rawlookup("/keep.txt"))->indirect = 12345; }
static void c_dind_ptr(void) { u32 *l1 = (u32 *)disk[rawino(rawlookup("/a/b/c/d/deep.bin"))->double_indirect]; l1[3] = 888888; }
static void c_dind_xlink(void){ rawino(rawlookup("/a/b/c/d/deep.bin"))->double_indirect = rawino(rawlookup("/keep.txt"))->direct[0]; }
static void c_sb_csum(void)  { disk[0][2000] ^= 0x55; }
static void c_sb_geom(void)  { ((struct monfs_superblock *)disk[0])->total_blocks -= 1; ((struct monfs_superblock *)disk[0])->checksum = 0; }

/* ---- naplo-hibaesetek: nyers fejlec az elso naplo-blokkba ---- */
static void put_jhdr(u32 off, u32 magic, u32 seq, u16 type, u16 size, u32 target) {
    struct monfs_jheader h = { magic, seq, type, size, target };
    unsigned char *base = disk[SB()->journal_start];
    memcpy(base + off, &h, sizeof h);                       /* az elso 4 KB-on belul */
}
static u32 want_seq(void) { return SB()->sequence + 1; }
static void j_corrupt_target0(void)  { put_jhdr(0, MONFS_JRNL_MAGIC, want_seq(), J_BLOCK, 4096, 0); }
static void j_corrupt_target_in_j(void) { put_jhdr(0, MONFS_JRNL_MAGIC, want_seq(), J_BLOCK, 4096, SB()->journal_start + 3); }
static void j_corrupt_target_far(void)  { put_jhdr(0, MONFS_JRNL_MAGIC, want_seq(), J_BLOCK, 4096, SB()->total_blocks + 5); }
static void j_corrupt_type(void)     { put_jhdr(0, MONFS_JRNL_MAGIC, want_seq(), 99, 4096, SB()->data_start); }
static void j_corrupt_size(void)     { put_jhdr(0, MONFS_JRNL_MAGIC, want_seq(), J_BLOCK, 100, SB()->data_start); }
static void j_seq_ahead(void)        { put_jhdr(0, MONFS_JRNL_MAGIC, want_seq() + 3, J_BLOCK, 4096, SB()->data_start); }
static void j_io_error(void)         { read_fail_blk = (int)SB()->journal_start + 5; }
static void j_incomplete(void)       { put_jhdr(0, MONFS_JRNL_MAGIC, want_seq(), J_BLOCK, 4096, SB()->data_start + 1); }   /* nincs COMMIT */
static void j_old(void)              { put_jhdr(0, MONFS_JRNL_MAGIC, want_seq() - 1, J_BLOCK, 4096, SB()->data_start); }

static void after_orph_file(void) { EXPECT(rawlookup("/lost+found") != 0, "lost+found letrejott"); }
static void after_orph_dir(void) {
    u32 lf = rawlookup("/lost+found"); EXPECT(lf != 0, "lost+found");
    u32 a = rawlookup("/a"); (void)a;
    char p[64]; sprintf(p, "/lost+found/#%u", 0u); (void)p;
    int found_deep = 0;
    for (u32 i = 2; i < SB()->inode_count; i++) if (rawino(i)->mode == MONFS_TYPE_DIR) {
        char path[64]; sprintf(path, "/lost+found/#%u/b/c/d/deep.bin", i);
        if (rawlookup(path)) found_deep = 1;
    }
    EXPECT(found_deep, "az arva konyvtarfa (a/b/c/d/deep.bin) megvan a /lost+found alatt");
}
static void after_xlink(void) { EXPECT(verify_file("/a/f1", 5000, 2), "a kozos blokk eredeti tulajdonosa sertetlen"); }
static void after_root(void)  { EXPECT(rawlookup("/lost+found") != 0, "uj gyoker + lost+found"); }

int main(void) {
    /* 1. egeszseges fa: nincs hamis riasztas */
    build_tree();
    memcpy(snap, disk, sizeof disk);
    struct fsck_result r;
    int rc = monfsck_run(FSCK_CHECK, &r);
    EXPECT(rc == 0 && r.found == 0, "egeszseges fa: %u hamis hiba", r.found);
    EXPECT(r.dirs == 7 && r.files == 136, "szamlalok: %u konyvtar, %u fajl", r.dirs, r.files);
    EXPECT(strict() == 0, "az egeszseges fa nem konzisztens a fuggetlen ellenorzo szerint: %s", why);
    printf("egeszseges fa (%u konyvtar, %u fajl, %u blokk, 5 szintu utvonal): %s\n", r.dirs, r.files, r.blocks_used, r.found ? "HAMIS RIASZTAS" : "tiszta");

    /* 2. hibaesetek */
    run_case("bitterkep: szivargas",     c_bm_leak,    FK_BITMAP, 1, 0);
    run_case("bitterkep: hianyzo jeloles",c_bm_missing, FK_BITMAP, 1, 0);
    run_case("bitterkep: metaadat",      c_bm_meta,    FK_BITMAP, 1, 0);
    run_case("blokkszamlalo",            c_blocks,     FK_BLOCKS_COUNT, 1, 0);
    run_case("hivatkozasszam",           c_links,      FK_LINKS, 1, 0);
    run_case("konyvtarmeret = 0",        c_dirsize0,   FK_DIR_SIZE, 1, 0);
    run_case("konyvtarmeret nem igazitott", c_dirsize_odd, FK_DIR_SIZE, 1, 0);
    run_case("fajlmeret > lefedett",     c_filesize,   FK_FILE_SIZE, 1, 0);
    run_case("logo bejegyzes (szabad inode)", c_dangling, FK_DIRENT_DANGLING, 1, 0);
    run_case("inode tartomanyon kivul",  c_oor_inode,  FK_DIRENT_DANGLING, 1, 0);
    run_case("bejegyzes tipus",          c_type,       FK_DIRENT_TYPE, 1, 0);
    run_case("ures nev",                 c_name_empty, FK_DIRENT_NAME, 1, 0);
    run_case("'/' a nevben",             c_name_slash, FK_DIRENT_NAME, 1, 0);
    run_case("tul hosszu nev",           c_name_long,  FK_DIRENT_NAME, 1, 0);
    run_case("ketszer szereplo nev",     c_dupname,    FK_DIRENT_DUPNAME, 1, 0);
    run_case("'.' hibas",                c_dot_wrong,  FK_DOT_BAD, 1, 0);
    run_case("'..' hibas",               c_dd_wrong,   FK_DOTDOT_BAD, 1, 0);
    run_case("'.' hianyzik",             c_dot_missing,FK_DOT_BAD, 1, 0);
    run_case("'..' hianyzik",            c_dd_missing, FK_DOTDOT_BAD, 1, 0);
    run_case("arva fajl",                c_orph_file,  FK_ORPHAN, 1, after_orph_file);
    run_case("arva konyvtarfa",          c_orph_dir,   FK_ORPHAN, 1, after_orph_dir);
    run_case("arva konyvtar-kor",        c_orph_cycle, FK_ORPHAN, 1, 0);
    run_case("hardlink",                 c_hardlink,   FK_DIRENT_DUPREF, 1, 0);
    run_case("konyvtar-hurok",           c_dirloop,    FK_DIRENT_DUPREF, 1, 0);
    run_case("kozos blokk (cross-link)", c_xlink,      FK_XLINK, 1, after_xlink);
    run_case("mutato tartomanyon kivul", c_ptr_oor,    FK_PTR_RANGE, 1, 0);
    run_case("mutato metaadat teruletre",c_ptr_meta,   FK_PTR_RANGE, 1, 0);
    run_case("ervenytelen inode tipus",  c_badmode,    FK_INODE_MODE, 1, 0);
    run_case("gyoker nem konyvtar",      c_root_file,  FK_ROOT_BAD, 1, after_root);
    run_case("inode.indirect mezo",      c_indirect,   FK_INODE_FIELD, 1, 0);
    run_case("dupla-indirekt hibas mutato", c_dind_ptr, FK_PTR_RANGE, 1, 0);
    run_case("dupla-indirekt kozos blokk",  c_dind_xlink, FK_XLINK, 1, 0);
    run_case("superblock ellenorzoosszeg",c_sb_csum,   FK_SB_CSUM, 1, 0);
    run_case("superblock geometria",     c_sb_geom,    FK_SB_GEOM, 0, 0);

    /* 3. interaktiv mod: kihagyas, majd javitas */
    memcpy(disk, snap, sizeof disk); monfs_mount(); c_dangling();
    keys = "0"; kpos = 0;                                            /* kihagy */
    rc = monfsck_run(FSCK_ASK, &r);
    EXPECT(rc == 1 && r.skipped == 1 && r.fixed == 0, "interaktiv: a kihagyott hiba nem javulhat (kihagyva=%u javitva=%u)", r.skipped, r.fixed);
    keys = "1111"; kpos = 0;                                         /* javit */
    rc = monfsck_run(FSCK_ASK, &r);
    EXPECT(rc == 0 && r.fixed >= 1, "interaktiv: javitas");
    EXPECT(strict() == 0, "interaktiv javitas utan: %s", why);
    memcpy(disk, snap, sizeof disk); monfs_mount(); c_xlink();
    keys = "2111"; kpos = 0;                                         /* a 2. lehetoseg: mutato nullazasa */
    rc = monfsck_run(FSCK_ASK, &r);
    EXPECT(rc == 0 && strict() == 0, "cross-link: 2. lehetoseg (nullazas): %s", why);

    /* 4. fuzz: veletlen metaadat-serulesek, az fsck-nak mindig konvergalnia kell */
    unsigned char is_meta[NBLK]; memset(is_meta, 0, sizeof is_meta);
    {   memcpy(disk, snap, sizeof disk);
        for (u32 b = SB()->inode_start; b < SB()->data_start; b++) is_meta[b] = 1;           /* inode tabla + bitterkep */
        for (u32 i = 1; i < SB()->inode_count; i++) { struct monfs_inode *in = rawino(i); if (in->mode == MONFS_TYPE_FREE) continue;
            if (in->mode == MONFS_TYPE_DIR) for (u32 l = 0; l < in->size / 4096; l++) if (rawblk(in, l)) is_meta[rawblk(in, l)] = 1;
            if (in->double_indirect) { is_meta[in->double_indirect] = 1; for (u32 p = 0; p < 1024; p++) { u32 v = ((u32 *)disk[in->double_indirect])[p]; if (v) is_meta[v] = 1; } } }
    }
    u32 metablks[NBLK], nmeta = 0; for (u32 b = 0; b < NBLK; b++) if (is_meta[b]) metablks[nmeta++] = b;
    srand(getenv("FSEED") ? atoi(getenv("FSEED")) : 4242);
    int fuzz_fail = 0, fuzz_n = getenv("FN") ? atoi(getenv("FN")) : 3000, not_clean_rounds = 0;
    for (int it = 0; it < fuzz_n; it++) {
        memcpy(disk, snap, sizeof disk); monfs_mount();
        int nm = 1 + rand() % 6;
        for (int k = 0; k < nm; k++) {
            u32 b = metablks[rand() % nmeta];
            int mode = rand() % 3;
            if (mode == 0) disk[b][rand() % 4096] = (unsigned char)rand();
            else if (mode == 1) *(u32 *)&disk[b][(rand() % 1024) * 4] = (u32)rand() * 2654435761u;
            else { u32 off = (rand() % 1024) * 4; *(u32 *)&disk[b][off] = rand() % 3 ? (u32)(rand() % 1100) : 0; }
        }
        struct fsck_result fr;
        monfsck_run(FSCK_AUTO, &fr);
        struct fsck_result chk;
        int rc2 = monfsck_run(FSCK_CHECK, &chk);
        if (rc2 != 0 || chk.found != 0 || strict() != 0) {
            if (fuzz_fail < 4) printf("fuzz #%d: nem konvergalt (maradt: %u, fuggetlen ellenorzo: %s)\n", it, chk.found, strict() ? why : "ok");
            fuzz_fail++;
        }
        if (fr.rounds > 4) not_clean_rounds++;
    }
    EXPECT(fuzz_fail == 0, "fuzz: %d/%d futas nem konvergalt", fuzz_fail, fuzz_n);
    printf("fuzz: %d veletlen serules-keszlet, %d nem konvergalt (4-nel tobb kort igenylo: %d)\n", fuzz_n, fuzz_fail, not_clean_rounds);

    /* 6. a NAPLO ellenorzese */
    run_case("naplo: celblokk = 0",            j_corrupt_target0,   FK_JRNL_CORRUPT, 1, 0);
    run_case("naplo: celblokk a naploban",     j_corrupt_target_in_j, FK_JRNL_CORRUPT, 1, 0);
    run_case("naplo: celblokk a lemezen kivul",j_corrupt_target_far, FK_JRNL_CORRUPT, 1, 0);
    run_case("naplo: ismeretlen rekordtipus",  j_corrupt_type,      FK_JRNL_CORRUPT, 1, 0);
    run_case("naplo: rossz rekordmeret",       j_corrupt_size,      FK_JRNL_CORRUPT, 1, 0);
    run_case("naplo: sorszam elore szalad",    j_seq_ahead,         FK_JRNL_SEQ, 1, 0);
    run_case("naplo: olvashatatlan blokk",     j_io_error,          FK_JRNL_IO, 1, 0);
    read_fail_blk = -1;
    {   /* nem commitolt maradvany es regi tranzakcio: nem hiba */
        void (*ok_cases[])(void) = { j_incomplete, j_old };
        const char *nm[] = { "megszakadt (nem commitolt) tranzakcio", "regi, vegrehajtott tranzakcio" };
        for (int k = 0; k < 2; k++) {
            memcpy(disk, snap, sizeof disk); monfs_mount(); ok_cases[k]();
            struct fsck_result jr; int rc2 = monfsck_run(FSCK_CHECK | FSCK_JOURNAL_ONLY, &jr);
            EXPECT(rc2 == 0 && jr.found == 0, "[naplo: %s] ez nem hiba, de %u hibat jelzett", nm[k], jr.found);
            rc2 = monfsck_run(FSCK_CHECK, &jr);
            EXPECT(rc2 == 0 && jr.found == 0, "[naplo: %s] a teljes ellenorzes sem talalhat hibat", nm[k]);
        }
    }
    {   /* csak-naplo mod nem nezi a fat / bitterkepet */
        memcpy(disk, snap, sizeof disk); monfs_mount(); c_bm_leak();
        struct fsck_result jr;
        int rc2 = monfsck_run(FSCK_CHECK | FSCK_JOURNAL_ONLY, &jr);
        EXPECT(rc2 == 0 && jr.found == 0, "csak-naplo mod: a bitterkep-hibat nem latja (%u)", jr.found);
        rc2 = monfsck_run(FSCK_CHECK, &jr);
        EXPECT(rc2 == 1 && jr.kinds[FK_BITMAP] == 1, "a teljes ellenorzes lat a bitterkep-hibat");
    }
    {   /* commitolt, de be nem fejezett tranzakcio: aramkimaradas a checkpoint elott */
        int found_pending = 0, pend_ok = 0, tried = 0;
        for (int k = 0; k < 40 && !pend_ok; k++) {
            memcpy(disk, snap, sizeof disk); monfs_mount();
            wcount = 0; crash_at = k; 
            monfs_create("/fuggoben.txt", 0);                    /* itt "kiesik az aram" */
            crash_at = -1;                                        /* az eszkoz visszajott, de NINCS ujracsatolas */
            struct fsck_result pr; int rc2 = monfsck_run(FSCK_CHECK | FSCK_JOURNAL_ONLY, &pr);
            tried++;
            if (pr.kinds[FK_JRNL_PENDING] == 0) continue;         /* ezen a ponton meg nem volt commit */
            found_pending++;
            EXPECT(rc2 == 1, "[naplo: fuggoben] a visszajatszasra varo tranzakcio hibakent jelzett");
            rc2 = monfsck_run(FSCK_AUTO | FSCK_JOURNAL_ONLY, &pr);
            EXPECT(rc2 == 0, "[naplo: fuggoben] a visszajatszas utan maradt hiba");
            EXPECT(rawlookup("/fuggoben.txt") != 0, "[naplo: fuggoben] a commitolt tranzakcio (a fajl) a visszajatszas utan megvan");
            struct fsck_result fr2; rc2 = monfsck_run(FSCK_CHECK, &fr2);
            EXPECT(rc2 == 0 && fr2.found == 0 && strict() == 0, "[naplo: fuggoben] a visszajatszas utan a fa konzisztens: %s", strict() ? why : "ok");
            pend_ok = 1;
        }
        EXPECT(found_pending > 0, "legalabb egy aramkimaradasi pont commitolt-fuggoben allapotot adott (%d probalkozas)", tried);
    }
    {   /* eles naplo-proba */
        memcpy(disk, snap, sizeof disk); monfs_mount();
        u32 s0 = SB()->sequence;
        int rc2 = monfsck_journal_selftest();
        EXPECT(rc2 == 0, "naplo-proba egeszseges lemezen: %d", rc2);
        EXPECT(SB()->sequence == s0 + 1, "a proba utan a lemezen a sorszam eggyel tobb (%u -> %u)", s0, SB()->sequence);
        struct fsck_result fr3; EXPECT(monfsck_run(FSCK_CHECK, &fr3) == 0 && fr3.found == 0 && strict() == 0, "a naplo-proba utan a lemez konzisztens");
        /* hibas eszkoz: az iras nem sikerul -> a proba hibat jelez, nem omlik ossze */
        wcount = 0; crash_at = 0;
        rc2 = monfsck_journal_selftest();
        crash_at = -1;
        EXPECT(rc2 != 0, "naplo-proba hibas (iras-kepetelen) eszkozon: hibat kell jelezni");
        int fdopen = monfs_open("/keep.txt");
        EXPECT(monfsck_journal_selftest() == -1, "naplo-proba nyitott fajl mellett elutasitja a futast");
        monfs_close(fdopen);
    }
    {   /* celzott naplo-fuzz: veletlen fejlecek az elso rekordhelyeken; mindig konvergalnia kell */
        srand(777); int jf = 0, jn = 2500;
        for (int it = 0; it < jn; it++) {
            memcpy(disk, snap, sizeof disk); monfs_mount();
            u32 w = want_seq(); u32 seqs[] = { w - 1, w, w, w, w + 1, (u32)rand() };
            u16 types[] = { J_BLOCK, J_BLOCK, J_BLOCK, J_COMMIT, 0, (u16)rand() };
            u32 targets[] = { SB()->data_start, SB()->data_start + 7, 0, SB()->total_blocks, SB()->journal_start, (u32)rand() % 1500 };
            int nrec = 1 + rand() % 3;
            for (int r = 0; r < nrec; r++) {
                u32 off = (u32)r * (16 + 4096);
                put_jhdr(off % 4000, MONFS_JRNL_MAGIC, seqs[rand() % 6], types[rand() % 6], rand() % 4 ? 4096 : (u16)rand(), targets[rand() % 6]);
                if (off + 16 > 4096) break;                       /* az elso blokkon kivuli fejlecek kihagyva */
                if (rand() % 2) disk[SB()->journal_start][off % 4000 + 16] ^= 0x5a;
            }
            struct fsck_result fr; monfsck_run(FSCK_AUTO, &fr);
            struct fsck_result ck; int rc2 = monfsck_run(FSCK_CHECK, &ck);
            if (rc2 != 0 || ck.found != 0 || strict() != 0) { if (jf < 4) printf("naplo-fuzz #%d: nem konvergalt (%u, %s)\n", it, ck.found, strict() ? why : "ok"); jf++; }
        }
        EXPECT(jf == 0, "naplo-fuzz: %d/%d nem konvergalt", jf, jn);
        printf("naplo-fuzz: %d veletlen naplo-allapot, %d nem konvergalt\n", jn, jf);
    }

    /* 5. aramkimaradas a JAVITAS kozben: minden irasnal, majd ujrainditas (naplo-visszajatszas) es ujabb fsck */
    {
        void (*cs[])(void) = { c_orph_dir, c_xlink, c_dangling, c_bm_leak, c_dirloop, c_dd_wrong, c_ptr_oor, c_orph_cycle };
        const char *cn[] = { "arva konyvtarfa", "cross-link", "logo bejegyzes", "bitterkep", "konyvtar-hurok", "'..' hibas", "mutato", "arva kor" };
        int total_runs = 0, bad = 0;
        for (unsigned ci = 0; ci < sizeof cs / sizeof cs[0]; ci++) {
            memcpy(disk, snap, sizeof disk); monfs_mount(); cs[ci]();
            static unsigned char broken[NBLK][4096]; memcpy(broken, disk, sizeof disk);
            crash_at = -1; wcount = 0; struct fsck_result q; monfsck_run(FSCK_AUTO, &q);
            int N = wcount;
            for (int k = 0; k <= N; k++) {
                memcpy(disk, broken, sizeof disk); monfs_mount();
                crash_at = k; wcount = 0;
                monfsck_run(FSCK_AUTO, &q);                       /* itt "kiesik az aram" */
                crash_at = -1;
                monfs_mount();                                     /* ujrainditas: naplo-visszajatszas */
                struct fsck_result q2; monfsck_run(FSCK_AUTO, &q2);
                struct fsck_result q3; int rc3 = monfsck_run(FSCK_CHECK, &q3);
                total_runs++;
                if (rc3 != 0 || q3.found != 0 || strict() != 0) {
                    if (bad < 4) printf("javitas-osszeomlas [%s] k=%d/%d: maradt %u, ellenorzo: %s\n", cn[ci], k, N, q3.found, strict() ? why : "ok");
                    bad++;
                }
            }
        }
        EXPECT(bad == 0, "javitas kozbeni aramkimaradas: %d/%d futas nem allt helyre", bad, total_runs);
        printf("aramkimaradas a javitas kozben: %d futas, %d nem allt helyre\n", total_runs, bad);
    }

    printf(fails ? "\nfsck: %d HIBA (%d ellenorzes)\n" : "\nfsck: minden teszt rendben (%d ellenorzes)\n", fails ? fails : checks, checks);
    return fails != 0;
}
