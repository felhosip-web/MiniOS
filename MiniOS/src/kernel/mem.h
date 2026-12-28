#ifndef MEM_H
#define MEM_H
#include "kernel/types.h"

#define HEAP_START 0x100000
#define HEAP_SIZE  (1024 * 1024)

void  heap_init(void);
void *kmalloc(u32 size);
int   kfree(void *p);
void  mem_info(void);
void  heap_dump(void);
#endif
