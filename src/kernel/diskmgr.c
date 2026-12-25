#include "kernel/diskmgr.h"
#include "drivers/ata.h"
#include "kernel/pmm.h"
#include "kernel/monfs.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "kernel/bootlog.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

extern void *memset(void *d, int c, u32 n);
extern void *memcpy(void *d, const void *s, u32 n);

#define SECTORS_PER_4K       8u
#define MAX_RAM_4K_BLOCKS    262144u
#define PTRS_PER_FRAME       (FRAME_SIZE / sizeof(u32))
#define MAX_RAM_IDX_FRAMES   (MAX_RAM_4K_BLOCKS / PTRS_PER_FRAME)

struct mbr_part_raw {
    u8  boot_flag;
    u8  chs_start[3];
    u8  part_type;
    u8  chs_end[3];
    u32 lba_start;
    u32 lba_len;
} __attribute__((packed));

static struct disk_entry disks[DISKMGR_MAX_DISKS];
static int disk_total = 0;

static int active_disk = -1;
static int active_part = 0;

static u32 *ram_idx_frames[MAX_RAM_IDX_FRAMES];
static u32  ram_idx_frame_count = 0;
static u32  ram_total_4k = 0;

static u8 sec_buf[ATA_SECTOR_SIZE];

static void copy_str(char *dst, const char *src, u32 max_len) {
    u32 i = 0;
    if (src) {
        while (src[i] && i + 1 < max_len) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

static void append_str(char *dst, int max_len, const char *src) {
    int i = 0;
    while (dst[i]) i++;
    while (*src && i + 1 < max_len) dst[i++] = *src++;
    dst[i] = 0;
}

static int probe_monfs_at_lba(const struct disk_entry *d, u32 start_lba, u32 sec_count) {
    if (!d || d->backend != DISK_BE_ATA || sec_count < SECTORS_PER_4K) return 0;
    u8 b0[4096];
    for (u32 s = 0; s < SECTORS_PER_4K; s++) {
        if (ata_read_sectors(d->ata_idx, start_lba + s, 1, b0 + s * ATA_SECTOR_SIZE) != 0)
            return 0;
    }
    const struct monfs_superblock *sb = (const struct monfs_superblock *)b0;
    return (sb->magic == MONFS_MAGIC && sb->block_size == 4096) ? 1 : 0;
}

static void scan_mbr_partitions(struct disk_entry *d) {
    d->part_count = 0;
    for (int i = 0; i < DISKMGR_MAX_PARTS; i++) d->parts[i].active = 0;

    if (d->backend != DISK_BE_ATA || d->total_sectors == 0) return;
    if (ata_read_sectors(d->ata_idx, 0, 1, sec_buf) != 0) return;
    if (sec_buf[510] != 0x55 || sec_buf[511] != 0xAA) return;

    const struct mbr_part_raw *raw = (const struct mbr_part_raw *)(sec_buf + 0x1BE);
    for (int i = 0; i < DISKMGR_MAX_PARTS; i++) {
        if (raw[i].part_type == 0 || raw[i].lba_len == 0) continue;
        struct disk_part_info *p = &d->parts[d->part_count];
        p->active = 1;
        p->part_index = (u8)(i + 1);
        p->sys_id = raw[i].part_type;
        p->start_lba = raw[i].lba_start;
        p->sector_count = raw[i].lba_len;

        if (probe_monfs_at_lba(d, p->start_lba, p->sector_count)) {
            copy_str(p->fs_name, "MO_NFS", sizeof(p->fs_name));
        } else {
            copy_str(p->fs_name, "URES/RAW", sizeof(p->fs_name));
        }
        d->part_count++;
    }
}

static int init_ram_backend(u32 blocks_4k) {
    if (blocks_4k == 0 || blocks_4k > MAX_RAM_4K_BLOCKS) return -1;
    ram_idx_frame_count = (blocks_4k + PTRS_PER_FRAME - 1u) / PTRS_PER_FRAME;
    for (u32 i = 0; i < ram_idx_frame_count; i++) {
        u32 f = pmm_alloc();
        if (!f) {
            for (u32 k = 0; k < i; k++) {
                pmm_free((u32)ram_idx_frames[k]);
                ram_idx_frames[k] = 0;
            }
            ram_idx_frame_count = 0;
            return -1;
        }
        memset((void *)f, 0, FRAME_SIZE);
        ram_idx_frames[i] = (u32 *)f;
    }
    ram_total_4k = blocks_4k;
    return 0;
}

static u32 *ram_slot_ptr(u32 blk_4k, int alloc_idx) {
    u32 idx_i = blk_4k / PTRS_PER_FRAME;
    u32 sub_i = blk_4k % PTRS_PER_FRAME;
    if (idx_i >= ram_idx_frame_count) return 0;
    if (!ram_idx_frames[idx_i]) {
        if (!alloc_idx) return 0;
        u32 f = pmm_alloc();
        if (!f) return 0;
        memset((void *)f, 0, FRAME_SIZE);
        ram_idx_frames[idx_i] = (u32 *)f;
    }
    return &ram_idx_frames[idx_i][sub_i];
}

static void format_disk_id(char *buf, int sorszam) {
    buf[0] = 'l'; buf[1] = 'e'; buf[2] = 'm'; buf[3] = 'e'; buf[4] = 'z';
    if (sorszam >= 10) {
        buf[5] = (char)('0' + (sorszam / 10));
        buf[6] = (char)('0' + (sorszam % 10));
        buf[7] = 0;
    } else {
        buf[5] = (char)('0' + sorszam);
        buf[6] = 0;
    }
}

void diskmgr_init(void) {
    memset(disks, 0, sizeof(disks));
    disk_total = 0;
    active_disk = -1;
    active_part = 0;

    for (int i = 0; i < 4 && disk_total < DISKMGR_MAX_DISKS; i++) {
        const struct ata_dev *ad = ata_get_dev(i);
        if (!ad || !ad->present) continue;

        struct disk_entry *d = &disks[disk_total];
        d->used = 1;
        format_disk_id(d->id_name, disk_total + 1);
        d->alias[0] = 0;
        d->backend = DISK_BE_ATA;
        d->ata_idx = i;
        d->total_sectors = ad->sectors_28;
        copy_str(d->model, ad->model, sizeof(d->model));

        if (probe_monfs_at_lba(d, 0, d->total_sectors)) {
            copy_str(d->fs_name, "MO_NFS", sizeof(d->fs_name));
        } else {
            copy_str(d->fs_name, "URES/RAW", sizeof(d->fs_name));
        }

        scan_mbr_partitions(d);
        bootlog_ok("disk", "%s (ATA%d: %s, %u MB, %d particio)",
                   d->id_name, d->ata_idx, d->model,
                   d->total_sectors / 2048u, d->part_count);
        disk_total++;
    }

    if (disk_total < DISKMGR_MAX_DISKS) {
        u32 free_f = pmm_free_count();
        u32 reserve_f = 2048u;
        u32 avail_f = (free_f > reserve_f) ? (free_f - reserve_f) : 64u;
        u32 ram_4k = avail_f > MAX_RAM_4K_BLOCKS ? MAX_RAM_4K_BLOCKS : avail_f;

        if (init_ram_backend(ram_4k) == 0) {
            struct disk_entry *d = &disks[disk_total];
            d->used = 1;
            format_disk_id(d->id_name, disk_total + 1);
            copy_str(d->alias, "ram", sizeof(d->alias));
            d->backend = DISK_BE_RAM;
            d->ata_idx = -1;
            d->total_sectors = ram_4k * SECTORS_PER_4K;
            copy_str(d->model, "PMM Dinamikus RAM-Disk", sizeof(d->model));
            copy_str(d->fs_name, "URES/RAW", sizeof(d->fs_name));
            d->part_count = 0;

            bootlog_ok("disk", "%s (RAM-disk, alias: %s, %u MB)",
                       d->id_name, d->alias, (ram_4k * 4u) / 1024u);
            disk_total++;
        }
    }

    if (disk_total > 0) {
        diskmgr_attach_blockdev(0, 0);
    }
}

int diskmgr_count(void) { return disk_total; }

const struct disk_entry *diskmgr_get(int idx) {
    if (idx < 0 || idx >= disk_total || !disks[idx].used) return 0;
    return &disks[idx];
}

int diskmgr_find(const char *id_or_alias) {
    if (!id_or_alias || !*id_or_alias) return -1;
    for (int i = 0; i < disk_total; i++) {
        if (!disks[i].used) continue;
        if (streq(disks[i].id_name, id_or_alias)) return i;
        if (disks[i].alias[0] && streq(disks[i].alias, id_or_alias)) return i;
    }
    return -1;
}

int diskmgr_resolve_target(const char *target, int *out_disk_idx, int *out_part_no) {
    if (!target || !*target) return -1;

    int direct_d = diskmgr_find(target);
    if (direct_d >= 0) {
        if (out_disk_idx) *out_disk_idx = direct_d;
        if (out_part_no)  *out_part_no = 0;
        return 0;
    }

    int len = 0;
    while (target[len]) len++;
    for (int p_pos = 1; p_pos < len - 1; p_pos++) {
        if ((target[p_pos] == 'p' || target[p_pos] == 'P') &&
            target[p_pos + 1] >= '1' && target[p_pos + 1] <= '4' &&
            target[p_pos + 2] == 0) {
            char base[DISKMGR_NAME_LEN];
            if (p_pos >= (int)sizeof(base)) return -1;
            for (int k = 0; k < p_pos; k++) base[k] = target[k];
            base[p_pos] = 0;

            int d_idx = diskmgr_find(base);
            int p_no  = target[p_pos + 1] - '0';
            if (d_idx >= 0 && p_no >= 1 && p_no <= disks[d_idx].part_count &&
                disks[d_idx].parts[p_no - 1].active) {
                if (out_disk_idx) *out_disk_idx = d_idx;
                if (out_part_no)  *out_part_no = p_no;
                return 0;
            }
        }
    }

    return -1;
}

int diskmgr_set_alias(const char *id_or_alias, const char *alias) {
    int idx = diskmgr_find(id_or_alias);
    if (idx < 0) return -1;
    copy_str(disks[idx].alias, alias ? alias : "", sizeof(disks[idx].alias));
    return 0;
}

int diskmgr_refresh_fs_info(int disk_idx) {
    if (disk_idx < 0 || disk_idx >= disk_total || !disks[disk_idx].used) return -1;
    struct disk_entry *d = &disks[disk_idx];

    if (d->backend == DISK_BE_ATA) {
        if (probe_monfs_at_lba(d, 0, d->total_sectors)) {
            copy_str(d->fs_name, "MO_NFS", sizeof(d->fs_name));
        } else {
            copy_str(d->fs_name, "URES/RAW", sizeof(d->fs_name));
        }
        scan_mbr_partitions(d);
    } else {
        u8 b0[4096];
        if (diskmgr_bdev_read_4k(0, b0) == 0) {
            const struct monfs_superblock *sb = (const struct monfs_superblock *)b0;
            if (sb->magic == MONFS_MAGIC && sb->block_size == 4096) {
                copy_str(d->fs_name, "MO_NFS", sizeof(d->fs_name));
            } else {
                copy_str(d->fs_name, "URES/RAW", sizeof(d->fs_name));
            }
        }
    }
    return 0;
}

int diskmgr_save_config(const char *auto_mount_target) {
    char buf[512];
    buf[0] = 0;

    int cnt = diskmgr_count();
    for (int i = 0; i < cnt; i++) {
        const struct disk_entry *d = diskmgr_get(i);
        if (!d || !d->used || !d->alias[0]) continue;
        append_str(buf, sizeof(buf), d->id_name);
        append_str(buf, sizeof(buf), "=");
        append_str(buf, sizeof(buf), d->alias);
        append_str(buf, sizeof(buf), "\n");
    }

    if (auto_mount_target && auto_mount_target[0]) {
        append_str(buf, sizeof(buf), "auto_mount=");
        append_str(buf, sizeof(buf), auto_mount_target);
        append_str(buf, sizeof(buf), "\n");
    }

    (void)monfs_mkdir("/etc");
    (void)monfs_unlink("/etc/disk.cfg");
    int ino = monfs_create("/etc/disk.cfg", MONFS_TYPE_FILE);
    if (ino < 0) return -1;

    int fd = monfs_open("/etc/disk.cfg");
    if (fd < 0) return -1;

    u32 len = 0;
    while (buf[len]) len++;
    int w = monfs_write(fd, buf, len);
    monfs_close(fd);
    return (w == (int)len) ? 0 : -1;
}

int diskmgr_load_config(void) {
    int fd = monfs_open("/etc/disk.cfg");
    if (fd < 0) return -1;

    char buf[512];
    int r = monfs_read(fd, buf, sizeof(buf) - 1);
    monfs_close(fd);
    if (r <= 0) return -1;
    buf[r] = 0;

    char auto_target[32];
    auto_target[0] = 0;

    char *p = buf;
    while (*p) {
        char line[96];
        int li = 0;
        while (*p && *p != '\n' && li < (int)sizeof(line) - 1) {
            if (*p != '\r') line[li++] = *p;
            p++;
        }
        if (*p == '\n') p++;
        line[li] = 0;
        if (!line[0] || line[0] == '#') continue;

        char *eq = line;
        while (*eq && *eq != '=') eq++;
        if (*eq != '=') continue;
        *eq = 0;
        const char *key = line;
        const char *val = eq + 1;

        if (streq(key, "auto_mount")) {
            int k = 0;
            while (val[k] && k < (int)sizeof(auto_target) - 1) {
                auto_target[k] = val[k];
                k++;
            }
            auto_target[k] = 0;
        } else {
            diskmgr_set_alias(key, val);
        }
    }

    if (auto_target[0]) {
        int d_idx = -1, p_no = 0;
        if (diskmgr_resolve_target(auto_target, &d_idx, &p_no) == 0) {
            if (diskmgr_attach_blockdev(d_idx, p_no) == 0) {
                (void)monfs_mount();
            }
        }
    }
    return 0;
}

int diskmgr_attach_blockdev(int disk_idx, int part_no) {
    if (disk_idx < 0 || disk_idx >= disk_total || !disks[disk_idx].used) return -1;
    const struct disk_entry *d = &disks[disk_idx];
    if (part_no < 0 || part_no > d->part_count) return -1;
    if (part_no > 0 && !d->parts[part_no - 1].active) return -1;

    u32 f = irq_lock();
    active_disk = disk_idx;
    active_part = part_no;
    irq_unlock(f);
    return 0;
}

int diskmgr_active_disk(void) { return active_disk; }
int diskmgr_active_part(void) { return active_part; }

static u32 active_start_lba(void) {
    if (active_disk < 0 || active_disk >= disk_total) return 0;
    const struct disk_entry *d = &disks[active_disk];
    if (active_part > 0 && active_part <= d->part_count && d->parts[active_part - 1].active) {
        return d->parts[active_part - 1].start_lba;
    }
    return 0;
}

static u32 active_sector_count(void) {
    if (active_disk < 0 || active_disk >= disk_total) return 0;
    const struct disk_entry *d = &disks[active_disk];
    if (active_part > 0 && active_part <= d->part_count && d->parts[active_part - 1].active) {
        return d->parts[active_part - 1].sector_count;
    }
    return d->total_sectors;
}

u32 diskmgr_active_blocks_4k(void) {
    return active_sector_count() / SECTORS_PER_4K;
}

int diskmgr_bdev_read_4k(u32 blk_4k, void *buf) {
    if (!buf || active_disk < 0 || active_disk >= disk_total) return -1;
    const struct disk_entry *d = &disks[active_disk];
    u32 total_4k = diskmgr_active_blocks_4k();
    if (blk_4k >= total_4k) return -1;

    if (d->backend == DISK_BE_ATA) {
        u32 lba = active_start_lba() + blk_4k * SECTORS_PER_4K;
        u8 *dst = (u8 *)buf;
        for (u32 s = 0; s < SECTORS_PER_4K; s++) {
            if (ata_read_sectors(d->ata_idx, lba + s, 1, dst + s * ATA_SECTOR_SIZE) != 0)
                return -1;
        }
        return 0;
    } else {
        u32 f = irq_lock();
        u32 *slot = ram_slot_ptr(blk_4k, 0);
        if (!slot || *slot == 0) {
            memset(buf, 0, 4096);
            irq_unlock(f);
            return 0;
        }
        memcpy(buf, (const void *)(*slot), 4096);
        irq_unlock(f);
        return 0;
    }
}

int diskmgr_bdev_write_4k(u32 blk_4k, const void *buf) {
    if (!buf || active_disk < 0 || active_disk >= disk_total) return -1;
    const struct disk_entry *d = &disks[active_disk];
    u32 total_4k = diskmgr_active_blocks_4k();
    if (blk_4k >= total_4k) return -1;

    if (d->backend == DISK_BE_ATA) {
        u32 lba = active_start_lba() + blk_4k * SECTORS_PER_4K;
        const u8 *src = (const u8 *)buf;
        for (u32 s = 0; s < SECTORS_PER_4K; s++) {
            if (ata_write_sectors(d->ata_idx, lba + s, 1, src + s * ATA_SECTOR_SIZE) != 0)
                return -1;
        }
        return 0;
    } else {
        u32 f = irq_lock();
        u32 *slot = ram_slot_ptr(blk_4k, 1);
        if (!slot) { irq_unlock(f); return -1; }
        if (*slot == 0) {
            u32 frame = pmm_alloc();
            if (!frame) { irq_unlock(f); return -1; }
            *slot = frame;
        }
        memcpy((void *)(*slot), buf, 4096);
        irq_unlock(f);
        return 0;
    }
}

MODULE(4, "diskmgr", "Lemez-, particio- es alias-kezelo", diskmgr_init);
