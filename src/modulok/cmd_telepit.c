#include "kernel/kit.h"
#include "kernel/diskmgr.h"
#include "kernel/monfs.h"
#include "kernel/mem.h"
#include "drivers/ata.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

extern void *memcpy(void *d, const void *s, u32 n);
extern void *memset(void *d, int c, u32 n);

static u8 stage1_buf[512];
static u8 stage2_buf[1024];
#define KERNEL_BUF_SIZE (512 * 1024)   /* a kupacbol foglaljuk: a .bss-be tett 512 KB a veremre es a VGA teruletre nyult */
static u8 mbr_old[512];
static u8 sec_tmp[512];

static int read_whole_file(const char *path, u8 *dst, u32 max_bytes, u32 *out_size) {
    int fd = monfs_open(path);
    if (fd < 0) return -1;
    u32 total = 0;
    while (total < max_bytes) {
        int r = monfs_read(fd, dst + total, max_bytes - total);
        if (r < 0) { monfs_close(fd); return -1; }
        if (r == 0) break;
        total += (u32)r;
    }
    monfs_close(fd);
    if (out_size) *out_size = total;
    return 0;
}

static void telepit_run(const char *arg, u8 *kernel_buf) {
    char target[32];
    int i = 0;
    while (*arg == ' ') arg++;
    while (*arg && *arg != ' ' && i < (int)sizeof(target) - 1) target[i++] = *arg++;
    target[i] = 0;

    int d_idx = target[0] ? diskmgr_find(target) : diskmgr_active_disk();
    const struct disk_entry *d = diskmgr_get(d_idx);
    if (!d || d->backend != DISK_BE_ATA) {
        kprintf("Hasznalat: telepit <fizikai_lemez>  (pl. telepit lemez1)\n");
        return;
    }

    u32 s1_sz = 0, s2_sz = 0, k_sz = 0;
    if (read_whole_file("/boot/stage1.bin", stage1_buf, sizeof(stage1_buf), &s1_sz) != 0 || s1_sz != 512) {
        kprintf("Hiba: /boot/stage1.bin nem olvashato vagy nem 512 bajtos.\n");
        return;
    }
    if (read_whole_file("/boot/stage2.bin", stage2_buf, sizeof(stage2_buf), &s2_sz) != 0 || s2_sz == 0) {
        kprintf("Hiba: /boot/stage2.bin nem olvashato.\n");
        return;
    }
    if (read_whole_file("/boot/kernel.bin", kernel_buf, KERNEL_BUF_SIZE, &k_sz) != 0 || k_sz == 0) {
        kprintf("Hiba: /boot/kernel.bin nem olvashato.\n");
        return;
    }

    u32 k_sectors = (k_sz + 511u) / 512u;
    u32 first_part_lba = 2048u;
    for (int p = 0; p < d->part_count; p++) {
        if (d->parts[p].active && d->parts[p].start_lba > 0 && d->parts[p].start_lba < first_part_lba) {
            first_part_lba = d->parts[p].start_lba;
        }
    }
    if (3u + k_sectors >= first_part_lba) {
        kprintf("Hiba: a kernel (%u szektor) tul nagy az LBA 3..%u helyre.\n",
                k_sectors, first_part_lba - 1u);
        return;
    }

    if (ata_read_sectors(d->ata_idx, 0, 1, mbr_old) != 0) {
        kprintf("Hiba: LBA 0 olvasasa sikertelen.\n");
        return;
    }
    if (mbr_old[510] == 0x55 && mbr_old[511] == 0xAA) {
        memcpy(stage1_buf + 0x1BE, mbr_old + 0x1BE, 64);
    }
    stage1_buf[510] = 0x55;
    stage1_buf[511] = 0xAA;

    if (ata_write_sectors(d->ata_idx, 0, 1, stage1_buf) != 0) {
        kprintf("Hiba: boot szektor (LBA 0) irasa sikertelen.\n");
        return;
    }

    u32 s2_sectors = (s2_sz + 511u) / 512u;
    for (u32 s = 0; s < s2_sectors; s++) {
        memset(sec_tmp, 0, sizeof(sec_tmp));
        u32 off = s * 512u;
        u32 chunk = (s2_sz - off < 512u) ? (s2_sz - off) : 512u;
        memcpy(sec_tmp, stage2_buf + off, chunk);
        if (ata_write_sectors(d->ata_idx, 1u + s, 1, sec_tmp) != 0) {
            kprintf("Hiba: stage2 (LBA %u) irasa sikertelen.\n", 1u + s);
            return;
        }
    }

    for (u32 s = 0; s < k_sectors; s++) {
        memset(sec_tmp, 0, sizeof(sec_tmp));
        u32 off = s * 512u;
        u32 chunk = (k_sz - off < 512u) ? (k_sz - off) : 512u;
        memcpy(sec_tmp, kernel_buf + off, chunk);
        if (ata_write_sectors(d->ata_idx, 3u + s, 1, sec_tmp) != 0) {
            kprintf("Hiba: kernel (LBA %u) irasa sikertelen.\n", 3u + s);
            return;
        }
    }

    kprintf("Telepitve: %s (MBR particiok megorizve, kernel: %u szektor)\n",
            d->id_name, k_sectors);
}
static void cmd_telepit(const char *arg) {
    u8 *kernel_buf = kmalloc(KERNEL_BUF_SIZE);
    if (!kernel_buf) {
        kprintf("Hiba: nincs eleg szabad kupac a kernel-pufferhez (512 KB).\n");
        return;
    }
    telepit_run(arg, kernel_buf);
    kfree(kernel_buf);
}
COMMAND("telepit", "<lemez>", "MiniOS boot es kernel telepitese lemezre", cmd_telepit);
