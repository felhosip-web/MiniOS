#ifndef PMM_H
#define PMM_H
#include "kernel/types.h"
#define FRAME_SIZE 4096
void pmm_init(void);
u32  pmm_alloc(void);
int  pmm_free(u32 phys);
u32  pmm_free_count(void);
u32  pmm_max_frame(void);
void pmm_info(void);
#endif
