#ifndef MONFS_H
#define MONFS_H

#include "kernel/types.h"

#define MONFS_MAGIC         0x4D4F4E46u
#define MONFS_JRNL_MAGIC    0x4A524E4Cu
#define MONFS_VERSION       1
#define MONFS_BLOCK_SIZE    4096

#define MONFS_DIRECT        8
#define MONFS_NAME_MAX      28
#define MONFS_PTRS_PER_BLK  (MONFS_BLOCK_SIZE / sizeof(u32))

#define MONFS_TYPE_FREE     0
#define MONFS_TYPE_FILE     1
#define MONFS_TYPE_DIR      2

#define MONFS_STATE_CLEAN   0
#define MONFS_STATE_DIRTY   1

struct monfs_superblock {
    u32  magic;
    u16  version;
    u16  block_size;
    u32  total_blocks;
    u32  journal_start;
    u32  journal_blocks;
    u32  inode_start;
    u32  inode_blocks;
    u32  inode_count;
    u32  bitmap_start;
    u32  bitmap_blocks;
    u32  data_start;
    u32  root_inode;
    u32  sequence;
    u8   state;
    u8   reserved[3];
    u32  checksum;
    u32  reserved2;
    u8   pad[MONFS_BLOCK_SIZE - 64];
} __attribute__((packed));

struct monfs_inode {
    u16  mode;
    u16  links;
    u32  size;
    u32  blocks;
    u32  direct[MONFS_DIRECT];
    u32  indirect;
    u32  double_indirect;
    u32  ctime;
    u32  mtime;
    u32  generation;
    u32  reserved[16];
} __attribute__((packed));

struct monfs_dirent {
    u32  inode;
    u8   type;
    u8   name_len;
    u16  reserved;
    char name[MONFS_NAME_MAX];
} __attribute__((packed));

#define MONFS_INODES_PER_BLK  (MONFS_BLOCK_SIZE / sizeof(struct monfs_inode))
#define MONFS_DIRENTS_PER_BLK (MONFS_BLOCK_SIZE / sizeof(struct monfs_dirent))

enum monfs_jtype {
    J_INODE  = 1,
    J_BITMAP = 2,
    J_DIR    = 3,
    J_COMMIT = 4,
    J_REVOKE = 5,
    J_BLOCK  = 6      /* teljes metaadat-blokk kepe (a write-ahead naplo rekordja) */
};

struct monfs_jheader {
    u32  magic;
    u32  sequence;
    u16  type;
    u16  size;
    u32  target_block;
} __attribute__((packed));

_Static_assert(sizeof(struct monfs_superblock) == MONFS_BLOCK_SIZE, "superblock != 4096");
_Static_assert(sizeof(struct monfs_inode)      == 128,              "inode != 128");
_Static_assert(sizeof(struct monfs_dirent)     == 36,               "dirent != 36");
_Static_assert(sizeof(struct monfs_jheader)    == 16,               "jheader != 16");

int  monfs_format(u32 journal_blocks, u32 inode_blocks);
int  monfs_mount(void);
void monfs_unmount(void);
void monfs_info(void);
int  monfs_fsck(void);

int  monfs_create(const char *path, u16 mode);
int  monfs_open(const char *path);
int  monfs_read(int fd, void *buf, u32 count);
int  monfs_write(int fd, const void *buf, u32 count);
int  monfs_replace_file(const char *path, const void *buf, u32 count);
int  monfs_close(int fd);
int  monfs_unlink(const char *path);
int  monfs_mkdir(const char *path);
int  monfs_readdir(int fd, struct monfs_dirent *out);

void monfs_journal_begin(void);
void monfs_journal_abort(void);
int  monfs_journal_log(u16 type, u32 target_block, const void *data, u16 size);
int  monfs_journal_commit(void);
int  monfs_journal_replay(void);

/* ---- fsck API (monfsck.c) ---- */
int  monfs_x_mounted(void);
const struct monfs_superblock *monfs_x_sb(void);
u32  monfs_x_open_count(void);
int  monfs_x_read(u32 blk, void *buf);
int  monfs_x_write(u32 blk, const void *buf);
int  monfs_x_inode_read(u32 ino, struct monfs_inode *out);
int  monfs_x_inode_write(u32 ino, const struct monfs_inode *in);
u32  monfs_x_blk_alloc(void);
int  monfs_x_dir_add(u32 dir, const char *name, u32 child, u8 type);
int  monfs_x_sb_flush(void);
int  monfs_x_sb_csum_ok(const struct monfs_superblock *d);
int  monfs_x_clear_dirty(void);

#endif
