#ifndef ATA_H
#define ATA_H

#include "kernel/types.h"

#define ATA_SECTOR_SIZE 512u

struct ata_dev {
    int  present;
    int  is_slave;
    u16  io_base;
    u16  ctrl_base;
    u32  sectors_28;
    char model[41];
};

void                  ata_init(void);
int                   ata_dev_count(void);
const struct ata_dev *ata_get_dev(int index);

int ata_read_sectors(int dev_idx, u32 lba, u8 count, void *buf);
int ata_write_sectors(int dev_idx, u32 lba, u8 count, const void *buf);

#endif
