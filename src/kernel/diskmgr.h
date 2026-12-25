#ifndef DISKMGR_H
#define DISKMGR_H

#include "kernel/types.h"

#define DISKMGR_MAX_DISKS  8
#define DISKMGR_MAX_PARTS  4
#define DISKMGR_ALIAS_LEN  16
#define DISKMGR_NAME_LEN   16

enum disk_backend_type {
    DISK_BE_ATA = 1,
    DISK_BE_RAM = 2
};

struct disk_part_info {
    int  active;
    u8   part_index;
    u8   sys_id;
    u32  start_lba;
    u32  sector_count;
    char fs_name[16];
};

struct disk_entry {
    int  used;
    char id_name[DISKMGR_NAME_LEN];
    char alias[DISKMGR_ALIAS_LEN];
    enum disk_backend_type backend;
    int  ata_idx;
    u32  total_sectors;
    char model[41];
    char fs_name[16];
    int  part_count;
    struct disk_part_info parts[DISKMGR_MAX_PARTS];
};

void diskmgr_init(void);
int  diskmgr_count(void);
const struct disk_entry *diskmgr_get(int idx);
int  diskmgr_find(const char *id_or_alias);
int  diskmgr_resolve_target(const char *target, int *out_disk_idx, int *out_part_no);
int  diskmgr_set_alias(const char *id_or_alias, const char *alias);
int  diskmgr_refresh_fs_info(int disk_idx);

int  diskmgr_save_config(const char *auto_mount_target);
int  diskmgr_load_config(void);

int  diskmgr_attach_blockdev(int disk_idx, int part_no);
int  diskmgr_active_disk(void);
int  diskmgr_active_part(void);
u32  diskmgr_active_blocks_4k(void);
int  diskmgr_bdev_read_4k(u32 blk_4k, void *buf);
int  diskmgr_bdev_write_4k(u32 blk_4k, const void *buf);

#endif
