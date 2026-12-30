#include "kernel/monfsck.h"
#include "kernel/monfs.h"
#include "kernel/mem.h"
#include "kernel/irq.h"
#include "drivers/keyboard.h"
#include "lib/kprintf.h"

extern void *memset(void *d, int c, u32 n);
extern void *memcpy(void *d, const void *s, u32 n);
extern int memcmp(const void *a, const void *b, u32 n);

#define FSCK_MAX_INODES  4096
#define FSCK_MAX_BLOCKS  262144u          /* 1 GB */
#define FSCK_MAX_PROBS   192
#define FSCK_MAX_ROUNDS  24
#define FSCK_DIR_NAMES   512              /* egy konyvtarban ennyi nevet hasonlit ossze duplikaciora */
#define FSCK_MAX_DIRBLKS 2048             /* egy konyvtarbol legfeljebb ennyi blokkot jar be */
#define FSCK_MAX_ORPH    64
#define PTR_WHOLE_BLOCK  0xFFFF           /* a PTR_RANGE hiba a mutatoblokk osszes ervenytelen mutatojara vonatkozik */
#ifndef FSCK_PAGE_LINES
#define FSCK_PAGE_LINES  20
#endif

#define NAMEBUF (MONFS_NAME_MAX + 1)
#define DBL_SPAN (MONFS_PTRS_PER_BLK * MONFS_PTRS_PER_BLK)
#define DIRENTS ((u32)MONFS_DIRENTS_PER_BLK)

enum { SLOT_NONE = 0, SLOT_DIRECT, SLOT_DIND, SLOT_PTR };

struct fsck_prob {
    u8  kind, slot;
    u16 idx;                 /* bejegyzes / mutato indexe */
    u32 ino, dir, blk, val, val2;
    char name[NAMEBUF];
};

static struct {
    const struct monfs_superblock *sb;
    u32 ni, nb, data_start, root;
    u8  *refcnt, *imode, *ivis, *anyref, *bitmap, *itab, *dblk, *tmp;
    u32 *iblocks, *icov, *iparent, *iorph, *stack, *p1, *p2;
    char (*iname)[NAMEBUF];
    char (*dn)[NAMEBUF];
    u32 cache_blk, sp;
    struct fsck_prob probs[FSCK_MAX_PROBS];
    u32 np, found, ign, ndirs, nfiles, nused;
    u32 orph[FSCK_MAX_ORPH], norph;
    u32 ignored[128], nign;
    char path[200];
    u32 lines;
    int paging, jonly;
    const char *jstate;
    u32 jrecs;
} C;

/* ---------- megjelenites ---------- */
static const struct {
    const char *title;
    u8 nopt;
    const char *opt[2];
} KI[FK_COUNT] = {
    [FK_SB_CSUM]        = { "a superblock ellenorzoosszege hibas", 1,
                            { "ellenorzoosszeg ujraszamolasa a csatolt (memoriabeli) superblockbol", 0 } },
    [FK_SB_GEOM]        = { "a superblock geometriaja serult (nem javithato automatikusan)", 0, { 0, 0 } },
    [FK_ROOT_BAD]       = { "a gyokerkonyvtar inode-ja nem konyvtar", 1,
                            { "uj, ures gyokerkonyvtar (a meglevo tartalom a /lost+found-ba kerul)", 0 } },
    [FK_INODE_MODE]     = { "ervenytelen inode tipus", 1, { "inode felszabaditasa", 0 } },
    [FK_INODE_FIELD]    = { "az inode hasznalaton kivuli mezoje nem nulla", 1, { "mezo nullazasa", 0 } },
    [FK_PTR_RANGE]      = { "blokkmutato a lemezen kivulre / metaadat teruletre mutat", 1,
                            { "mutato nullazasa (a fajl ott csonkul)", 0 } },
    [FK_XLINK]          = { "ket helyrol hivatkozott blokk (kozos blokk)", 2,
                            { "masolat keszitese a masodik tulajdonosnak (mindket fajl megmarad)",
                              "a masodik tulajdonos mutatojanak nullazasa (az o adata elvesz)" } },
    [FK_BLOCKS_COUNT]   = { "az inode blokkszamlaloja hibas", 1, { "szamlalo javitasa a megszamolt ertekre", 0 } },
    [FK_LINKS]          = { "az inode hivatkozasszama hibas", 1, { "hivatkozasszam = 1", 0 } },
    [FK_DIR_SIZE]       = { "a konyvtar merete hibas", 1, { "meret javitasa a blokkok alapjan", 0 } },
    [FK_FILE_SIZE]      = { "a fajl merete nagyobb, mint a lefedett blokkok", 1,
                            { "meret csokkentese a lefedett meretre (csonkolas)", 0 } },
    [FK_DOT_BAD]        = { "a '.' bejegyzes hianyzik vagy hibas", 1, { "'.' bejegyzes helyreallitasa", 0 } },
    [FK_DOTDOT_BAD]     = { "a '..' bejegyzes hianyzik vagy hibas", 1,
                            { "'..' beallitasa a tenyleges szulokonyvtarra", 0 } },
    [FK_DIRENT_DANGLING]= { "bejegyzes szabad / ervenytelen inode-ra mutat", 1, { "bejegyzes torlese", 0 } },
    [FK_DIRENT_TYPE]    = { "a bejegyzes tipusa nem egyezik az inode tipusaval", 1,
                            { "tipus javitasa az inode alapjan", 0 } },
    [FK_DIRENT_NAME]    = { "ervenytelen bejegyzes-nev", 2,
                            { "atnevezes 'hibas_<inode>'-ra (az adat megmarad)", "bejegyzes torlese" } },
    [FK_DIRENT_DUPNAME] = { "ketszer szereplo nev ugyanabban a konyvtarban", 2,
                            { "a masodik atnevezese ('nev~szam')", "a masodik bejegyzes torlese" } },
    [FK_DIRENT_DUPREF]  = { "ismetelt hivatkozas (hardlink, hurok, ketszeres '.' / '..')", 1,
                            { "a felesleges bejegyzes torlese", 0 } },
    [FK_ORPHAN]         = { "arva inode: a gyokerbol nem erheto el", 2,
                            { "csatolas a /lost+found konyvtarba (az adat megmarad)",
                              "inode torlese (az adat elvesz)" } },
    [FK_JRNL_SIZE]      = { "a naplo tul kicsi egy teljes tranzakcio tarolasahoz (legalabb 13 blokk kell)", 0, { 0, 0 } },
    [FK_JRNL_IO]        = { "olvashatatlan naplo-blokk", 1, { "naplo-blokkok ujrairasa nullakkal (a naplo uritese)", 0 } },
    [FK_JRNL_PENDING]   = { "commitolt, de be nem fejezett naplo-tranzakcio (nem lett visszajatszva)", 1,
                            { "naplo visszajatszasa (a tranzakcio befejezese)", 0 } },
    [FK_JRNL_CORRUPT]   = { "serult naplo-rekord a fuggoben levo tranzakcioban", 1,
                            { "naplo uritese (a fuggoben levo tranzakcio elvesz; a tobbit az fsck javitja)", 0 } },
    [FK_JRNL_SEQ]       = { "a naplo sorszama nagyobb, mint a superblock altal vart", 1,
                            { "naplo uritese (a regi rekordok elvesznek)", 0 } },
    [FK_BITMAP]         = { "a foglaltsagi bitterkep nem egyezik a tenyleges hasznalattal", 1,
                            { "bitterkep helyreallitasa a tenyleges hasznalat szerint", 0 } },
};

static void pg(void) {                                    /* lapozas: egy "sor" kiirasa utan hivando */
    if (!C.paging) return;
    if (++C.lines >= FSCK_PAGE_LINES) {
        kprintf("-- tovabb: barmely billentyu --\n");
        keyboard_getchar();
        C.lines = 0;
    }
}

static void put(char **d, const char *s) { while (*s) *(*d)++ = *s++; }
static void putn(char **d, u32 v) {
    char t[12]; int i = 0;
    do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (i) *(*d)++ = t[--i];
}

static const char *path_of(u32 ino) {
    u32 chain[16]; int n = 0, orphan = 0, deep = 0;
    u32 x = ino;
    while (x != C.root) {
        if (n >= 16) { deep = 1; break; }
        chain[n++] = x;
        u32 par = (x < C.ni) ? C.iparent[x] : 0;
        if (par == 0) { orphan = 1; break; }
        x = par;
    }
    char *d = C.path;
    if (deep) put(&d, "/...");
    if (orphan) {
        put(&d, "[arva #"); putn(&d, chain[n - 1]); put(&d, "]");
        for (int i = n - 2; i >= 0; i--) { put(&d, "/"); put(&d, C.iname[chain[i]]); }
    } else if (n == 0) {
        put(&d, "/");
    } else {
        for (int i = n - 1; i >= 0; i--) { put(&d, "/"); put(&d, C.iname[chain[i]]); }
    }
    *d = 0;
    return C.path;
}

/* ---------- problema-lista ---------- */
static u32 prob_key(const struct fsck_prob *p) {
    u32 k = (u32)p->kind * 2654435761u;
    k ^= p->ino * 40503u + p->dir * 2246822519u + p->blk * 3266489917u + (u32)p->idx * 668265263u + p->val * 374761393u;
    return k ? k : 1;
}

static void prob(u8 kind, u8 slot, u16 idx, u32 ino, u32 dir, u32 blk, u32 val, u32 val2, const char *name) {
    struct fsck_prob p;
    memset(&p, 0, sizeof(p));
    p.kind = kind; p.slot = slot; p.idx = idx; p.ino = ino; p.dir = dir; p.blk = blk; p.val = val; p.val2 = val2;
    if (name) { u32 i = 0; for (; name[i] && i < MONFS_NAME_MAX; i++) p.name[i] = name[i]; p.name[i] = 0; }
    u32 key = prob_key(&p);
    for (u32 i = 0; i < C.nign; i++) if (C.ignored[i] == key) { C.ign++; return; }
    C.found++;
    if (C.np < FSCK_MAX_PROBS) C.probs[C.np++] = p;
}

static void ignore_prob(const struct fsck_prob *p) {
    if (C.nign < 128) C.ignored[C.nign++] = prob_key(p);
}

/* ---------- lemez-hozzaferes ---------- */
static int valid_data(u32 b) { return b >= C.data_start && b < C.nb; }

static int rd_inode(u32 ino, struct monfs_inode *out) {
    u32 blk = C.sb->inode_start + ino / MONFS_INODES_PER_BLK;
    if (blk != C.cache_blk) {
        if (monfs_x_read(blk, C.itab) != 0) return -1;
        C.cache_blk = blk;
    }
    memcpy(out, C.itab + (ino % MONFS_INODES_PER_BLK) * sizeof(struct monfs_inode), sizeof(*out));
    return 0;
}

static u32 map_lbn(const struct monfs_inode *in, u32 lbn) {
    if (lbn < MONFS_DIRECT) { u32 v = in->direct[lbn]; return valid_data(v) ? v : 0; }
    u32 rel = lbn - MONFS_DIRECT;
    if (rel >= DBL_SPAN || !valid_data(in->double_indirect)) return 0;
    if (monfs_x_read(in->double_indirect, C.p1) != 0) return 0;
    u32 v = C.p1[rel / MONFS_PTRS_PER_BLK];
    if (!valid_data(v)) return 0;
    if (monfs_x_read(v, C.p2) != 0) return 0;
    u32 w = C.p2[rel % MONFS_PTRS_PER_BLK];
    return valid_data(w) ? w : 0;
}

static int sname_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* ---------- 1. fazis: inode-ok, blokkmutatok ---------- */
/* 0: ervenytelen mutato, 1: ervenyes, egyedi, 2: ervenyes, de mar hivatkozott (kozos blokk) */
static int ref_block(u32 ino, u8 slot, u32 cont, u32 idx, u32 v, u32 *cnt, u32 *bad_in_blk) {
    if (!valid_data(v)) {
        if (slot == SLOT_PTR && bad_in_blk) (*bad_in_blk)++;           /* mutatoblokkonkent egy hiba */
        else prob(FK_PTR_RANGE, slot, (u16)idx, ino, 0, cont, v, 0, 0);
        return 0;
    }
    if (C.refcnt[v] < 255) C.refcnt[v]++;
    (*cnt)++;
    if (C.refcnt[v] > 1) { prob(FK_XLINK, slot, (u16)idx, ino, 0, cont, v, 0, 0); return 2; }
    return 1;
}

static int pass_inodes(void) {
    for (u32 ino = 1; ino < C.ni; ino++) {
        struct monfs_inode in;
        if (rd_inode(ino, &in) != 0) return -1;
        if (in.mode == MONFS_TYPE_FREE) continue;
        if (in.mode != MONFS_TYPE_FILE && in.mode != MONFS_TYPE_DIR) {
            prob(FK_INODE_MODE, 0, 0, ino, 0, 0, in.mode, 0, 0);
            C.imode[ino] = 255;
            continue;
        }
        C.imode[ino] = (u8)in.mode;
        if (in.mode == MONFS_TYPE_DIR) C.ndirs++; else C.nfiles++;
        if (in.indirect) prob(FK_INODE_FIELD, 0, 0, ino, 0, 0, in.indirect, 0, 0);
        if (in.links != 1) prob(FK_LINKS, 0, 0, ino, 0, 0, in.links, 0, 0);

        u32 cnt = 0, cov = 0;
        for (u32 k = 0; k < MONFS_DIRECT; k++) {
            if (!in.direct[k]) continue;
            if (ref_block(ino, SLOT_DIRECT, 0, k, in.direct[k], &cnt, 0)) cov = k + 1;
        }
        if (in.double_indirect) {
            int r = ref_block(ino, SLOT_DIND, 0, 0, in.double_indirect, &cnt, 0);
            if (r == 1 && monfs_x_read(in.double_indirect, C.p1) == 0) {      /* kozos mutatoblokkba nem lepunk be */
                u32 bad1 = 0;
                for (u32 i1 = 0; i1 < MONFS_PTRS_PER_BLK; i1++) {
                    u32 v = C.p1[i1];
                    if (!v) continue;
                    if (ref_block(ino, SLOT_PTR, in.double_indirect, i1, v, &cnt, &bad1) != 1) continue;
                    if (monfs_x_read(v, C.p2) != 0) continue;
                    u32 bad2 = 0;
                    for (u32 i2 = 0; i2 < MONFS_PTRS_PER_BLK; i2++) {
                        u32 w = C.p2[i2];
                        if (!w) continue;
                        if (ref_block(ino, SLOT_PTR, v, i2, w, &cnt, &bad2)) {
                            u32 lbn = MONFS_DIRECT + i1 * (u32)MONFS_PTRS_PER_BLK + i2;
                            if (lbn + 1 > cov) cov = lbn + 1;
                        }
                    }
                    if (bad2) prob(FK_PTR_RANGE, SLOT_PTR, PTR_WHOLE_BLOCK, ino, 0, v, bad2, 0, 0);
                }
                if (bad1) prob(FK_PTR_RANGE, SLOT_PTR, PTR_WHOLE_BLOCK, ino, 0, in.double_indirect, bad1, 0, 0);
            }
        }
        C.iblocks[ino] = cnt;
        C.icov[ino] = cov;
        if (in.blocks != cnt) prob(FK_BLOCKS_COUNT, 0, 0, ino, 0, 0, cnt, in.blocks, 0);

        u32 size_blocks = (in.size >> 12) + ((in.size & 4095u) ? 1u : 0u);
        if (in.mode == MONFS_TYPE_DIR) {
            u32 want = cov ? cov : 1;
            if (in.size == 0 || (in.size & 4095u) || size_blocks < cov) {
                u32 v = size_blocks > want ? size_blocks : want;
                prob(FK_DIR_SIZE, 0, 0, ino, 0, 0, v * 4096u, in.size, 0);
            }
        } else if (size_blocks > cov) {
            prob(FK_FILE_SIZE, 0, 0, ino, 0, 0, cov * 4096u, in.size, 0);
        }
    }
    return 0;
}

/* ---------- 2. fazis: konyvtarak bejarasa ---------- */
static int name_ok(const struct monfs_dirent *e) {
    if (e->name_len < 1 || e->name_len > MONFS_NAME_MAX) return 0;
    for (u32 j = 0; j < e->name_len; j++) if (e->name[j] == 0 || e->name[j] == '/') return 0;
    return 1;
}

static int is_dir_ok(u32 ino) { return ino != 0 && ino < C.ni && C.imode[ino] == MONFS_TYPE_DIR; }

static int pass_prescan(void) {                           /* hany helyrol hivatkoznak az inode-okra */
    for (u32 d = 1; d < C.ni; d++) {
        if (!is_dir_ok(d)) continue;
        struct monfs_inode in;
        if (rd_inode(d, &in) != 0) return -1;
        u32 nb = C.icov[d] > FSCK_MAX_DIRBLKS ? FSCK_MAX_DIRBLKS : C.icov[d];
        for (u32 lbn = 0; lbn < nb; lbn++) {
            u32 pb = map_lbn(&in, lbn);
            if (!pb || monfs_x_read(pb, C.dblk) != 0) continue;
            const struct monfs_dirent *en = (const struct monfs_dirent *)C.dblk;
            for (u32 e = 0; e < DIRENTS; e++) {
                if (!en[e].inode) continue;
                if (!name_ok(&en[e])) {                              /* rossz nevu bejegyzes is hivatkozas */
                    u32 t = en[e].inode;
                    if (t < C.ni && C.anyref[t] < 255) C.anyref[t]++;
                    continue;
                }
                u32 nl = en[e].name_len;
                if ((nl == 1 && en[e].name[0] == '.') || (nl == 2 && en[e].name[0] == '.' && en[e].name[1] == '.')) continue;
                u32 t = en[e].inode;
                if (t < C.ni && C.anyref[t] < 255) C.anyref[t]++;
            }
        }
    }
    return 0;
}

static void push(u32 ino) { C.stack[C.sp++] = ino; }

static int process_dir(u32 D, u8 tag, u32 orphan_root) {
    struct monfs_inode in;
    if (rd_inode(D, &in) != 0) return -1;
    u32 nb = C.icov[D] > FSCK_MAX_DIRBLKS ? FSCK_MAX_DIRBLKS : C.icov[D];
    u32 nn = 0, dots = 0, dds = 0, ddtarget = 0;

    for (u32 lbn = 0; lbn < nb; lbn++) {
        u32 pb = map_lbn(&in, lbn);
        if (!pb || monfs_x_read(pb, C.dblk) != 0) continue;
        struct monfs_dirent *en = (struct monfs_dirent *)C.dblk;
        for (u32 e = 0; e < DIRENTS; e++) {
            u32 t = en[e].inode;
            if (t == 0) continue;
            if (!name_ok(&en[e])) {
                if (t >= C.ni || (C.imode[t] != MONFS_TYPE_FILE && C.imode[t] != MONFS_TYPE_DIR))
                    prob(FK_DIRENT_DANGLING, 0, (u16)e, t, D, pb, t, 0, 0);   /* nev ES cel is hibas: torles */
                else if (t == C.root || t == D || C.ivis[t]) {
                    prob(FK_DIRENT_DUPREF, 0, (u16)e, t, D, pb, t, 0, 0);   /* ismetelt hivatkozas: torles */
                } else {
                    prob(FK_DIRENT_NAME, 0, (u16)e, t, D, pb, t, 0, 0);
                    char syn[NAMEBUF];                                    /* szintetikus nev: a javitas ezt irja be */
                    char *d = syn; put(&d, "hibas_"); putn(&d, t); *d = 0;
                    C.ivis[t] = tag; C.iparent[t] = D;
                    u32 k = 0; while (syn[k]) { C.iname[t][k] = syn[k]; k++; } C.iname[t][k] = 0;
                    if (orphan_root) C.iorph[t] = orphan_root;
                    if (C.imode[t] == MONFS_TYPE_DIR) push(t);
                }
                continue;
            }
            char nm[NAMEBUF];
            u32 nl = en[e].name_len;
            memcpy(nm, en[e].name, nl);
            nm[nl] = 0;
            int dot = (nl == 1 && nm[0] == '.');
            int dd  = (nl == 2 && nm[0] == '.' && nm[1] == '.');

            if (dot) {
                if (++dots > 1) prob(FK_DIRENT_DUPREF, 0, (u16)e, t, D, pb, t, 0, nm);
                else if (t != D) prob(FK_DOT_BAD, 0, 0, D, D, pb, D, 0, nm);
                continue;
            }
            if (dd) {
                if (++dds > 1) prob(FK_DIRENT_DUPREF, 0, (u16)e, t, D, pb, t, 0, nm);
                else ddtarget = t;
                continue;
            }
            int dup = 0;
            for (u32 k = 0; k < nn; k++) if (sname_eq(C.dn[k], nm)) { dup = 1; break; }
            if (dup) { prob(FK_DIRENT_DUPNAME, 0, (u16)e, t, D, pb, t, 0, nm); continue; }
            if (nn < FSCK_DIR_NAMES) { memcpy(C.dn[nn], nm, nl + 1); nn++; }

            if (t >= C.ni || (C.imode[t] != MONFS_TYPE_FILE && C.imode[t] != MONFS_TYPE_DIR)) {
                prob(FK_DIRENT_DANGLING, 0, (u16)e, t, D, pb, t, 0, nm);
                continue;
            }
            if (t == C.root || t == D) { prob(FK_DIRENT_DUPREF, 0, (u16)e, t, D, pb, t, 0, nm); continue; }
            if (en[e].type != C.imode[t]) prob(FK_DIRENT_TYPE, 0, (u16)e, t, D, pb, C.imode[t], 0, nm);
            if (C.ivis[t]) { prob(FK_DIRENT_DUPREF, 0, (u16)e, t, D, pb, t, 0, nm); continue; }
            C.ivis[t] = tag;
            C.iparent[t] = D;
            memcpy(C.iname[t], nm, nl + 1);
            if (orphan_root) C.iorph[t] = orphan_root;
            if (C.imode[t] == MONFS_TYPE_DIR) push(t);
        }
    }

    u32 expected = (D == C.root) ? C.root : C.iparent[D];
    if (dots == 0) prob(FK_DOT_BAD, 0, 0, D, D, 0, D, 1, ".");
    if (expected) {
        if (dds == 0) prob(FK_DOTDOT_BAD, 0, 0, D, D, 0, expected, 1, "..");
        else if (ddtarget != expected) prob(FK_DOTDOT_BAD, 0, 0, D, D, 0, expected, 0, "..");
    }
    return 0;
}

static int walk(u32 start, u8 tag, u32 orphan_root) {
    C.sp = 0;
    push(start);
    while (C.sp) {
        u32 D = C.stack[--C.sp];
        if (process_dir(D, tag, orphan_root) != 0) return -1;
    }
    return 0;
}

static int pass_tree(void) {
    if (pass_prescan() != 0) return -1;
    C.ivis[C.root] = 1;
    C.iparent[C.root] = C.root;
    C.iname[C.root][0] = 0;
    if (walk(C.root, 1, 0) != 0) return -1;

    C.norph = 0;
    for (int pass = 0; pass < 2; pass++) {                 /* 0: valodi arva-gyokerek, 1: korkoros maradekok */
        for (u32 i = 1; i < C.ni; i++) {
            if ((C.imode[i] != MONFS_TYPE_FILE && C.imode[i] != MONFS_TYPE_DIR) || C.ivis[i]) continue;
            if (pass == 0 && C.anyref[i] != 0) continue;
            C.ivis[i] = 2;
            C.iorph[i] = i;
            C.iparent[i] = 0;
            C.iname[i][0] = 0;
            if (C.norph < FSCK_MAX_ORPH) C.orph[C.norph++] = i;
            if (C.imode[i] == MONFS_TYPE_DIR && walk(i, 2, i) != 0) return -1;
        }
    }
    for (u32 k = 0; k < C.norph; k++) {                    /* arva-problemak a reszfa meretevel */
        u32 r = C.orph[k], members = 0, size = 0;
        for (u32 i = 1; i < C.ni; i++) if (C.ivis[i] == 2 && C.iorph[i] == r) members++;
        struct monfs_inode in;
        if (rd_inode(r, &in) == 0) size = in.size;
        prob(FK_ORPHAN, 0, 0, r, 0, 0, members, size, 0);
    }
    return 0;
}

/* ---------- naplo (journal) ellenorzese ---------- */
#define JREC_SZ ((u32)sizeof(struct monfs_jheader) + MONFS_BLOCK_SIZE)
#define JMIN_BLOCKS 13u

static int jr_read(u32 off, void *dst, u32 len) {              /* bajtok olvasasa a naplo teruletebol */
    const struct monfs_superblock *s = C.sb;
    u8 *d = dst;
    while (len) {
        u32 blk = s->journal_start + off / MONFS_BLOCK_SIZE, bo = off % MONFS_BLOCK_SIZE, n = MONFS_BLOCK_SIZE - bo;
        if (n > len) n = len;
        if (monfs_x_read(blk, C.p1) != 0) return -1;
        memcpy(d, (u8 *)C.p1 + bo, n);
        d += n; off += n; len -= n;
    }
    return 0;
}

static int jtarget_ok(u32 t) {                                  /* ugyanaz a szabaly, mint a visszajatszasnal */
    const struct monfs_superblock *s = C.sb;
    return t != 0 && t < s->total_blocks && !(t >= s->journal_start && t < s->journal_start + s->journal_blocks);
}

static int pass_journal(void) {
    const struct monfs_superblock *s = C.sb;
    u32 jb = s->journal_blocks, cap = jb * MONFS_BLOCK_SIZE;
    C.jrecs = 0;
    C.jstate = "tiszta (nincs fuggoben levo tranzakcio)";
    if (jb < JMIN_BLOCKS) { prob(FK_JRNL_SIZE, 0, 0, 0, 0, 0, jb, JMIN_BLOCKS, 0); C.jstate = "tul kicsi"; return 0; }

    u32 bad = 0, first_bad = 0;                                 /* 1. olvashatosag */
    for (u32 b = 0; b < jb; b++)
        if (monfs_x_read(s->journal_start + b, C.p1) != 0) { if (!bad) first_bad = s->journal_start + b; bad++; }
    if (bad) { prob(FK_JRNL_IO, 0, 0, 0, 0, first_bad, bad, 0, 0); C.jstate = "olvasasi hiba"; return 0; }

    struct monfs_jheader h;                                     /* 2. a naplo elejen allo tranzakcio */
    if (jr_read(0, &h, sizeof(h)) != 0) return -1;
    if (h.magic != MONFS_JRNL_MAGIC) { C.jstate = "ures / nincs ervenyes rekord (tiszta)"; return 0; }
    u32 want = s->sequence + 1u;
    if (h.sequence < want) { C.jstate = "csak regi, mar vegrehajtott tranzakciok maradvanyai (tiszta)"; return 0; }
    if (h.sequence > want) {
        prob(FK_JRNL_SEQ, 0, 0, 0, 0, 0, h.sequence, want, 0);
        C.jstate = "sorszam-elt eres";
        return 0;
    }
    u32 off = 0, nrec = 0;
    int committed = 0, corrupt = 0;
    for (;;) {                                                  /* sorrendben, mint a visszajatszas */
        if (off + (u32)sizeof(h) > cap) break;
        if (jr_read(off, &h, sizeof(h)) != 0) return -1;
        if (h.magic != MONFS_JRNL_MAGIC || h.sequence != want) break;
        if (h.type == J_COMMIT) { committed = 1; break; }
        if (h.type != J_BLOCK || h.size != MONFS_BLOCK_SIZE || !jtarget_ok(h.target_block) ||
            off + JREC_SZ + (u32)sizeof(h) > cap) { corrupt = 1; break; }
        off += JREC_SZ;
        nrec++;
    }
    C.jrecs = nrec;
    if (corrupt)        { prob(FK_JRNL_CORRUPT, 0, 0, 0, 0, 0, nrec + 1, want, 0); C.jstate = "serult rekord"; }
    else if (committed) { prob(FK_JRNL_PENDING, 0, 0, 0, 0, 0, nrec, want, 0); C.jstate = "commitolt tranzakcio visszajatszasra var"; }
    else                { C.jstate = "megszakadt, nem commitolt tranzakcio maradvanya (veszteseg nelkul eldobhato; nem hiba)"; }
    return 0;
}

/* ---------- 3. fazis: foglaltsagi bitterkep ---------- */
static int bm_get(u32 b) { return (C.bitmap[b >> 3] >> (b & 7)) & 1; }

static int pass_bitmap(void) {
    u32 leak = 0, missing = 0, first = 0;
    for (u32 b = 0; b < C.nb; b++) {
        int should = (b < C.data_start) || (C.refcnt[b] > 0);
        int is = bm_get(b);
        if (should && !is) { missing++; if (!first) first = b; }
        else if (!should && is) { leak++; if (!first) first = b; }
    }
    for (u32 b = C.data_start; b < C.nb; b++) if (C.refcnt[b]) C.nused++;
    if (leak || missing) prob(FK_BITMAP, 0, 0, 0, 0, first, leak, missing, 0);
    return 0;
}

/* ---------- ellenorzes ---------- */
static void free_all(void) {
    kfree(C.refcnt); kfree(C.imode); kfree(C.ivis); kfree(C.anyref); kfree(C.bitmap);
    kfree(C.itab); kfree(C.dblk); kfree(C.tmp);
    kfree(C.iblocks); kfree(C.icov); kfree(C.iparent); kfree(C.iorph); kfree(C.stack);
    kfree(C.p1); kfree(C.p2); kfree(C.iname); kfree(C.dn);
    C.refcnt = C.imode = C.ivis = C.anyref = C.bitmap = C.itab = C.dblk = C.tmp = 0;
    C.iblocks = C.icov = C.iparent = C.iorph = C.stack = C.p1 = C.p2 = 0;
    C.iname = 0; C.dn = 0;
}

static int alloc_all(void) {
    u32 ni = C.ni, nb = C.nb, bm = C.sb->bitmap_blocks * MONFS_BLOCK_SIZE;
    C.refcnt = kmalloc(nb);          C.imode = kmalloc(ni);          C.ivis = kmalloc(ni);
    C.anyref = kmalloc(ni);          C.bitmap = kmalloc(bm);
    C.itab = kmalloc(4096);          C.dblk = kmalloc(4096);         C.tmp = kmalloc(4096);
    C.iblocks = kmalloc(ni * 4);     C.icov = kmalloc(ni * 4);       C.iparent = kmalloc(ni * 4);
    C.iorph = kmalloc(ni * 4);       C.stack = kmalloc(ni * 4 + 4);
    C.p1 = kmalloc(4096);            C.p2 = kmalloc(4096);
    C.iname = kmalloc(ni * NAMEBUF); C.dn = kmalloc(FSCK_DIR_NAMES * NAMEBUF);
    if (!C.refcnt || !C.imode || !C.ivis || !C.anyref || !C.bitmap || !C.itab || !C.dblk || !C.tmp ||
        !C.iblocks || !C.icov || !C.iparent || !C.iorph || !C.stack || !C.p1 || !C.p2 || !C.iname || !C.dn) {
        free_all();
        return -1;
    }
    return 0;
}

static int scan(void) {
    u32 fl = irq_lock();                                   /* egyseges pillanatkep */
    C.np = C.found = C.ign = C.ndirs = C.nfiles = C.nused = 0;
    C.cache_blk = 0;
    memset(C.refcnt, 0, C.nb);   memset(C.imode, 0, C.ni);   memset(C.ivis, 0, C.ni);
    memset(C.anyref, 0, C.ni);   memset(C.iblocks, 0, C.ni * 4); memset(C.icov, 0, C.ni * 4);
    memset(C.iparent, 0, C.ni * 4); memset(C.iorph, 0, C.ni * 4); memset(C.iname, 0, C.ni * NAMEBUF);

    /* superblock: a lemezen levo masolat */
    int rc = 0;
    if (monfs_x_read(0, C.tmp) != 0) { irq_unlock(fl); return -1; }
    const struct monfs_superblock *d = (const struct monfs_superblock *)C.tmp;
    const struct monfs_superblock *s = C.sb;
    if (!monfs_x_sb_csum_ok(d)) prob(FK_SB_CSUM, 0, 0, 0, 0, 0, 0, 0, 0);
    if (d->magic != s->magic || d->total_blocks != s->total_blocks || d->journal_start != s->journal_start ||
        d->journal_blocks != s->journal_blocks || d->inode_start != s->inode_start ||
        d->inode_blocks != s->inode_blocks || d->bitmap_start != s->bitmap_start ||
        d->bitmap_blocks != s->bitmap_blocks || d->data_start != s->data_start ||
        d->root_inode != s->root_inode || d->block_size != s->block_size ||
        s->inode_start != s->journal_start + s->journal_blocks ||
        s->bitmap_start != s->inode_start + s->inode_blocks ||
        s->data_start != s->bitmap_start + s->bitmap_blocks)
        prob(FK_SB_GEOM, 0, 0, 0, 0, 0, 0, 0, 0);

    if (pass_journal() != 0) { irq_unlock(fl); return -1; }
    if (C.jonly) { irq_unlock(fl); return 0; }

    for (u32 b = 0; b < s->bitmap_blocks; b++)
        if (monfs_x_read(s->bitmap_start + b, C.bitmap + b * 4096) != 0) { irq_unlock(fl); return -1; }

    struct monfs_inode root;
    if (rd_inode(C.root, &root) != 0) { irq_unlock(fl); return -1; }
    if (root.mode != MONFS_TYPE_DIR) {                     /* ezen nem lehet tovabbmenni */
        prob(FK_ROOT_BAD, 0, 0, C.root, 0, 0, root.mode, 0, 0);
        irq_unlock(fl);
        return 0;
    }
    if (pass_inodes() != 0 || pass_tree() != 0 || pass_bitmap() != 0) rc = -1;
    irq_unlock(fl);
    return rc;
}

/* ---------- javitasok (mind naplozott tranzakcioban) ---------- */
static int tx_end(int ok) {
    if (!ok) { monfs_journal_abort(); return -1; }
    return monfs_journal_commit() == 0 ? 0 : -1;
}

static int find_entry(u32 D, const char *name, u32 nl, u32 target, u32 *pb_out, u32 *idx_out) {
    struct monfs_inode in;
    if (monfs_x_inode_read(D, &in) != 0 || in.mode != MONFS_TYPE_DIR) return 0;
    u32 nb = C.icov[D] > FSCK_MAX_DIRBLKS ? FSCK_MAX_DIRBLKS : C.icov[D];
    for (u32 lbn = 0; lbn < nb; lbn++) {
        u32 pb = map_lbn(&in, lbn);
        if (!pb || monfs_x_read(pb, C.dblk) != 0) continue;
        struct monfs_dirent *en = (struct monfs_dirent *)C.dblk;
        for (u32 e = 0; e < DIRENTS; e++) {
            if (!en[e].inode) continue;
            if (name) {
                if (en[e].name_len != nl) continue;
                u32 j = 0;
                while (j < nl && en[e].name[j] == name[j]) j++;
                if (j != nl) continue;
            } else if (en[e].inode != target) continue;
            if (pb_out) *pb_out = pb;
            if (idx_out) *idx_out = e;
            return (int)en[e].inode;
        }
    }
    return 0;
}

static int fix_slot(const struct fsck_prob *p, u32 newval) {
    if (p->slot == SLOT_DIRECT || p->slot == SLOT_DIND) {
        struct monfs_inode in;
        if (monfs_x_inode_read(p->ino, &in) != 0) return -1;
        u32 cur = (p->slot == SLOT_DIRECT) ? in.direct[p->idx] : in.double_indirect;
        if (cur != p->val) return 1;                       /* mar valtozott */
        if (p->slot == SLOT_DIRECT) in.direct[p->idx] = newval; else in.double_indirect = newval;
        return monfs_x_inode_write(p->ino, &in);
    }
    if (monfs_x_read(p->blk, C.tmp) != 0) return -1;
    u32 *ptrs = (u32 *)C.tmp;
    if (ptrs[p->idx] != p->val) return 1;
    ptrs[p->idx] = newval;
    return monfs_x_write(p->blk, C.tmp);
}

static int entry_edit(const struct fsck_prob *p, int what, const char *newname, u8 newtype) {
    /* what: 0 torles, 1 tipus, 2 atnevezes. Elofeltetel: a bejegyzes meg ugyanaz. */
    if (monfs_x_read(p->blk, C.dblk) != 0) return -1;
    struct monfs_dirent *en = (struct monfs_dirent *)C.dblk;
    struct monfs_dirent *e = &en[p->idx];
    if (e->inode != p->val && !(p->kind == FK_DIRENT_TYPE && e->inode == p->ino)) return 1;
    if (what == 0) memset(e, 0, sizeof(*e));
    else if (what == 1) e->type = newtype;
    else {
        u32 l = 0;
        memset(e->name, 0, sizeof(e->name));
        while (newname[l] && l < MONFS_NAME_MAX) { e->name[l] = newname[l]; l++; }
        e->name_len = (u8)l;
    }
    return monfs_x_write(p->blk, C.dblk);
}

static u32 ensure_lost_found(void) {
    u32 pb, idx;
    int ino = find_entry(C.root, "lost+found", 10, 0, &pb, &idx);
    if (!ino) {
        if (monfs_mkdir("/lost+found") < 0) return 0;
        C.cache_blk = 0;
        C.icov[C.root] = C.icov[C.root] ? C.icov[C.root] : 1;
        struct monfs_inode r;
        if (monfs_x_inode_read(C.root, &r) == 0) {          /* a gyoker kiterjedhetett: a lefedettseg frissitese */
            u32 n = (r.size >> 12) + ((r.size & 4095u) ? 1u : 0u);
            if (n > C.icov[C.root]) C.icov[C.root] = n;
        }
        ino = find_entry(C.root, "lost+found", 10, 0, &pb, &idx);
    }
    if (!ino || (u32)ino >= C.ni) return 0;
    struct monfs_inode in;
    if (monfs_x_inode_read((u32)ino, &in) != 0 || in.mode != MONFS_TYPE_DIR) return 0;
    if (C.icov[ino] == 0) C.icov[ino] = (in.size >> 12) ? (in.size >> 12) : 1;
    return (u32)ino;
}

static void mkname(char *out, const char *base, u32 n) {
    char *d = out;
    put(&d, base);
    putn(&d, n);
    *d = 0;
}

/* opt: 1-tol; 0 = hiba. Visszaterese: 0 siker, 1 mar nem aktualis, <0 sikertelen */
static int apply(const struct fsck_prob *p, int opt) {
    int rc = 0;
    u32 fl = irq_lock();
    C.cache_blk = 0;
    switch (p->kind) {
    case FK_SB_CSUM:
        rc = monfs_x_sb_flush();
        break;

    case FK_ROOT_BAD: {
        monfs_journal_begin();
        u32 b = monfs_x_blk_alloc();
        struct monfs_inode old, in;
        int ok = b != 0 && monfs_x_inode_read(C.root, &old) == 0;
        if (ok) {
            memset(C.tmp, 0, 4096);
            struct monfs_dirent *en = (struct monfs_dirent *)C.tmp;
            en[0].inode = C.root; en[0].type = MONFS_TYPE_DIR; en[0].name_len = 1; en[0].name[0] = '.';
            en[1].inode = C.root; en[1].type = MONFS_TYPE_DIR; en[1].name_len = 2; en[1].name[0] = '.'; en[1].name[1] = '.';
            memset(&in, 0, sizeof(in));
            in.mode = MONFS_TYPE_DIR; in.links = 1; in.size = 4096; in.blocks = 1; in.direct[0] = b;
            in.generation = old.generation + 1;
            ok = monfs_x_write(b, C.tmp) == 0 && monfs_x_inode_write(C.root, &in) == 0;
        }
        rc = tx_end(ok);
        break;
    }

    case FK_INODE_MODE: {
        monfs_journal_begin();
        struct monfs_inode in;
        int ok = monfs_x_inode_read(p->ino, &in) == 0;
        if (ok) {
            u32 gen = in.generation + 1;
            memset(&in, 0, sizeof(in));
            in.generation = gen;
            ok = monfs_x_inode_write(p->ino, &in) == 0;
        }
        rc = tx_end(ok);
        break;
    }

    case FK_INODE_FIELD: case FK_BLOCKS_COUNT: case FK_LINKS: case FK_DIR_SIZE: case FK_FILE_SIZE: {
        monfs_journal_begin();
        struct monfs_inode in;
        int ok = monfs_x_inode_read(p->ino, &in) == 0;
        if (ok) {
            if (p->kind == FK_INODE_FIELD)       { if (in.indirect != p->val) { monfs_journal_abort(); rc = 1; break; } in.indirect = 0; }
            else if (p->kind == FK_BLOCKS_COUNT) in.blocks = p->val;
            else if (p->kind == FK_LINKS)        in.links = 1;
            else                                 in.size = p->val;
            ok = monfs_x_inode_write(p->ino, &in) == 0;
        }
        rc = tx_end(ok);
        break;
    }

    case FK_PTR_RANGE:
        monfs_journal_begin();
        if (p->idx == PTR_WHOLE_BLOCK) {                    /* a mutatoblokk osszes ervenytelen mutatoja */
            int ok = monfs_x_read(p->blk, C.tmp) == 0, changed = 0;
            if (ok) {
                u32 *ptrs = (u32 *)C.tmp;
                for (u32 i = 0; i < MONFS_PTRS_PER_BLK; i++)
                    if (ptrs[i] && !valid_data(ptrs[i])) { ptrs[i] = 0; changed = 1; }
                if (!changed) { monfs_journal_abort(); rc = 1; break; }
                ok = monfs_x_write(p->blk, C.tmp) == 0;
            }
            rc = tx_end(ok);
            break;
        }
        rc = fix_slot(p, 0);
        if (rc == 1) { monfs_journal_abort(); break; }
        rc = tx_end(rc == 0);
        break;

    case FK_XLINK: {
        monfs_journal_begin();
        if (opt == 1) {
            u32 nb = monfs_x_blk_alloc();
            int ok = nb != 0 && monfs_x_read(p->val, C.tmp) == 0 && monfs_x_write(nb, C.tmp) == 0;
            if (ok) {
                int r = fix_slot(p, nb);
                if (r == 1) { monfs_journal_abort(); rc = 1; break; }
                ok = (r == 0);
            }
            if (ok) {                                      /* a helyi nyilvantartas naprakeszen tartasa */
                if (C.refcnt[p->val] > 1) C.refcnt[p->val]--;
                if (nb < C.nb) { C.refcnt[nb] = 1; C.bitmap[nb >> 3] |= (u8)(1u << (nb & 7)); }
            }
            rc = tx_end(ok);
        } else {
            rc = fix_slot(p, 0);
            if (rc == 1) { monfs_journal_abort(); break; }
            rc = tx_end(rc == 0);
        }
        break;
    }

    case FK_DOT_BAD: case FK_DOTDOT_BAD: {
        int dd = (p->kind == FK_DOTDOT_BAD);
        const char *nm = dd ? ".." : ".";
        u32 want = p->val, pb, idx;
        int cur = find_entry(p->dir, nm, dd ? 2u : 1u, 0, &pb, &idx);
        monfs_journal_begin();
        int ok;
        if (cur) {
            struct monfs_dirent *en = (struct monfs_dirent *)C.dblk;
            if (en[idx].inode == want && en[idx].type == MONFS_TYPE_DIR) { monfs_journal_abort(); rc = 1; break; }
            en[idx].inode = want;
            en[idx].type = MONFS_TYPE_DIR;
            ok = monfs_x_write(pb, C.dblk) == 0;
        } else {
            ok = monfs_x_dir_add(p->dir, nm, want, MONFS_TYPE_DIR) == 0;
        }
        rc = tx_end(ok);
        break;
    }

    case FK_DIRENT_DANGLING: case FK_DIRENT_DUPREF:
        monfs_journal_begin();
        rc = entry_edit(p, 0, 0, 0);
        if (rc == 1) { monfs_journal_abort(); break; }
        rc = tx_end(rc == 0);
        break;

    case FK_DIRENT_TYPE:
        monfs_journal_begin();
        rc = entry_edit(p, 1, 0, (u8)p->val);
        if (rc == 1) { monfs_journal_abort(); break; }
        rc = tx_end(rc == 0);
        break;

    case FK_DIRENT_NAME: case FK_DIRENT_DUPNAME: {
        monfs_journal_begin();
        if (opt == 2) rc = entry_edit(p, 0, 0, 0);
        else {
            char nm[NAMEBUF];
            if (p->kind == FK_DIRENT_NAME) mkname(nm, "hibas_", p->ino);
            else {
                char base[NAMEBUF]; u32 l = 0;
                while (p->name[l] && l < 20) { base[l] = p->name[l]; l++; }
                base[l] = '~'; base[l + 1] = 0;
                mkname(nm, base, p->blk * 1000u + p->idx);
            }
            rc = entry_edit(p, 2, nm, 0);
        }
        if (rc == 1) { monfs_journal_abort(); break; }
        rc = tx_end(rc == 0);
        break;
    }

    case FK_ORPHAN: {
        if (opt == 2) {
            monfs_journal_begin();
            struct monfs_inode in;
            int ok = monfs_x_inode_read(p->ino, &in) == 0;
            if (ok) { u32 gen = in.generation + 1; memset(&in, 0, sizeof(in)); in.generation = gen;
                      ok = monfs_x_inode_write(p->ino, &in) == 0; }
            rc = tx_end(ok);
            break;
        }
        u32 lf = ensure_lost_found();
        if (!lf) {                                         /* tartalek: a gyokerbe, '#<inode>' neven */
            kprintf("     (a /lost+found nem hozhato letre: nincs szabad inode / hely, vagy a nev foglalt;"
                    " a gyokerkonyvtarba kotom)\n");
            lf = C.root;
        }
        struct monfs_inode in;
        if (monfs_x_inode_read(p->ino, &in) != 0 || in.mode == MONFS_TYPE_FREE) { rc = 1; break; }
        char nm[NAMEBUF];
        mkname(nm, "#", p->ino);
        monfs_journal_begin();
        rc = tx_end(monfs_x_dir_add(lf, nm, p->ino, (u8)in.mode) == 0);
        break;
    }

    case FK_JRNL_PENDING: {
        int n = monfs_journal_replay();
        rc = n >= 0 ? 0 : -1;
        break;
    }

    case FK_JRNL_IO: case FK_JRNL_CORRUPT: case FK_JRNL_SEQ: {     /* a naplo uritese */
        memset(C.tmp, 0, 4096);
        rc = 0;
        for (u32 b = 0; b < C.sb->journal_blocks; b++)
            if (monfs_x_write(C.sb->journal_start + b, C.tmp) != 0) rc = -1;     /* nincs tranzakcio: kozvetlen iras */
        break;
    }

    case FK_BITMAP: {
        rc = 0;
        u32 per = MONFS_BLOCK_SIZE * 8u;
        for (u32 bi = 0; bi < C.sb->bitmap_blocks && rc == 0; bi++) {
            monfs_journal_begin();
            if (monfs_x_read(C.sb->bitmap_start + bi, C.tmp) != 0) { monfs_journal_abort(); rc = -1; break; }
            int changed = 0;
            for (u32 k = 0; k < per; k++) {
                u32 b = bi * per + k;
                if (b >= C.nb) break;
                int should = (b < C.data_start) || (C.refcnt[b] > 0);
                int is = (C.tmp[k >> 3] >> (k & 7)) & 1;
                if (should != is) {
                    if (should) C.tmp[k >> 3] |= (u8)(1u << (k & 7)); else C.tmp[k >> 3] &= (u8)~(1u << (k & 7));
                    changed = 1;
                }
            }
            if (!changed) { monfs_journal_abort(); continue; }
            rc = tx_end(monfs_x_write(C.sb->bitmap_start + bi, C.tmp) == 0);
        }
        break;
    }

    default:
        rc = -1;
    }
    C.cache_blk = 0;
    irq_unlock(fl);
    return rc;
}

/* ---------- kimenet ---------- */
static void show(u32 n, const struct fsck_prob *p) {
    kprintf("%3u. %s\n", n, KI[p->kind].title); pg();
    switch (p->kind) {
    case FK_SB_CSUM:   kprintf("     a lemezen levo superblock ellenorzoosszege nem egyezik\n"); break;
    case FK_SB_GEOM:   kprintf("     a lemezen levo / a csatolt superblock elrendezese ellentmondasos\n"); break;
    case FK_ROOT_BAD:  kprintf("     az 1. inode tipusa: %u (konyvtar kellene)\n", p->val); break;
    case FK_INODE_MODE: kprintf("     %s  (inode %u, tipus: %u)\n", path_of(p->ino), p->ino, p->val); break;
    case FK_INODE_FIELD: kprintf("     %s  (inode %u, mezo: %u)\n", path_of(p->ino), p->ino, p->val); break;
    case FK_PTR_RANGE:
        if (p->idx == PTR_WHOLE_BLOCK)
            kprintf("     %s  (inode %u): %u ervenytelen mutato a(z) %u. mutatoblokkban (ervenyes: %u..%u)\n",
                    path_of(p->ino), p->ino, p->val, p->blk, C.data_start, C.nb - 1);
        else
            kprintf("     %s  (inode %u): mutato = %u, ervenyes tartomany: %u..%u\n",
                    path_of(p->ino), p->ino, p->val, C.data_start, C.nb - 1);
        break;
    case FK_XLINK:     kprintf("     %s  (inode %u): a(z) %u. blokkot mas is hasznalja\n", path_of(p->ino), p->ino, p->val); break;
    case FK_BLOCKS_COUNT: kprintf("     %s  (inode %u): tarolt %u, tenyleges %u blokk\n", path_of(p->ino), p->ino, p->val2, p->val); break;
    case FK_LINKS:     kprintf("     %s  (inode %u): hivatkozasszam %u (1 kellene)\n", path_of(p->ino), p->ino, p->val); break;
    case FK_DIR_SIZE:  kprintf("     %s  (inode %u): tarolt meret %u, kellene %u\n", path_of(p->ino), p->ino, p->val2, p->val); break;
    case FK_FILE_SIZE: kprintf("     %s  (inode %u): tarolt meret %u, lefedett %u bajt\n", path_of(p->ino), p->ino, p->val2, p->val); break;
    case FK_DOT_BAD:   kprintf("     %s  (inode %u): '.' %s\n", path_of(p->dir), p->dir, p->val2 ? "hianyzik" : "nem onmagara mutat"); break;
    case FK_DOTDOT_BAD:kprintf("     %s  (inode %u): '..' %s, a szulo az inode %u\n", path_of(p->dir), p->dir,
                               p->val2 ? "hianyzik" : "rossz helyre mutat", p->val); break;
    case FK_DIRENT_DANGLING: kprintf("     %s/%s  -> inode %u (szabad / ervenytelen)\n", path_of(p->dir),
                                     p->name[0] ? p->name : "<hibas nev>", p->val); break;
    case FK_DIRENT_TYPE:     kprintf("     %s/%s  (inode %u): a tipus az inode szerint %u\n", path_of(p->dir), p->name, p->ino, p->val); break;
    case FK_DIRENT_NAME:     kprintf("     %s  %u. bejegyzes (inode %u): hibas nev\n", path_of(p->dir), p->idx, p->ino); break;
    case FK_DIRENT_DUPNAME:  kprintf("     %s/%s  (inode %u): a nev mar szerepel ebben a konyvtarban\n", path_of(p->dir), p->name, p->ino); break;
    case FK_DIRENT_DUPREF:   kprintf("     %s/%s  -> inode %u: mar hivatkoznak ra maskeppen\n", path_of(p->dir), p->name, p->ino); break;
    case FK_ORPHAN:    kprintf("     inode %u (%s, %u bajt, %u elem)  -> javaslat: /lost+found/#%u\n", p->ino,
                               (p->ino < C.ni && C.imode[p->ino] == MONFS_TYPE_DIR) ? "konyvtar" : "fajl", p->val2, p->val, p->ino); break;
    case FK_JRNL_SIZE:    kprintf("     naplo: %u blokk, legalabb %u kellene\n", p->val, p->val2); break;
    case FK_JRNL_IO:      kprintf("     %u naplo-blokk nem olvashato (elso: %u. blokk)\n", p->val, p->blk); break;
    case FK_JRNL_PENDING: kprintf("     %u blokk-rekord var visszajatszasra (tranzakcio sorszama: %u)\n", p->val, p->val2); break;
    case FK_JRNL_CORRUPT: kprintf("     a(z) %u. rekord ervenytelen (tipus / meret / celblokk); sorszam: %u\n", p->val, p->val2); break;
    case FK_JRNL_SEQ:     kprintf("     a naplo sorszama: %u, a superblock szerint a kovetkezo: %u\n", p->val, p->val2); break;
    case FK_BITMAP:    kprintf("     szivargo blokk: %u, hianyzo jeloles: %u (elso: %u. blokk)\n", p->val, p->val2, p->blk); break;
    default: break;
    }
    pg();
}

static void show_options(const struct fsck_prob *p) {
    if (KI[p->kind].nopt == 0) {
        kprintf("     javaslat: nincs automatikus javitas; ments adatot, majd formazas\n"); pg();
        return;
    }
    kprintf("     javitas:\n"); pg();
    for (u32 i = 0; i < KI[p->kind].nopt; i++) {
        kprintf("       %u) %s%s\n", i + 1, KI[p->kind].opt[i], i == 0 ? "  [ajanlott]" : ""); pg();
    }
    kprintf("       0) kihagy\n"); pg();
}

static int ask(const struct fsck_prob *p, int *auto_all) {
    u32 n = KI[p->kind].nopt;
    if (n == 1) kprintf("     valasztas [1=javit 0=kihagy a=mind ajanlott q=kilep]: ");
    else        kprintf("     valasztas [1-%u=javit 0=kihagy a=mind ajanlott q=kilep]: ", n);
    for (;;) {
        char c = keyboard_getchar();
        if (c >= '0' && c <= (char)('0' + n)) { kprintf("%c\n", c); return c - '0'; }
        if (c == 'a') { kprintf("a\n"); *auto_all = 1; return 1; }
        if (c == 'q') { kprintf("q\n"); return -1; }
    }
}

int monfsck_run(int mode, struct fsck_result *res_out) {
    struct fsck_result R;
    C.jonly = (mode & FSCK_JOURNAL_ONLY) != 0;
    mode &= 3;
    memset(&R, 0, sizeof(R));
    C.paging = 1;
    C.lines = 0;
    if (!monfs_x_mounted()) { kprintf("fsck: nincs csatolt MonFS.\n"); return -1; }
    C.sb = monfs_x_sb();
    C.ni = C.sb->inode_count; C.nb = C.sb->total_blocks;
    C.data_start = C.sb->data_start; C.root = C.sb->root_inode;
    if (C.ni > FSCK_MAX_INODES || C.nb > FSCK_MAX_BLOCKS || C.root == 0 || C.root >= C.ni) {
        kprintf("fsck: a lemez tul nagy az fsck-hoz (max %u inode, %u blokk).\n", FSCK_MAX_INODES, FSCK_MAX_BLOCKS);
        return -1;
    }
    if (mode != FSCK_CHECK && monfs_x_open_count() > 0) {
        kprintf("fsck: nyitott fajlok vannak, a javitas helyett csak ellenorzes fut (zard be oket).\n");
        mode = FSCK_CHECK;
    }
    if (alloc_all() != 0) { kprintf("fsck: nincs eleg memoria (kupac).\n"); return -1; }
    C.nign = 0;

    kprintf("MonFS fsck%s: %s mod\n", C.jonly ? " (csak a naplo)" : "",
            mode == FSCK_CHECK ? "csak ellenorzes" : mode == FSCK_ASK ? "interaktiv javitas" : "automatikus javitas");
    pg();

    int auto_all = (mode == FSCK_AUTO), quit = 0, rc = 0;
    for (u32 round = 1; round <= FSCK_MAX_ROUNDS + 1; round++) {
        R.rounds = round;
        if (scan() != 0) { kprintf("fsck: I/O hiba az ellenorzes kozben.\n"); rc = -1; break; }
        if (round == 1) {
            R.dirs = C.ndirs; R.files = C.nfiles; R.blocks_used = C.nused; R.found = C.found;
            for (u32 i = 0; i < C.np; i++) R.kinds[C.probs[i].kind]++;
            kprintf("  naplo: %u blokk, sorszam: %u, allapot: %s\n", C.sb->journal_blocks, C.sb->sequence, C.jstate); pg();
            if (!C.jonly) {
                kprintf("  %u konyvtar, %u fajl, %u hasznalt blokk ellenorizve (a teljes konyvtarfa)\n", C.ndirs, C.nfiles, C.nused);
                pg();
            }
            if (C.found == 0) {
                kprintf(C.jonly ? "  Nem talaltam hibat: a naplo rendben van.\n" : "  Nem talaltam hibat: a fajlrendszer konzisztens.\n");
                pg();
            }
        }
        if (C.np == 0) break;
        if (round > FSCK_MAX_ROUNDS) break;

        if (mode == FSCK_CHECK) {
            kprintf("  %u hiba talalva%s:\n", C.found, C.found > C.np ? " (a lista csonkolt)" : ""); pg();
            for (u32 i = 0; i < C.np; i++) { show(i + 1, &C.probs[i]); show_options(&C.probs[i]); }
            if (C.found > C.np) { kprintf("  ... tovabbi %u hiba; javitas utan futtasd ujra.\n", C.found - C.np); pg(); }
            break;
        }

        if (round > 1) { kprintf("  --- ujraellenorzes (%u. kor): %u tovabbi hiba ---\n", round, C.found); pg(); }
        u32 progress = 0, other_fixed = 0;
        int only_j = 0;                                          /* a naplo javitasa mindennek elott: utana ujraellenorzes */
        for (u32 i = 0; i < C.np; i++) if (C.probs[i].kind >= FK_JRNL_IO && KI[C.probs[i].kind].nopt) only_j = 1;
        for (int pass = 0; pass < 2 && !quit; pass++) {         /* a bitterkepet utoljara, csak ha mas nem valtozott */
            for (u32 i = 0; i < C.np && !quit; i++) {
                struct fsck_prob *p = &C.probs[i];
                int is_bm = (p->kind == FK_BITMAP);
                if (only_j && p->kind < FK_JRNL_SIZE) continue;
                if (is_bm != (pass == 1)) continue;
                if (is_bm && other_fixed) continue;             /* kovetkezo kor: a szamitas elavult lenne */
                show(i + 1, p);
                int nopt = KI[p->kind].nopt, opt = 0;
                if (nopt == 0) { show_options(p); R.unfixable++; ignore_prob(p); continue; }
                if (mode == FSCK_ASK && !auto_all) {
                    show_options(p);
                    opt = ask(p, &auto_all);
                    if (opt < 0) { quit = 1; break; }
                } else {
                    opt = 1;
                    kprintf("     -> %s\n", KI[p->kind].opt[0]); pg();
                }
                if (opt == 0) { R.skipped++; ignore_prob(p); kprintf("     kihagyva\n"); pg(); continue; }
                int r = apply(p, opt);
                if (r == 0) { R.fixed++; progress++; if (!is_bm) other_fixed++; kprintf("     [javitva]\n"); }
                else if (r == 1) { kprintf("     [mar nem aktualis]\n"); }
                else { R.skipped++; ignore_prob(p); kprintf("     [A JAVITAS SIKERTELEN]\n"); }
                pg();
            }
        }
        if (quit) { kprintf("fsck: megszakitva.\n"); break; }
        if (!progress) break;
    }
    R.remaining = C.found;                                   /* az utolso ellenorzes hibai */
    if (rc == 0 && mode != FSCK_CHECK) {
        if (R.remaining == 0 && C.ign == 0) kprintf(C.jonly ? "  Vegso ellenorzes: a naplo rendben van.\n" : "  Vegso ellenorzes: a fajlrendszer konzisztens.\n");
        else kprintf("  Vegso ellenorzes: %u hiba maradt (%u kihagyva / nem javithato).\n", R.remaining + C.ign, C.ign);
        pg();
    }
    if (mode == FSCK_CHECK && R.found)
        kprintf(C.jonly ? "  Javitas: 'fsck naplo javit' (interaktiv) vagy 'fsck naplo auto' (az ajanlott javitasok).\n"
                        : "  Javitas: 'fsck javit' (interaktiv, valaszthatsz) vagy 'fsck auto' (az ajanlott javitasok).\n");
    kprintf("  Osszegzes: talalt %u, javitva %u, kihagyva %u, nem javithato %u, korok: %u\n",
            R.found, R.fixed, R.skipped, R.unfixable, R.rounds);
    R.remaining += C.ign;
    /* Teljes, hiba nelkuli javitas utan a korbabb PISZKOS allapot mar nem aktualis;
       ha maradt hiba vagy a superblock mentese elbukik, a jelzes megmarad. */
    if (rc == 0 && mode != FSCK_CHECK && R.remaining == 0 && monfs_x_clear_dirty() != 0)
        kprintf("  Figyelmeztetes: a superblock allapota nem mentheto.\n");
    free_all();
    if (res_out) *res_out = R;
    return rc < 0 ? rc : (R.remaining ? 1 : 0);
}

/* ---------- a naplo eles proba-tranzakcioja ---------- */
static int st_jread(const struct monfs_superblock *s, u8 *scratch, u32 off, void *dst, u32 len) {
    u8 *d = dst;
    while (len) {
        u32 blk = s->journal_start + off / MONFS_BLOCK_SIZE, bo = off % MONFS_BLOCK_SIZE, n = MONFS_BLOCK_SIZE - bo;
        if (n > len) n = len;
        if (monfs_x_read(blk, scratch) != 0) return -1;
        memcpy(d, scratch + bo, n);
        d += n; off += n; len -= n;
    }
    return 0;
}

static int st_check(int ok, const char *what) {
    kprintf("  [%s] %s\n", ok ? "ok" : "HIBA", what);
    return ok ? 0 : 1;
}

int monfsck_journal_selftest(void) {
    if (!monfs_x_mounted()) { kprintf("naplo-proba: nincs csatolt MonFS.\n"); return -1; }
    if (monfs_x_open_count() > 0) { kprintf("naplo-proba: nyitott fajlok vannak, zard be oket.\n"); return -1; }
    const struct monfs_superblock *s = monfs_x_sb();
    if (s->journal_blocks < JMIN_BLOCKS) { kprintf("naplo-proba: a naplo tul kicsi.\n"); return -1; }

    u8 *a = kmalloc(4096), *b = kmalloc(4096), *c = kmalloc(4096);
    if (!a || !b || !c) { kfree(a); kfree(b); kfree(c); kprintf("naplo-proba: nincs eleg memoria.\n"); return -1; }
    int bad = 0;
    u32 blkA = s->bitmap_start, blkB = s->inode_start, seq0 = s->sequence;
    kprintf("Naplo-proba: valtozatlan tartalmu, ket blokkos tranzakcio (bitterkep + inode tabla)\n");

    u32 fl = irq_lock();
    monfs_journal_begin();
    int ok = monfs_x_read(blkA, a) == 0 && monfs_x_read(blkB, b) == 0 &&
             monfs_x_write(blkA, a) == 0 && monfs_x_write(blkB, b) == 0;
    int rc = ok ? monfs_journal_commit() : -1;
    if (!ok) monfs_journal_abort();
    irq_unlock(fl);
    bad += st_check(rc == 0, "a tranzakcio commitolva (naplo -> checkpoint -> sorszam)");
    bad += st_check(s->sequence == seq0 + 1, "a sorszam eggyel nott");

    /* a lemezen: a naplo elso ket rekordja + a COMMIT */
    struct monfs_jheader h1, h2, hc;
    u8 *data = kmalloc(4096);
    int rd = data && st_jread(s, c, 0, &h1, sizeof(h1)) == 0 && st_jread(s, c, sizeof(h1), data, 4096) == 0 &&
             st_jread(s, c, JREC_SZ, &h2, sizeof(h2)) == 0 && st_jread(s, c, 2 * JREC_SZ, &hc, sizeof(hc)) == 0;
    bad += st_check(rd, "a naplo blokkjai olvashatok");
    if (rd) {
        bad += st_check(h1.magic == MONFS_JRNL_MAGIC && h1.sequence == seq0 + 1 && h1.type == J_BLOCK &&
                        h1.size == MONFS_BLOCK_SIZE && h1.target_block == blkA, "1. naplo-rekord: fejlec, sorszam, celblokk");
        bad += st_check(memcmp(data, a, 4096) == 0, "1. naplo-rekord: az adat megegyezik a blokk tartalmaval");
        bad += st_check(h2.magic == MONFS_JRNL_MAGIC && h2.sequence == seq0 + 1 && h2.type == J_BLOCK &&
                        h2.target_block == blkB, "2. naplo-rekord: fejlec, sorszam, celblokk");
        bad += st_check(hc.magic == MONFS_JRNL_MAGIC && hc.sequence == seq0 + 1 && hc.type == J_COMMIT,
                        "COMMIT-rekord a rekordok utan");
    }
    kfree(data);
    int hom = monfs_x_read(blkA, c) == 0 && memcmp(c, a, 4096) == 0 && monfs_x_read(blkB, c) == 0 && memcmp(c, b, 4096) == 0;
    bad += st_check(hom, "a vegleges helyen (checkpoint) a blokkok valtozatlanok");
    int sbok = monfs_x_read(0, c) == 0 && monfs_x_sb_csum_ok((const struct monfs_superblock *)c) &&
               ((const struct monfs_superblock *)c)->sequence == seq0 + 1;
    bad += st_check(sbok, "a lemezen levo superblock sorszama frissult, ellenorzoosszege jo");
    u32 fl2 = irq_lock();
    int no_pending = monfs_journal_replay() == 0;
    irq_unlock(fl2);
    bad += st_check(no_pending, "a visszajatszas nem talal fuggoben levo tranzakciot");
    kprintf(bad ? "Naplo-proba: %d HIBA\n" : "Naplo-proba: a naplo mukodik (minden lepes rendben)\n", bad);
    kfree(a); kfree(b); kfree(c);
    return bad ? 1 : 0;
}
