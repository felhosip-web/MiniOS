#ifndef MONFSCK_H
#define MONFSCK_H
#include "kernel/types.h"

/* MonFS fsck: a teljes konyvtarfat (tetszoleges melyseg) es az osszes metaadatot ellenorzi,
   a hibakat utvonallal egyutt jelzi, javitasi lehetosegeket kinal, es a javitasokat
   naplozott tranzakciokban (atomian) vegzi. */
enum { FSCK_CHECK = 0, FSCK_ASK = 1, FSCK_AUTO = 2 };
#define FSCK_JOURNAL_ONLY 0x10          /* a modhoz VAGY-olva: csak a naplot ellenorzi (gyors) */

enum fsck_kind {
    FK_SB_CSUM = 0, FK_SB_GEOM, FK_ROOT_BAD, FK_INODE_MODE, FK_INODE_FIELD,
    FK_PTR_RANGE, FK_XLINK, FK_BLOCKS_COUNT, FK_LINKS, FK_DIR_SIZE, FK_FILE_SIZE,
    FK_DOT_BAD, FK_DOTDOT_BAD, FK_DIRENT_DANGLING, FK_DIRENT_TYPE, FK_DIRENT_NAME,
    FK_DIRENT_DUPNAME, FK_DIRENT_DUPREF, FK_ORPHAN, FK_BITMAP,
    FK_JRNL_SIZE, FK_JRNL_IO, FK_JRNL_PENDING, FK_JRNL_CORRUPT, FK_JRNL_SEQ,   /* naplo (journal) hibak */
    FK_COUNT
};

struct fsck_result {
    u32 dirs, files;        /* hasznalatban levo konyvtarak / fajlok */
    u32 blocks_used;        /* hivatkozott adat- es mutatoblokkok */
    u32 found;              /* az elso ellenorzesnel talalt hibak */
    u32 fixed;              /* javitva */
    u32 skipped;            /* a felhasznalo kihagyta / a javitas sikertelen */
    u32 unfixable;          /* nem javithato automatikusan */
    u32 remaining;          /* a vegso ellenorzesnel megmaradt hibak */
    u32 rounds;             /* ellenorzesi korok */
    u32 kinds[FK_COUNT];    /* az elso kor hibai tipusonkent */
};

/* 0: tiszta (vagy minden javitva), 1: maradt hiba, negativ: nem futtathato */
int monfsck_run(int mode, struct fsck_result *res);

/* A naplo eles proba-tranzakcioval: egy valtozatlan tartalmu commit vegigmegy a teljes
   write-ahead uton (naplo -> checkpoint -> sorszam), majd a lemezen ellenorzi az eredmenyt.
   0: minden rendben, 1: hiba, negativ: nem futtathato. */
int monfsck_journal_selftest(void);
#endif
