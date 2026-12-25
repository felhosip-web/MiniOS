#include "drivers/ata.h"
#include "kernel/io.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "kernel/bootlog.h"

#define ATA_REG_DATA        0x00
#define ATA_REG_SECCOUNT0   0x02
#define ATA_REG_LBA0        0x03
#define ATA_REG_LBA1        0x04
#define ATA_REG_LBA2        0x05
#define ATA_REG_HDDEVSEL    0x06
#define ATA_REG_COMMAND     0x07
#define ATA_REG_STATUS      0x07
#define ATA_REG_ALTSTATUS   0x00

#define ATA_SR_BSY          0x80
#define ATA_SR_DRQ          0x08
#define ATA_SR_ERR          0x01

#define ATA_CMD_READ_PIO    0x20
#define ATA_CMD_WRITE_PIO   0x30
#define ATA_CMD_CACHE_FLUSH 0xE7
#define ATA_CMD_IDENTIFY    0xEC

#define ATA_MAX_DEVS 4

static struct ata_dev devs[ATA_MAX_DEVS];
static int detected_count = 0;

static inline void insw(u16 port, void *addr, u32 cnt) {
    __asm__ volatile("rep insw" : "+D"(addr), "+c"(cnt) : "d"(port) : "memory");
}

static inline void outsw(u16 port, const void *addr, u32 cnt) {
    __asm__ volatile("rep outsw" : "+S"(addr), "+c"(cnt) : "d"(port) : "memory");
}

static void ata_400ns_delay(u16 ctrl_base) {
    for (int i = 0; i < 4; i++) (void)inb(ctrl_base + ATA_REG_ALTSTATUS);
}

static int ata_poll_bsy_clear(u16 io_base, u32 timeout_loops) {
    while (timeout_loops--) {
        u8 st = inb(io_base + ATA_REG_STATUS);
        if (!(st & ATA_SR_BSY)) return 0;
    }
    return -1;
}

static int ata_poll_drq_or_err(u16 io_base, u32 timeout_loops) {
    while (timeout_loops--) {
        u8 st = inb(io_base + ATA_REG_STATUS);
        if (st & ATA_SR_ERR) return -1;
        if (!(st & ATA_SR_BSY) && (st & ATA_SR_DRQ)) return 0;
    }
    return -1;
}

static void probe_one(int idx, u16 io_base, u16 ctrl_base, int is_slave) {
    struct ata_dev *d = &devs[idx];
    d->present = 0;
    d->is_slave = is_slave;
    d->io_base = io_base;
    d->ctrl_base = ctrl_base;
    d->sectors_28 = 0;
    d->model[0] = 0;

    outb(io_base + ATA_REG_HDDEVSEL, (u8)(0xA0 | (is_slave ? 0x10 : 0x00)));
    ata_400ns_delay(ctrl_base);

    outb(io_base + ATA_REG_SECCOUNT0, 0);
    outb(io_base + ATA_REG_LBA0, 0);
    outb(io_base + ATA_REG_LBA1, 0);
    outb(io_base + ATA_REG_LBA2, 0);
    outb(io_base + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);
    ata_400ns_delay(ctrl_base);

    u8 st = inb(io_base + ATA_REG_STATUS);
    if (st == 0 || st == 0xFF) return;

    if (ata_poll_bsy_clear(io_base, 100000u) != 0) return;
    if (inb(io_base + ATA_REG_LBA1) != 0 || inb(io_base + ATA_REG_LBA2) != 0) return;
    if (ata_poll_drq_or_err(io_base, 100000u) != 0) return;

    u16 id_words[256];
    insw(io_base + ATA_REG_DATA, id_words, 256);

    u32 secs = ((u32)id_words[61] << 16) | (u32)id_words[60];
    if (secs == 0) return;

    d->present = 1;
    d->sectors_28 = secs;

    int k = 0;
    for (int w = 27; w <= 46; w++) {
        d->model[k++] = (char)(id_words[w] >> 8);
        d->model[k++] = (char)(id_words[w] & 0xFF);
    }
    d->model[40] = 0;
    while (k > 0 && d->model[k - 1] == ' ') d->model[--k] = 0;

    detected_count++;
    bootlog_ok("ata", "ata%d (%s): %s, %u MB (%u szektor)",
               idx, is_slave ? "slave" : "master",
               d->model[0] ? d->model : "ATA lemez",
               secs / 2048u, secs);
}

void ata_init(void) {
    detected_count = 0;
    outb(0x3F6, 0x02);
    outb(0x376, 0x02);

    probe_one(0, 0x1F0, 0x3F6, 0);
    probe_one(1, 0x1F0, 0x3F6, 1);
    probe_one(2, 0x170, 0x376, 0);
    probe_one(3, 0x170, 0x376, 1);

    if (detected_count == 0) {
        bootlog_step("ata", "nem talalhato fizikai ATA/IDE lemez");
    }
}

int ata_dev_count(void) { return detected_count; }

const struct ata_dev *ata_get_dev(int index) {
    if (index < 0 || index >= ATA_MAX_DEVS || !devs[index].present) return 0;
    return &devs[index];
}

int ata_read_sectors(int dev_idx, u32 lba, u8 count, void *buf) {
    if (dev_idx < 0 || dev_idx >= ATA_MAX_DEVS || !devs[dev_idx].present || !buf || count == 0)
        return -1;
    const struct ata_dev *d = &devs[dev_idx];
    if ((u64)lba + count > d->sectors_28) return -1;

    u32 fl = irq_lock();
    if (ata_poll_bsy_clear(d->io_base, 100000u) != 0) { irq_unlock(fl); return -1; }

    outb(d->io_base + ATA_REG_HDDEVSEL,
         (u8)(0xE0 | (d->is_slave ? 0x10 : 0x00) | ((lba >> 24) & 0x0F)));
    ata_400ns_delay(d->ctrl_base);
    outb(d->io_base + ATA_REG_SECCOUNT0, count);
    outb(d->io_base + ATA_REG_LBA0, (u8)(lba & 0xFF));
    outb(d->io_base + ATA_REG_LBA1, (u8)((lba >> 8) & 0xFF));
    outb(d->io_base + ATA_REG_LBA2, (u8)((lba >> 16) & 0xFF));
    outb(d->io_base + ATA_REG_COMMAND, ATA_CMD_READ_PIO);

    u8 *dst = (u8 *)buf;
    for (u8 s = 0; s < count; s++) {
        if (ata_poll_drq_or_err(d->io_base, 100000u) != 0) {
            irq_unlock(fl);
            return -1;
        }
        insw(d->io_base + ATA_REG_DATA, dst + (u32)s * ATA_SECTOR_SIZE, 256);
        ata_400ns_delay(d->ctrl_base);
    }

    irq_unlock(fl);
    return 0;
}

int ata_write_sectors(int dev_idx, u32 lba, u8 count, const void *buf) {
    if (dev_idx < 0 || dev_idx >= ATA_MAX_DEVS || !devs[dev_idx].present || !buf || count == 0)
        return -1;
    const struct ata_dev *d = &devs[dev_idx];
    if ((u64)lba + count > d->sectors_28) return -1;

    u32 fl = irq_lock();
    if (ata_poll_bsy_clear(d->io_base, 100000u) != 0) { irq_unlock(fl); return -1; }

    outb(d->io_base + ATA_REG_HDDEVSEL,
         (u8)(0xE0 | (d->is_slave ? 0x10 : 0x00) | ((lba >> 24) & 0x0F)));
    ata_400ns_delay(d->ctrl_base);
    outb(d->io_base + ATA_REG_SECCOUNT0, count);
    outb(d->io_base + ATA_REG_LBA0, (u8)(lba & 0xFF));
    outb(d->io_base + ATA_REG_LBA1, (u8)((lba >> 8) & 0xFF));
    outb(d->io_base + ATA_REG_LBA2, (u8)((lba >> 16) & 0xFF));
    outb(d->io_base + ATA_REG_COMMAND, ATA_CMD_WRITE_PIO);

    const u8 *src = (const u8 *)buf;
    for (u8 s = 0; s < count; s++) {
        if (ata_poll_drq_or_err(d->io_base, 100000u) != 0) {
            irq_unlock(fl);
            return -1;
        }
        outsw(d->io_base + ATA_REG_DATA, src + (u32)s * ATA_SECTOR_SIZE, 256);
        ata_400ns_delay(d->ctrl_base);
    }

    outb(d->io_base + ATA_REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    (void)ata_poll_bsy_clear(d->io_base, 100000u);

    irq_unlock(fl);
    return 0;
}

MODULE(4, "ata", "ATA/IDE PIO lemezvezerlo (LBA28)", ata_init);
