#ifndef VMM_H
#define VMM_H
#include "kernel/types.h"

#define PAGE_PRESENT 0x1
#define PAGE_WRITE   0x2
#define PAGE_USER    0x4

void vmm_init(void);
int  vmm_map(u32 virt, u32 phys, u32 flags);
int  vmm_unmap(u32 virt, u32 *phys);
int  vmm_translate(u32 virt, u32 *phys);
u32  vmm_identity_limit(void);
u32  vmm_kernel_pd(void);                     /* a kernel lapkonyvtaranak fizikai cime */
#endif
