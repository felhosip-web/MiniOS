#include "kernel/monfs.h"
#include "drivers/bdev.h"
#include "kernel/diskmgr.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "kernel/bootlog.h"
#include "kernel/abi.h"
#include "lib/kprintf.h"
#include "lib/kstring.h"

extern void *memset(void *d, int c, u32 n);
extern void *memcpy(void *d, const void *s, u32 n);
extern int   memcmp(const void *a, const void *b, u32 n);

#define MONFS_MAX_OPEN     16
#define MONFS_DBL_MAX_SPAN (MONFS_PTRS_PER_BLK * MONFS_PTRS_PER_BLK)
#define TX_MAX_BLOCKS      12      /* egy tranzakcio legfeljebb ennyi kulonbozo metaadat-blokkot erinthet */
#define JREC_SIZE          ((u32)sizeof(struct monfs_jheader) + MONFS_BLOCK_SIZE)
#define MONFS_MIN_JOURNAL  13      /* TX_MAX_BLOCKS rekord + COMMIT elfer */

struct monfs_file {
    int  used;
    u32  ino;
    u32  pos;
    u16  type;
};

static int mounted = 0;
static struct monfs_superblock sb;
static struct monfs_file open_files[MONFS_MAX_OPEN];

static u8  blk_tmp[MONFS_BLOCK_SIZE];
static u8  blk_dir[MONFS_BLOCK_SIZE];
static u8  blk_data[MONFS_BLOCK_SIZE];      /* fajladat-puffer: nem keveredik a metaadat-pufferekkel */
static u8  io_scratch[MONFS_BLOCK_SIZE];
static u32 ptrs_l1[MONFS_PTRS_PER_BLK];
static u32 ptrs_l2[MONFS_PTRS_PER_BLK];

static int   jrnl_active = 0;
static u8    jrnl_saved_state = MONFS_STATE_CLEAN;  /* a tranzakcio elotti allapot */
static u32   jrnl_cur_seq = 0;
static u32   jrnl_write_off = 0;
static u8    jrnl_blk_buf[MONFS_BLOCK_SIZE];
static u8    jrnl_rec_buf[MONFS_BLOCK_SIZE];

/* A superblock 56..59 bajtja a checksum, 60..63 a tartalek. A kanonikus (v2) format
   csak a checksum-mezot hagyja ki (60..63 beleszamit), ezt IRJA minden uj verzió,
   igy a korabbi kernel/host tool is visszafele kompatibilis marad. A klaszikus
   (56..63-at kihagyó) formatot a csatolas/fscK csak OLVASSA, atallitaskor normalizalja. */
static u32 sb_checksum_v2(const struct monfs_superblock *s) {
    const u8 *p = (const u8 *)s;
    u32 sum = 0x12345678u;
    for (u32 i = 0; i < 56; i++) sum = (sum * 131u) ^ p[i];
    for (u32 i = 60; i < MONFS_BLOCK_SIZE; i++) sum = (sum * 131u) ^ p[i];
    return sum;
}
static u32 sb_checksum_classic(const struct monfs_superblock *s) {
    const u8 *p = (const u8 *)s;
    u32 sum = 0x12345678u;
    for (u32 i = 0; i < 56; i++) sum = (sum * 131u) ^ p[i];
    for (u32 i = 64; i < MONFS_BLOCK_SIZE; i++) sum = (sum * 131u) ^ p[i];
    return sum;
}
static int sb_checksum_ok(struct monfs_superblock *s) {
    u32 saved = s->checksum;
    s->checksum = 0;
    int ok = (saved == sb_checksum_v2(s) || saved == sb_checksum_classic(s));
    s->checksum = saved;
    return ok;
}

static int sb_write_flush(void) {
    sb.checksum = 0;
    sb.checksum = sb_checksum_v2(&sb);
    return bdev_write(0, &sb);
}

/* ---------- tranzakcios metaadat-reteg (write-ahead naplo) ----------
   Tranzakcio alatt a metaadat-blokkok (inode tabla, bitmap, konyvtar, mutato blokkok) csak a
   RAM-ban (tx_data) valtoznak. A commit ELOBB a naplot irja ki (rekordok + COMMIT), CSAK UTANA
   a vegleges helyukre (checkpoint). Ezert:
     - commit elott bekovetkezo hiba / aramkimaradas: a lemezen semmi sem valtozott (visszagorditas)
     - commit utan: a mount-kori replay befejezi a checkpointot (ujrajatszas, idempotens)
   A fajladat (nem metaadat) "ordered" modban megy: a commit elott, az uj (meg nem hivatkozott)
   blokkba kerul; felulirt blokk irasa nem atomi. */
static int  tx_overflow = 0;
static int  tx_count = 0;
static u32  tx_blk[TX_MAX_BLOCKS];
static u8   tx_data[TX_MAX_BLOCKS][MONFS_BLOCK_SIZE];

static int meta_read(u32 blk, void *buf) {
    if (jrnl_active) {
        for (int i = 0; i < tx_count; i++) {
            if (tx_blk[i] == blk) { memcpy(buf, tx_data[i], MONFS_BLOCK_SIZE); return 0; }
        }
    }
    return bdev_read(blk, buf);
}

static int meta_write(u32 blk, const void *buf) {
    if (!jrnl_active) return bdev_write(blk, buf);
    for (int i = 0; i < tx_count; i++) {
        if (tx_blk[i] == blk) { memcpy(tx_data[i], buf, MONFS_BLOCK_SIZE); return 0; }
    }
    if (tx_count >= TX_MAX_BLOCKS) { tx_overflow = 1; return -1; }
    tx_blk[tx_count] = blk;
    memcpy(tx_data[tx_count], buf, MONFS_BLOCK_SIZE);
    tx_count++;
    return 0;
}

static int read_inode(u32 ino, struct monfs_inode *out) {
    if (ino == 0 || ino >= sb.inode_count) return -1;
    u32 blk = sb.inode_start + (ino / MONFS_INODES_PER_BLK);
    u32 idx = ino % MONFS_INODES_PER_BLK;
    if (meta_read(blk, blk_tmp) != 0) return -1;
    struct monfs_inode *tab = (struct monfs_inode *)blk_tmp;
    *out = tab[idx];
    return 0;
}

static int write_inode(u32 ino, const struct monfs_inode *in) {
    if (ino == 0 || ino >= sb.inode_count) return -1;
    u32 blk = sb.inode_start + (ino / MONFS_INODES_PER_BLK);
    u32 idx = ino % MONFS_INODES_PER_BLK;
    if (meta_read(blk, blk_tmp) != 0) return -1;
    struct monfs_inode *tab = (struct monfs_inode *)blk_tmp;
    tab[idx] = *in;
    return meta_write(blk, blk_tmp);
}

static u32 jrnl_total_bytes(void) {
    return sb.journal_blocks * MONFS_BLOCK_SIZE;
}

static int jrnl_write_bytes(u32 offset, const void *src, u32 len) {
    u32 cap = jrnl_total_bytes();
    if (!cap || !src || offset + len > cap) return -1;
    const u8 *p = (const u8 *)src;
    u32 done = 0;

    while (done < len) {
        u32 abs_off = offset + done;
        u32 jblk    = sb.journal_start + (abs_off / MONFS_BLOCK_SIZE);
        u32 boff    = abs_off % MONFS_BLOCK_SIZE;
        u32 chunk   = MONFS_BLOCK_SIZE - boff;
        if (chunk > len - done) chunk = len - done;

        if (boff != 0 || chunk != MONFS_BLOCK_SIZE) {
            if (bdev_read(jblk, jrnl_blk_buf) != 0) return -1;
        }
        memcpy(jrnl_blk_buf + boff, p + done, chunk);
        if (bdev_write(jblk, jrnl_blk_buf) != 0) return -1;
        done += chunk;
    }
    return 0;
}

static int jrnl_read_bytes(u32 offset, void *dst, u32 len) {
    u32 cap = jrnl_total_bytes();
    if (!cap || !dst || offset + len > cap) return -1;
    u8 *p = (u8 *)dst;
    u32 done = 0;

    while (done < len) {
        u32 abs_off = offset + done;
        u32 jblk    = sb.journal_start + (abs_off / MONFS_BLOCK_SIZE);
        u32 boff    = abs_off % MONFS_BLOCK_SIZE;
        u32 chunk   = MONFS_BLOCK_SIZE - boff;
        if (chunk > len - done) chunk = len - done;

        if (bdev_read(jblk, jrnl_blk_buf) != 0) return -1;
        memcpy(p + done, jrnl_blk_buf + boff, chunk);
        done += chunk;
    }
    return 0;
}

void monfs_journal_begin(void) {
    if (!mounted || sb.journal_blocks == 0) return;
    tx_count = 0;
    tx_overflow = 0;
    jrnl_cur_seq = sb.sequence + 1u;
    jrnl_saved_state = sb.state;      /* abort ne torolje egy korabbi sikertelen replay PISZKOS jelzeset */
    jrnl_active = 1;
}

void monfs_journal_abort(void) {
    int was_active = jrnl_active;
    jrnl_active = 0;                  /* a RAM-beli valtoztatasok eldobasa: a lemez erintetlen */
    tx_count = 0;
    tx_overflow = 0;
    if (mounted && was_active) sb.state = jrnl_saved_state;
}

/* Egy teljes metaadat-blokk kepet kuldi a tranzakcioba (a tipus csak tajekoztato). */
int monfs_journal_log(u16 type, u32 target_block, const void *data, u16 size) {
    (void)type;
    if (!mounted || !jrnl_active || !data || size != MONFS_BLOCK_SIZE) return -1;
    return meta_write(target_block, data);
}

int monfs_journal_replay(void);

int monfs_journal_commit(void) {
    if (!mounted || !jrnl_active) return -1;
    if (tx_overflow) { monfs_journal_abort(); return -1; }
    if (tx_count == 0) { jrnl_active = 0; return 0; }

    u32 cap = jrnl_total_bytes();
    if ((u32)tx_count * JREC_SIZE + (u32)sizeof(struct monfs_jheader) > cap) {
        monfs_journal_abort();
        return -1;
    }

    /* 1. naplo: rekordok + COMMIT. Ha ez barhol elbukik, a lemez erintetlen -> visszagorditas. */
    sb.state = MONFS_STATE_DIRTY;     /* a tranzakcio folyamatban: fsinfo is ezt mutatja hiba eseten */
    u32 seq = jrnl_cur_seq;
    u32 off = 0;
    struct monfs_jheader hdr;
    hdr.magic = MONFS_JRNL_MAGIC;
    hdr.sequence = seq;
    hdr.type = J_BLOCK;
    hdr.size = MONFS_BLOCK_SIZE;
    for (int i = 0; i < tx_count; i++) {
        hdr.target_block = tx_blk[i];
        if (jrnl_write_bytes(off, &hdr, sizeof(hdr)) != 0 ||
            jrnl_write_bytes(off + (u32)sizeof(hdr), tx_data[i], MONFS_BLOCK_SIZE) != 0) {
            monfs_journal_abort();
            return -1;
        }
        off += JREC_SIZE;
    }
    hdr.type = J_COMMIT;
    hdr.size = 0;
    hdr.target_block = 0;
    if (jrnl_write_bytes(off, &hdr, sizeof(hdr)) != 0) {
        monfs_journal_abort();
        return -1;
    }

    /* 2. checkpoint: innentol a tranzakcio vegleges. Hiba eseten a replay befejezi. */
    jrnl_active = 0;
    int ok = 1;
    for (int i = 0; i < tx_count; i++) {
        if (bdev_write(tx_blk[i], tx_data[i]) != 0) ok = 0;
    }
    tx_count = 0;
    if (ok) {
        sb.sequence = seq;
        sb.state = MONFS_STATE_CLEAN;
        return sb_write_flush();
    }
    /* A checkpoint nem sikerult teljesen: a visszajatszas fejezi be, vagy PISZKOS marad. */
    return (monfs_journal_replay() >= 0) ? 0 : -1;
}

/* Mount-kor (es a replay paranccsal) hivando: ha a naploban van COMMIT-olt, de meg nem
   checkpointolt tranzakcio (sorszam = sb.sequence + 1), ujrajatssza. Commit nelkulit eldobja. */
int monfs_journal_replay(void) {
    if (!mounted || sb.journal_blocks == 0) return -1;
    u32 cap = jrnl_total_bytes();
    u32 want = sb.sequence + 1u;
    u32 off = 0, nrec = 0;
    int committed = 0;

    for (;;) {                                         /* 1. menet: van-e COMMIT? */
        struct monfs_jheader h;
        if (off + (u32)sizeof(h) > cap) break;
        if (jrnl_read_bytes(off, &h, sizeof(h)) != 0) return -1;
        if (h.magic != MONFS_JRNL_MAGIC || h.sequence != want) break;
        if (h.type == J_COMMIT) { committed = 1; break; }
        if (h.type != J_BLOCK || h.size != MONFS_BLOCK_SIZE) break;
        off += JREC_SIZE;
        nrec++;
    }
    if (!committed) return 0;

    off = 0;                                           /* 2. menet: ujrajatszas */
    for (u32 i = 0; i < nrec; i++) {
        struct monfs_jheader h;
        if (jrnl_read_bytes(off, &h, sizeof(h)) != 0) return -1;
        u32 t = h.target_block;
        if (t == 0 || t >= sb.total_blocks ||
            (t >= sb.journal_start && t < sb.journal_start + sb.journal_blocks)) {
            return -1;                                 /* serult naplo: nem irunk veletlen helyre */
        }
        if (jrnl_read_bytes(off + (u32)sizeof(h), jrnl_rec_buf, MONFS_BLOCK_SIZE) != 0) return -1;
        if (bdev_write(t, jrnl_rec_buf) != 0) return -1;
        off += JREC_SIZE;
    }

    sb.sequence = want;
    sb.state = MONFS_STATE_CLEAN;
    if (sb_write_flush() != 0) return -1;
    return (int)nrec;
}

static u32 blk_alloc(void) {
    for (u32 b_idx = 0; b_idx < sb.bitmap_blocks; b_idx++) {
        u32 bm_blk = sb.bitmap_start + b_idx;
        if (meta_read(bm_blk, blk_tmp) != 0) return 0;
        u32 *words = (u32 *)blk_tmp;
        for (u32 w = 0; w < MONFS_BLOCK_SIZE / 4; w++) {
            if (words[w] == 0xFFFFFFFFu) continue;
            for (u32 bit = 0; bit < 32; bit++) {
                if (!(words[w] & (1u << bit))) {
                    u32 blk_no = (b_idx * MONFS_BLOCK_SIZE * 8u) + (w * 32u) + bit;
                    if (blk_no < sb.data_start || blk_no >= sb.total_blocks) continue;
                    words[w] |= (1u << bit);
                    if (meta_write(bm_blk, blk_tmp) != 0) return 0;
                    return blk_no;
                }
            }
        }
    }
    return 0;
}

static int blk_free(u32 blk_no) {
    if (blk_no < sb.data_start || blk_no >= sb.total_blocks) return -1;
    u32 b_idx = blk_no / (MONFS_BLOCK_SIZE * 8u);
    u32 rem   = blk_no % (MONFS_BLOCK_SIZE * 8u);
    u32 w     = rem / 32u;
    u32 bit   = rem % 32u;

    if (b_idx >= sb.bitmap_blocks) return -1;
    u32 bm_blk = sb.bitmap_start + b_idx;
    if (meta_read(bm_blk, blk_tmp) != 0) return -1;
    ((u32 *)blk_tmp)[w] &= ~(1u << bit);
    if (meta_write(bm_blk, blk_tmp) != 0) return -1;
    bdev_release_block(blk_no);
    return 0;
}

static int bitmap_mark_range_used(u32 start_blk, u32 count) {
    for (u32 i = 0; i < count; i++) {
        u32 blk_no = start_blk + i;
        if (blk_no >= sb.total_blocks) return -1;
        u32 b_idx = blk_no / (MONFS_BLOCK_SIZE * 8u);
        u32 rem   = blk_no % (MONFS_BLOCK_SIZE * 8u);
        u32 w     = rem / 32u;
        u32 bit   = rem % 32u;
        if (meta_read(sb.bitmap_start + b_idx, blk_tmp) != 0) return -1;
        ((u32 *)blk_tmp)[w] |= (1u << bit);
        if (meta_write(sb.bitmap_start + b_idx, blk_tmp) != 0) return -1;
    }
    return 0;
}

static u32 alloc_zeroed_blk(int is_meta) {
    u32 blk = blk_alloc();
    if (!blk) return 0;
    memset(io_scratch, 0, MONFS_BLOCK_SIZE);
    /* metaadat (mutato-, konyvtarblokk): tranzakcioban; fajladat: kozvetlenul (ordered mod) */
    if ((is_meta ? meta_write(blk, io_scratch) : bdev_write(blk, io_scratch)) != 0) {
        blk_free(blk);
        return 0;
    }
    return blk;
}

static int read_ptr_block(u32 blk, u32 *dst) {
    if (!blk) return -1;
    if (meta_read(blk, io_scratch) != 0) return -1;
    memcpy(dst, io_scratch, MONFS_BLOCK_SIZE);
    return 0;
}

static int write_ptr_block(u32 blk, const u32 *src) {
    if (!blk) return -1;
    memcpy(io_scratch, src, MONFS_BLOCK_SIZE);
    return meta_write(blk, io_scratch);
}

static u32 resolve_direct(struct monfs_inode *in, u32 lbn, int alloc) {
    if (lbn >= MONFS_DIRECT) return 0;
    if (in->direct[lbn] != 0) return in->direct[lbn];
    if (!alloc) return 0;
    u32 blk = alloc_zeroed_blk(in->mode == MONFS_TYPE_DIR);
    if (!blk) return 0;
    in->direct[lbn] = blk;
    in->blocks++;
    return blk;
}

static u32 resolve_double_indirect(struct monfs_inode *in, u32 rel_lbn, int alloc) {
    if (rel_lbn >= MONFS_DBL_MAX_SPAN) return 0;
    u32 p1 = rel_lbn / MONFS_PTRS_PER_BLK;
    u32 p2 = rel_lbn % MONFS_PTRS_PER_BLK;

    if (in->double_indirect == 0) {
        if (!alloc) return 0;
        u32 dind = alloc_zeroed_blk(1);
        if (!dind) return 0;
        in->double_indirect = dind;
        in->blocks++;
        memset(ptrs_l1, 0, sizeof(ptrs_l1));
    } else {
        if (read_ptr_block(in->double_indirect, ptrs_l1) != 0) return 0;
    }

    if (ptrs_l1[p1] == 0) {
        if (!alloc) return 0;
        u32 l2_blk = alloc_zeroed_blk(1);
        if (!l2_blk) return 0;
        ptrs_l1[p1] = l2_blk;
        in->blocks++;
        if (write_ptr_block(in->double_indirect, ptrs_l1) != 0) return 0;
        memset(ptrs_l2, 0, sizeof(ptrs_l2));
    } else {
        if (read_ptr_block(ptrs_l1[p1], ptrs_l2) != 0) return 0;
    }

    if (ptrs_l2[p2] != 0) return ptrs_l2[p2];
    if (!alloc) return 0;

    u32 data_blk = alloc_zeroed_blk(in->mode == MONFS_TYPE_DIR);
    if (!data_blk) return 0;
    ptrs_l2[p2] = data_blk;
    in->blocks++;
    if (write_ptr_block(ptrs_l1[p1], ptrs_l2) != 0) return 0;
    return data_blk;
}

static u32 monfs_map_block(struct monfs_inode *in, u32 lbn, int alloc) {
    if (!in) return 0;
    if (lbn < MONFS_DIRECT) return resolve_direct(in, lbn, alloc);
    return resolve_double_indirect(in, lbn - MONFS_DIRECT, alloc);
}

static u32 inode_alloc(u16 type) {
    for (u32 ino = 1; ino < sb.inode_count; ino++) {
        struct monfs_inode in;
        if (read_inode(ino, &in) != 0) return 0;
        if (in.mode == MONFS_TYPE_FREE) {
            u32 gen = in.generation + 1;
            memset(&in, 0, sizeof(in));
            in.mode = type;
            in.links = 1;
            in.generation = gen;
            if (write_inode(ino, &in) != 0) return 0;
            return ino;
        }
    }
    return 0;
}

static void free_double_indirect(struct monfs_inode *in) {
    if (!in->double_indirect) return;
    if (read_ptr_block(in->double_indirect, ptrs_l1) == 0) {
        for (u32 p1 = 0; p1 < MONFS_PTRS_PER_BLK; p1++) {
            if (!ptrs_l1[p1]) continue;
            if (read_ptr_block(ptrs_l1[p1], ptrs_l2) == 0) {
                for (u32 p2 = 0; p2 < MONFS_PTRS_PER_BLK; p2++) {
                    if (ptrs_l2[p2]) blk_free(ptrs_l2[p2]);
                }
            }
            blk_free(ptrs_l1[p1]);
        }
    }
    blk_free(in->double_indirect);
    in->double_indirect = 0;
}

static int inode_free(u32 ino) {
    struct monfs_inode in;
    if (read_inode(ino, &in) != 0) return -1;
    for (u32 i = 0; i < MONFS_DIRECT; i++) {
        if (in.direct[i]) {
            blk_free(in.direct[i]);
            in.direct[i] = 0;
        }
    }
    free_double_indirect(&in);
    u32 gen = in.generation + 1;
    memset(&in, 0, sizeof(in));
    in.mode = MONFS_TYPE_FREE;
    in.generation = gen;
    return write_inode(ino, &in);
}

static u32 dir_get_block(u32 dir_ino, struct monfs_inode *dir, u32 blk_idx, int alloc_missing) {
    u32 old_size = dir->size, old_blocks = dir->blocks;
    u32 b = monfs_map_block(dir, blk_idx, alloc_missing);
    if (!b) return 0;
    u32 min_size = (blk_idx + 1u) * MONFS_BLOCK_SIZE;
    if (dir->size < min_size) dir->size = min_size;
    if (dir->size != old_size || dir->blocks != old_blocks) {
        if (write_inode(dir_ino, dir) != 0) return 0;
    }
    return b;
}

static u32 dir_lookup_in(u32 dir_ino, const char *name, u8 *out_type) {
    struct monfs_inode dir;
    if (read_inode(dir_ino, &dir) != 0 || dir.mode != MONFS_TYPE_DIR) return 0;

    u32 nlen = 0;
    while (name[nlen]) nlen++;
    if (nlen == 0 || nlen > MONFS_NAME_MAX) return 0;

    u32 num_blks = (dir.size + MONFS_BLOCK_SIZE - 1u) / MONFS_BLOCK_SIZE;
    for (u32 bi = 0; bi < num_blks; bi++) {
        u32 dblk = dir_get_block(dir_ino, &dir, bi, 0);
        if (!dblk) continue;
        if (meta_read(dblk, blk_dir) != 0) return 0;
        struct monfs_dirent *ents = (struct monfs_dirent *)blk_dir;
        for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++) {
            if (ents[i].inode != 0 && ents[i].name_len == nlen &&
                memcmp(ents[i].name, name, nlen) == 0) {
                if (out_type) *out_type = ents[i].type;
                return ents[i].inode;
            }
        }
    }
    return 0;
}

static int dir_add_entry_in(u32 dir_ino, const char *name, u32 child_ino, u8 type) {
    struct monfs_inode dir;
    if (read_inode(dir_ino, &dir) != 0 || dir.mode != MONFS_TYPE_DIR) return -E_IO;

    u32 nlen = 0;
    while (name[nlen]) nlen++;
    if (nlen == 0 || nlen > MONFS_NAME_MAX) return -E_INVAL;

    u32 num_blks = (dir.size + MONFS_BLOCK_SIZE - 1u) / MONFS_BLOCK_SIZE;
    for (u32 bi = 0; bi < num_blks; bi++) {
        u32 dblk = dir_get_block(dir_ino, &dir, bi, 0);
        if (!dblk) continue;
        if (meta_read(dblk, blk_dir) != 0) return -E_IO;
        struct monfs_dirent *ents = (struct monfs_dirent *)blk_dir;
        for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++) {
            /* Duplikatum ellen: az fsck is ezt a fuggvenyt hasznalja javitasokhoz. */
            if (ents[i].inode != 0 && ents[i].name_len == nlen &&
                memcmp(ents[i].name, name, nlen) == 0) return -E_EXIST;
            if (ents[i].inode == 0) {
                memset(&ents[i], 0, sizeof(ents[i]));
                ents[i].inode = child_ino;
                ents[i].type = type;
                ents[i].name_len = (u8)nlen;
                memcpy(ents[i].name, name, nlen);
                if (meta_write(dblk, blk_dir) != 0) return -E_IO;
                return 0;
            }
        }
    }

    u32 dblk = dir_get_block(dir_ino, &dir, num_blks, 1);
    if (!dblk) return -E_NOMEM;
    if (meta_read(dblk, blk_dir) != 0) return -E_IO;
    struct monfs_dirent *ents = (struct monfs_dirent *)blk_dir;
    memset(&ents[0], 0, sizeof(ents[0]));
    ents[0].inode = child_ino;
    ents[0].type = type;
    ents[0].name_len = (u8)nlen;
    memcpy(ents[0].name, name, nlen);
    if (meta_write(dblk, blk_dir) != 0) return -E_IO;
    return 0;
}

static int resolve_path(const char *path, u32 *out_parent, u32 *out_ino,
                        u8 *out_type, char *out_last) {
    if (!path || !*path) return -E_INVAL;
    u32 cur = sb.root_inode;
    u8 cur_type = MONFS_TYPE_DIR;
    const char *p = path;

    for (;;) {
        while (*p == '/') p++;
        if (*p == 0) {
            if (out_parent) *out_parent = cur;
            if (out_ino)    *out_ino = cur;
            if (out_type)   *out_type = cur_type;
            if (out_last)   out_last[0] = 0;
            return 0;
        }

        char seg[MONFS_NAME_MAX + 1];
        u32 len = 0;
        while (*p && *p != '/') {
            if (len >= MONFS_NAME_MAX) return -E_NAMETOOLONG;
            seg[len++] = *p++;
        }
        seg[len] = 0;

        const char *q = p;
        while (*q == '/') q++;
        int is_last = (*q == 0);

        if (is_last) {
            u8 found_type = 0;
            u32 found_ino = dir_lookup_in(cur, seg, &found_type);
            if (out_parent) *out_parent = cur;
            if (out_ino)    *out_ino = found_ino;
            if (out_type)   *out_type = found_ino ? found_type : 0;
            if (out_last)   memcpy(out_last, seg, len + 1);
            return 0;
        }

        if (cur_type != MONFS_TYPE_DIR) return -E_NOENT;
        u8 next_type = 0;
        u32 next_ino = dir_lookup_in(cur, seg, &next_type);
        if (!next_ino) return -E_NOENT;
        if (next_type != MONFS_TYPE_DIR) return -E_INVAL;
        cur = next_ino;
        cur_type = next_type;
    }
}

int monfs_format(u32 journal_blocks, u32 inode_blocks) {
    u32 f = irq_lock();
    u32 total = bdev_block_count();
    if (total < 16 || journal_blocks < MONFS_MIN_JOURNAL || inode_blocks == 0) {
        irq_unlock(f);
        return -1;
    }

    u32 bits_per_blk = MONFS_BLOCK_SIZE * 8u;
    u32 bm_blocks = (total + bits_per_blk - 1u) / bits_per_blk;
    if (bm_blocks == 0) bm_blocks = 1;

    u32 j_start  = 1;
    u32 i_start  = j_start + journal_blocks;
    u32 bm_start = i_start + inode_blocks;
    u32 d_start  = bm_start + bm_blocks;

    if (d_start <= bm_start || d_start >= total ||
        (u64)bm_blocks * MONFS_BLOCK_SIZE * 8u < total) {
        irq_unlock(f);
        return -1;
    }

    /* Formazas kozben ne legyen aktiv csatolas / tranzakcio: a superblock kiirasaval
       lesz a lemez egyetlen atallasi pontja (aramkimaradas elotte: regi FS, utana: uj FS). */
    mounted = 0;
    monfs_journal_abort();
    memset(open_files, 0, sizeof(open_files));
    jrnl_write_off = 0;
    jrnl_cur_seq = 0;

    memset(&sb, 0, sizeof(sb));
    sb.magic          = MONFS_MAGIC;
    sb.version        = MONFS_VERSION;
    sb.block_size     = MONFS_BLOCK_SIZE;
    sb.total_blocks   = total;
    sb.journal_start  = j_start;
    sb.journal_blocks = journal_blocks;
    sb.inode_start    = i_start;
    sb.inode_blocks   = inode_blocks;
    sb.inode_count    = inode_blocks * MONFS_INODES_PER_BLK;
    sb.bitmap_start   = bm_start;
    sb.bitmap_blocks  = bm_blocks;
    sb.data_start     = d_start;
    sb.root_inode     = 1;
    sb.sequence       = 0;
    sb.state          = MONFS_STATE_CLEAN;

    memset(blk_tmp, 0, MONFS_BLOCK_SIZE);
    for (u32 b = 1; b < d_start; b++) {
        if (bdev_write(b, blk_tmp) != 0) { sb.magic = 0; irq_unlock(f); return -1; }
    }

    /* Elobb a bitterkep es a gyoker, es LEGVEGUL a superblock: igy egy felbeszakadt
       formazas nem hagy hasznalhatonak tuno, de ures bitterkeppel rendelkezo lemezt. */
    if (bitmap_mark_range_used(0, d_start) != 0) { sb.magic = 0; irq_unlock(f); return -1; }

    u32 root = inode_alloc(MONFS_TYPE_DIR);
    if (root != sb.root_inode) { sb.magic = 0; irq_unlock(f); return -1; }
    if (dir_add_entry_in(root, ".", root, MONFS_TYPE_DIR) != 0 ||
        dir_add_entry_in(root, "..", root, MONFS_TYPE_DIR) != 0 ||
        sb_write_flush() != 0) {
        sb.magic = 0;
        irq_unlock(f);
        return -1;
    }

    mounted = 1;
    irq_unlock(f);
    return 0;
}

int monfs_mount(void) {
    u32 f = irq_lock();
    struct monfs_superblock tmp_sb;
    if (bdev_read(0, &tmp_sb) != 0) { irq_unlock(f); return -1; }

    int csum_ok = sb_checksum_ok(&tmp_sb);

    /* A checksum nem ved a belsoleg konzisztens, de ertelmetlen geometria ellen: minden
       tartomanyt ellenorizzunk, mielott barmely blokkra irnank. */
    u32 dev_blks = bdev_block_count();
    int geom_ok =
        tmp_sb.magic == MONFS_MAGIC &&
        tmp_sb.version == MONFS_VERSION &&
        tmp_sb.block_size == MONFS_BLOCK_SIZE &&
        tmp_sb.total_blocks > 0 && tmp_sb.total_blocks <= dev_blks &&
        tmp_sb.journal_blocks >= MONFS_MIN_JOURNAL &&
        tmp_sb.inode_blocks > 0 && tmp_sb.bitmap_blocks > 0 &&
        tmp_sb.journal_start == 1 &&
        tmp_sb.inode_start == tmp_sb.journal_start + tmp_sb.journal_blocks &&
        tmp_sb.bitmap_start == tmp_sb.inode_start + tmp_sb.inode_blocks &&
        tmp_sb.data_start == tmp_sb.bitmap_start + tmp_sb.bitmap_blocks &&
        tmp_sb.data_start < tmp_sb.total_blocks &&
        tmp_sb.root_inode != 0 && tmp_sb.root_inode < tmp_sb.inode_count &&
        (u64)tmp_sb.bitmap_blocks * MONFS_BLOCK_SIZE * 8u >= tmp_sb.total_blocks;

    if (!csum_ok || !geom_ok) {
        /* Ures / formazatlan lemezen nincs magyarazni valo; felismerheto MonFS serulesnel viszont szoljunk. */
        if (tmp_sb.magic == MONFS_MAGIC)
            bootlog_warn("monfs", "serult superblock (checksum %s, geometria %s)",
                         csum_ok ? "jo" : "hibas", geom_ok ? "jo" : "hibas");
        irq_unlock(f);
        return -1;
    }

    sb = tmp_sb;
    memset(open_files, 0, sizeof(open_files));
    monfs_journal_abort();
    jrnl_write_off = 0;
    mounted = 1;

    /* Commitolt, de nem checkpointolt tranzakcio befejezese. Sikertelen replay eseten is
       csatolva marad, hogy a 'fsck auto' javithassa a naplot. */
    int rr = monfs_journal_replay();
    if (rr > 0) {
        bootlog_warn("monfs", "elozo leallitas utan a naplo visszajatszotta a fuggoben levo tranzakciot (%u rekord)",
                     (u32)rr);
    } else if (rr < 0) {
        sb.state = MONFS_STATE_DIRTY;
        bootlog_warn("monfs", "naplo-visszajatszas sikertelen; futtass 'fsck auto'-t az adatok ellenorzesere");
    }

    irq_unlock(f);
    return 0;
}

void monfs_unmount(void) {
    u32 f = irq_lock();
    if (mounted) {
        sb.state = MONFS_STATE_CLEAN;
        sb_write_flush();
        mounted = 0;
    }
    irq_unlock(f);
}

void monfs_info(void) {
    if (!mounted) {
        kprintf("MO_NFS nincs csatolva.\n");
        return;
    }
    kprintf("MO_NFS v%u (blokk: %u B, osszesen: %u blokk / %u MB, foglalt keret: %u)\n",
            sb.version, sb.block_size, sb.total_blocks,
            sb.total_blocks / 256u, bdev_allocated_blocks());
    kprintf("  Allapot:    %s (seq: %u)%s\n",
            sb.state == MONFS_STATE_CLEAN ? "TISZTA" : "PISZKOS", sb.sequence,
            sb.state == MONFS_STATE_CLEAN ? "" : "  - futtass 'fsck auto'-t");
    kprintf("  Superblock: 0\n");
    kprintf("  Journal:    %u..%u (%u blokk)\n",
            sb.journal_start, sb.journal_start + sb.journal_blocks - 1, sb.journal_blocks);
    kprintf("  Inode tab:  %u..%u (%u inode, %u blokk)\n",
            sb.inode_start, sb.inode_start + sb.inode_blocks - 1,
            sb.inode_count, sb.inode_blocks);
    kprintf("  Bitmap:     %u..%u (%u blokk)\n",
            sb.bitmap_start, sb.bitmap_start + sb.bitmap_blocks - 1, sb.bitmap_blocks);
    kprintf("  Adatok:     %u..%u\n", sb.data_start, sb.total_blocks - 1);
}

int monfs_fsck(void) {
    u32 f = irq_lock();
    if (!mounted) { irq_unlock(f); return -1; }
    struct monfs_inode root;
    if (read_inode(sb.root_inode, &root) != 0 || root.mode != MONFS_TYPE_DIR) {
        irq_unlock(f);
        return -1;
    }
    if (dir_lookup_in(sb.root_inode, ".", 0) != sb.root_inode ||
        dir_lookup_in(sb.root_inode, "..", 0) != sb.root_inode) {
        irq_unlock(f);
        return -2;
    }
    irq_unlock(f);
    return 0;
}

/* Minden nyilvanos muvelet negativ errno-val ter vissza hibanal (-1 is negativ, igy a regi
   '< 0' vizsgalatok valtozatlanul mukodnek), hogy a syscall rtemes hibakodot adhasson tovabb.
   A kozos statikus munkapufferek (blk_tmp, blk_dir, blk_data, io_scratch, ptrs_*) miatt
   MINDEN utvonalat irq_lock ved: a syscall preempcio engedelyezve fut. */
int monfs_create(const char *path, u16 mode) {
    if (!path) return -E_INVAL;
    u16 typ = mode ? mode : MONFS_TYPE_FILE;
    if (typ != MONFS_TYPE_FILE && typ != MONFS_TYPE_DIR) return -E_INVAL;

    u32 f = irq_lock();
    if (!mounted) { irq_unlock(f); return -E_INVAL; }
    u32 parent = 0, existing = 0;
    char name[MONFS_NAME_MAX + 1];
    int pr = resolve_path(path, &parent, &existing, 0, name);
    if (pr != 0) { irq_unlock(f); return pr; }
    if (!name[0]) { irq_unlock(f); return -E_INVAL; }
    if (existing != 0) { irq_unlock(f); return -E_EXIST; }

    monfs_journal_begin();

    u32 ino = inode_alloc(typ);
    if (!ino) { monfs_journal_abort(); irq_unlock(f); return -E_NOMEM; }

    int rc = 0;
    if (typ == MONFS_TYPE_DIR) {
        rc = dir_add_entry_in(ino, ".", ino, MONFS_TYPE_DIR);
        if (rc == 0) rc = dir_add_entry_in(ino, "..", parent, MONFS_TYPE_DIR);
    }
    if (rc == 0) rc = dir_add_entry_in(parent, name, ino, (u8)typ);
    if (rc != 0) goto fail;

    if (monfs_journal_commit() != 0) { irq_unlock(f); return -E_IO; }
    irq_unlock(f);
    return (int)ino;

fail:
    monfs_journal_abort();               /* semmi sem keruelt a lemezre */
    irq_unlock(f);
    return rc;
}

int monfs_mkdir(const char *path) {
    return monfs_create(path, MONFS_TYPE_DIR);
}

int monfs_open(const char *path) {
    if (!path) return -E_INVAL;
    u32 f = irq_lock();
    if (!mounted) { irq_unlock(f); return -E_INVAL; }
    u32 ino = 0;
    u8 typ = 0;
    int rc = resolve_path(path, 0, &ino, &typ, 0);
    if (rc != 0) { irq_unlock(f); return rc; }
    if (!ino) { irq_unlock(f); return -E_NOENT; }
    for (int i = 0; i < MONFS_MAX_OPEN; i++) {
        if (!open_files[i].used) {
            open_files[i].used = 1;
            open_files[i].ino  = ino;
            open_files[i].pos  = 0;
            open_files[i].type = typ;
            irq_unlock(f);
            return i;
        }
    }
    irq_unlock(f);
    return -E_MFILE;
}

int monfs_close(int fd) {
    if (fd < 0 || fd >= MONFS_MAX_OPEN) return -E_BADF;
    u32 f = irq_lock();
    if (!open_files[fd].used) { irq_unlock(f); return -E_BADF; }
    open_files[fd].used = 0;
    irq_unlock(f);
    return 0;
}

int monfs_read(int fd, void *buf, u32 count) {
    if (fd < 0 || fd >= MONFS_MAX_OPEN || !buf) return -E_INVAL;
    u32 fl = irq_lock();
    if (!mounted || !open_files[fd].used) { irq_unlock(fl); return -E_INVAL; }
    struct monfs_file *file = &open_files[fd];
    struct monfs_inode in;
    if (read_inode(file->ino, &in) != 0) { irq_unlock(fl); return -E_IO; }
    if (file->type == MONFS_TYPE_DIR) { irq_unlock(fl); return -E_ISDIR; }
    if (file->pos >= in.size) { irq_unlock(fl); return 0; }
    if (count > in.size - file->pos) count = in.size - file->pos;

    u32 done = 0;
    u8 *dst = (u8 *)buf;
    while (done < count) {
        u32 lbn   = file->pos / MONFS_BLOCK_SIZE;
        u32 off   = file->pos % MONFS_BLOCK_SIZE;
        u32 chunk = MONFS_BLOCK_SIZE - off;
        if (chunk > count - done) chunk = count - done;

        u32 pblk = monfs_map_block(&in, lbn, 0);
        if (!pblk) break;
        if (bdev_read(pblk, blk_data) != 0) { irq_unlock(fl); return -E_IO; }
        memcpy(dst + done, blk_data + off, chunk);
        file->pos += chunk;
        done += chunk;
    }
    irq_unlock(fl);
    return (int)done;
}

int monfs_write(int fd, const void *buf, u32 count) {
    if (fd < 0 || fd >= MONFS_MAX_OPEN || !buf) return -E_INVAL;
    u32 fl = irq_lock();
    if (!mounted || !open_files[fd].used) { irq_unlock(fl); return -E_INVAL; }
    struct monfs_file *file = &open_files[fd];
    if (file->type != MONFS_TYPE_FILE) { irq_unlock(fl); return -E_ISDIR; }

    const u8 *src = (const u8 *)buf;
    u32 done = 0;

    /* Blokkonkent egy tranzakcio: az adat a (meg nem hivatkozott) blokkba megy, a metaadat
       (bitmap, mutatok, inode) pedig naplozva. Igy nem lesz tul nagy a tranzakcio. */
    while (done < count) {
        u32 pos   = file->pos;
        u32 lbn   = pos / MONFS_BLOCK_SIZE;
        u32 off   = pos % MONFS_BLOCK_SIZE;
        u32 chunk = MONFS_BLOCK_SIZE - off;
        if (chunk > count - done) chunk = count - done;
        if (chunk > 0xFFFFFFFFu - pos) break;          /* 32 bites fajlméret határa */

        monfs_journal_begin();
        struct monfs_inode in;
        if (read_inode(file->ino, &in) != 0) { monfs_journal_abort(); break; }

        u32 pblk = monfs_map_block(&in, lbn, 1);
        if (!pblk) { monfs_journal_abort(); break; }

        if (off != 0 || chunk != MONFS_BLOCK_SIZE) {
            if (bdev_read(pblk, blk_data) != 0) { monfs_journal_abort(); break; }
        }
        memcpy(blk_data + off, src + done, chunk);
        if (bdev_write(pblk, blk_data) != 0) { monfs_journal_abort(); break; }

        if (pos + chunk > in.size) in.size = pos + chunk;
        if (write_inode(file->ino, &in) != 0) { monfs_journal_abort(); break; }
        if (monfs_journal_commit() != 0) break;

        file->pos = pos + chunk;
        done += chunk;
    }
    irq_unlock(fl);
    /* Reszleges irasnal a tenylegesen kiirt bajtszamot adjuk vissza (POSIX), nem -1. */
    return (done == 0 && count > 0) ? -E_IO : (int)done;
}

/* Egy fajl tartalmat egyetlen tranzakcioban cserel ki: az uj adatblokkok elobb
   kiirodnak (ordered mod), majd az uj inode es a konyvtarbejegy valtasa naplozva
   tortenik. Hiba eseten a regi fajl erintetlen marad; a regi inode csak a sikeres
   commit UTAN szabadul fel. Konyvtart nem cserel (-E_ISDIR), nyitott fajlt nem
   tapint (-E_PERM). */
int monfs_replace_file(const char *path, const void *buf, u32 count) {
    if (!path || (!buf && count)) return -E_INVAL;
    u32 f = irq_lock();
    if (!mounted) { irq_unlock(f); return -E_INVAL; }
    u32 parent = 0, target_ino = 0;
    u8 target_type = 0;
    char name[MONFS_NAME_MAX + 1];
    int rc = resolve_path(path, &parent, &target_ino, &target_type, name);
    if (rc != 0) { irq_unlock(f); return rc; }
    if (!name[0]) { irq_unlock(f); return -E_INVAL; }
    if (target_ino == sb.root_inode) { irq_unlock(f); return -E_PERM; }
    if (target_type == MONFS_TYPE_DIR) { irq_unlock(f); return -E_ISDIR; }
    for (int i = 0; i < MONFS_MAX_OPEN; i++) {
        if (open_files[i].used && open_files[i].ino == target_ino) {
            irq_unlock(f);
            return -E_PERM;
        }
    }

    monfs_journal_begin();
    u32 ino = inode_alloc(MONFS_TYPE_FILE);
    if (!ino) { monfs_journal_abort(); irq_unlock(f); return -E_NOMEM; }

    struct monfs_inode in;
    int err = -E_IO;
    if (read_inode(ino, &in) != 0) goto fail;
    const u8 *src = (const u8 *)buf;
    u32 done = 0;
    while (done < count) {
        u32 lbn   = done / MONFS_BLOCK_SIZE;
        u32 off   = done % MONFS_BLOCK_SIZE;
        u32 chunk = MONFS_BLOCK_SIZE - off;
        if (chunk > count - done) chunk = count - done;

        u32 pblk = monfs_map_block(&in, lbn, 1);
        if (!pblk) { err = -E_NOMEM; goto fail; }
        if (off != 0 || chunk != MONFS_BLOCK_SIZE) {
            if (bdev_read(pblk, blk_data) != 0) goto fail;
        }
        memset(blk_data + off + chunk, 0, MONFS_BLOCK_SIZE - off - chunk);
        memcpy(blk_data + off, src + done, chunk);
        if (bdev_write(pblk, blk_data) != 0) goto fail;
        done += chunk;
    }
    in.size = count;
    if (write_inode(ino, &in) != 0) goto fail;

    /* A konyvtarbejegy atirasa (vagy hianyzo fajlnal uj bejegyzes) csak az adat
       sikeres kiirasa UTAN kovetkezhet. */
    struct monfs_inode dir;
    if (read_inode(parent, &dir) != 0) goto fail;
    u32 nlen = 0;
    while (name[nlen]) nlen++;
    int found = 0;
    u32 num_blks = (dir.size + MONFS_BLOCK_SIZE - 1u) / MONFS_BLOCK_SIZE;
    if (target_ino) {
        for (u32 bi = 0; bi < num_blks && !found; bi++) {
            u32 dblk = dir_get_block(parent, &dir, bi, 0);
            if (!dblk) continue;
            if (meta_read(dblk, blk_dir) != 0) goto fail;
            struct monfs_dirent *ents = (struct monfs_dirent *)blk_dir;
            for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++) {
                if (ents[i].inode == target_ino && ents[i].name_len == nlen &&
                    memcmp(ents[i].name, name, nlen) == 0) {
                    ents[i].inode = ino;
                    ents[i].type  = MONFS_TYPE_FILE;
                    if (meta_write(dblk, blk_dir) != 0) goto fail;
                    found = 1;
                    break;
                }
            }
        }
    }
    if (!found) {
        rc = dir_add_entry_in(parent, name, ino, MONFS_TYPE_FILE);
        if (rc != 0) { err = rc; goto fail; }
    }
    if (monfs_journal_commit() != 0) { irq_unlock(f); return -E_IO; }

    /* Csak a vegleges csere utan szabaditsuk fel a regi inode-ot es blokkjait. */
    if (target_ino) {
        monfs_journal_begin();
        if (inode_free(target_ino) != 0 || monfs_journal_commit() != 0)
            monfs_journal_abort();      /* legfeljebb felszabaditatlan blokk marad */
    }
    irq_unlock(f);
    return (int)count;

fail:
    monfs_journal_abort();
    irq_unlock(f);
    return err;
}

int monfs_readdir(int fd, struct monfs_dirent *out) {
    if (fd < 0 || fd >= MONFS_MAX_OPEN || !out) return -E_INVAL;
    u32 fl = irq_lock();
    if (!mounted || !open_files[fd].used) { irq_unlock(fl); return -E_INVAL; }
    struct monfs_file *file = &open_files[fd];
    if (file->type != MONFS_TYPE_DIR) { irq_unlock(fl); return -E_ISDIR; }

    struct monfs_inode dir;
    if (read_inode(file->ino, &dir) != 0) { irq_unlock(fl); return -E_IO; }
    u32 total_slots = (dir.size / MONFS_BLOCK_SIZE) * MONFS_DIRENTS_PER_BLK;

    while (file->pos < total_slots) {
        u32 slot = file->pos++;
        u32 bi = slot / MONFS_DIRENTS_PER_BLK;
        u32 ei = slot % MONFS_DIRENTS_PER_BLK;
        u32 dblk = dir_get_block(file->ino, &dir, bi, 0);
        if (!dblk) continue;
        if (meta_read(dblk, blk_dir) != 0) { irq_unlock(fl); return -E_IO; }
        struct monfs_dirent *ents = (struct monfs_dirent *)blk_dir;
        if (ents[ei].inode != 0) {
            *out = ents[ei];
            irq_unlock(fl);
            return 1;
        }
    }
    irq_unlock(fl);
    return 0;
}

int monfs_unlink(const char *path) {
    if (!path) return -E_INVAL;
    u32 f = irq_lock();
    if (!mounted) { irq_unlock(f); return -E_INVAL; }
    u32 parent = 0, target_ino = 0;
    u8 target_type = 0;
    char name[MONFS_NAME_MAX + 1];
    int rc = resolve_path(path, &parent, &target_ino, &target_type, name);
    if (rc != 0) { irq_unlock(f); return rc; }
    if (target_ino == sb.root_inode) { irq_unlock(f); return -E_PERM; }
    if (!name[0] || !target_ino) { irq_unlock(f); return -E_NOENT; }

    /* Nyitott fajl/konyvtar inode-jat nem szabad felszabaditani: a nyitott fd
       ezutan a torolt blokkokat olvasna (use-after-free). */
    for (int i = 0; i < MONFS_MAX_OPEN; i++) {
        if (open_files[i].used && open_files[i].ino == target_ino) {
            irq_unlock(f);
            return -E_PERM;
        }
    }

    if (target_type == MONFS_TYPE_DIR) {
        struct monfs_inode tdir;
        if (read_inode(target_ino, &tdir) == 0) {
            u32 nblks = (tdir.size + MONFS_BLOCK_SIZE - 1u) / MONFS_BLOCK_SIZE;
            for (u32 bi = 0; bi < nblks; bi++) {
                u32 b = dir_get_block(target_ino, &tdir, bi, 0);
                if (!b || meta_read(b, blk_dir) != 0) continue;
                struct monfs_dirent *ents = (struct monfs_dirent *)blk_dir;
                for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++) {
                    if (ents[i].inode != 0) {
                        int is_dot = (ents[i].name_len == 1 && ents[i].name[0] == '.');
                        int is_dotdot = (ents[i].name_len == 2 &&
                                         ents[i].name[0] == '.' && ents[i].name[1] == '.');
                        if (!is_dot && !is_dotdot) {
                            irq_unlock(f);
                            return -E_PERM;                 /* nem ures konyvtar */
                        }
                    }
                }
            }
        }
    }

    struct monfs_inode dir;
    if (read_inode(parent, &dir) != 0) { irq_unlock(f); return -E_IO; }
    u32 nlen = 0;
    while (name[nlen]) nlen++;

    u32 num_blks = (dir.size + MONFS_BLOCK_SIZE - 1u) / MONFS_BLOCK_SIZE;
    for (u32 bi = 0; bi < num_blks; bi++) {
        u32 dblk = dir_get_block(parent, &dir, bi, 0);
        if (!dblk) continue;
        if (meta_read(dblk, blk_dir) != 0) { irq_unlock(f); return -E_IO; }
        struct monfs_dirent *ents = (struct monfs_dirent *)blk_dir;
        for (u32 i = 0; i < MONFS_DIRENTS_PER_BLK; i++) {
            if (ents[i].inode == target_ino && ents[i].name_len == nlen &&
                memcmp(ents[i].name, name, nlen) == 0) {
                monfs_journal_begin();
                ents[i].inode = 0;
                if (meta_write(dblk, blk_dir) != 0 || inode_free(target_ino) != 0) {
                    monfs_journal_abort();
                    irq_unlock(f);
                    return -E_IO;
                }
                int rc = monfs_journal_commit();
                irq_unlock(f);
                return rc == 0 ? 0 : -E_IO;
            }
        }
    }

    irq_unlock(f);
    return -E_NOENT;
}

/* ---------- fsck API: belso muveletek a monfsck.c szamara ----------
   A javitasok ugyanazt a tranzakcios retegat hasznaljak, mint a rendes muveletek:
   monfs_journal_begin() -> monfs_x_*() -> monfs_journal_commit(). */
int  monfs_x_mounted(void)                        { return mounted; }
const struct monfs_superblock *monfs_x_sb(void)   { return &sb; }
u32  monfs_x_open_count(void) {
    u32 n = 0;
    for (int i = 0; i < MONFS_MAX_OPEN; i++) if (open_files[i].used) n++;
    return n;
}
int  monfs_x_read(u32 blk, void *buf)             { return meta_read(blk, buf); }
int  monfs_x_write(u32 blk, const void *buf)      { return meta_write(blk, buf); }
int  monfs_x_inode_read(u32 ino, struct monfs_inode *out)        { return read_inode(ino, out); }
int  monfs_x_inode_write(u32 ino, const struct monfs_inode *in)  { return write_inode(ino, in); }
u32  monfs_x_blk_alloc(void)                      { return blk_alloc(); }
int  monfs_x_dir_add(u32 dir, const char *name, u32 child, u8 type) { return dir_add_entry_in(dir, name, child, type); }
int  monfs_x_sb_flush(void)                       { return sb_write_flush(); }
int  monfs_x_sb_csum_ok(const struct monfs_superblock *d) {
    static struct monfs_superblock tmp;           /* 4 KB: nem a veremre */
    memcpy(&tmp, d, sizeof(tmp));
    return sb_checksum_ok(&tmp);
}

/* sikeres teljes fsck-javitas utan a korbabb PISZKOS allapot torlese es mentese */
int  monfs_x_clear_dirty(void) {
    u32 f = irq_lock();
    int r = 0;
    if (mounted && sb.state != MONFS_STATE_CLEAN) {
        sb.state = MONFS_STATE_CLEAN;
        r = sb_write_flush();
    }
    irq_unlock(f);
    return r;
}

static void monfs_modul_init(void) {
    u32 total = bdev_block_count();
    if (total < 64) {
        bootlog_warn("monfs", "tul kicsi blokktar (%u blokk), kihagyva", total);
        return;
    }

    if (monfs_mount() == 0) {
        (void)diskmgr_load_config();
        bootlog_ok("monfs", "meglevo MO_NFS csatolva (allapot: %s, seq: %u)",
                   sb.state == MONFS_STATE_CLEAN ? "TISZTA" : "PISZKOS", sb.sequence);
        if (sb.state != MONFS_STATE_CLEAN)
            bootlog_warn("monfs", "a fajlrendszer piszkos allapotban maradt; futtass 'fsck auto'-t");
        return;
    }

    u32 jblks = 32u;
    u32 iblks = 8u;
    if (monfs_format(jblks, iblks) == 0) {
        bootlog_ok("monfs", "uj MO_NFS formazva es csatolva (%u journal, %u inode blokk)",
                   jblks, iblks);
    } else {
        bootlog_warn("monfs", "hiba a MO_NFS inicializalasakor");
    }
}

MODULE(4, "monfs", "MO_NFS fajlrendszer", monfs_modul_init);
