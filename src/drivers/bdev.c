#include "drivers/bdev.h"
#include "kernel/diskmgr.h"
#include "kernel/kit.h"
#include "kernel/bootlog.h"

int bdev_init_ramdisk(u32 block_count) {
    (void)block_count;
    return diskmgr_active_disk() >= 0 ? 0 : -1;
}

u32 bdev_block_count(void) {
    return diskmgr_active_blocks_4k();
}

u32 bdev_allocated_blocks(void) {
    return 0;
}

int bdev_read(u32 block_no, void *buf) {
    return diskmgr_bdev_read_4k(block_no, buf);
}

int bdev_write(u32 block_no, const void *buf) {
    return diskmgr_bdev_write_4k(block_no, buf);
}

int bdev_release_block(u32 block_no) {
    (void)block_no;
    return 0;
}

static void bdev_modul_init(void) {
    u32 blks = bdev_block_count();
    if (blks > 0) {
        bootlog_ok("bdev", "aktiv blokkeszkoz: %u blokk (%u MB)", blks, (blks * 4u) / 1024u);
    } else {
        bootlog_warn("bdev", "nincs aktiv blokkeszkoz");
    }
}

MODULE(4, "bdev", "4 KB blokkeszkoz interfesz", bdev_modul_init);
