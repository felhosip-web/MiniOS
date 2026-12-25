#ifndef BDEV_H
#define BDEV_H

#include "kernel/types.h"

#define BDEV_BLOCK_SIZE 4096

int  bdev_init_ramdisk(u32 block_count);
u32  bdev_block_count(void);
u32  bdev_allocated_blocks(void);

int  bdev_read(u32 block_no, void *buf);
int  bdev_write(u32 block_no, const void *buf);
int  bdev_release_block(u32 block_no);

#endif
