#include "kernel/vmm.h"
#include "kernel/pmm.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "lib/kprintf.h"

static u32 *page_dir;
static u32  identity_limit;

static u32 *new_table(void) {
    u32 f = pmm_alloc();
    if (!f) {
        kprintf("VMM: elfogytak a lapkeretek\n");
        for (;;) __asm__ volatile("cli; hlt");
    }
    volatile u32 *p = (volatile u32 *)f;
    for (int i = 0; i < 1024; i++) p[i] = 0;
    return (u32 *)f;
}

static inline void invlpg(u32 virt) {
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
}

void vmm_init(void) {
    page_dir = new_table();

    u32 frames = pmm_max_frame();
    for (u32 f = 0; f < frames; f++) {
        u32 pd_i = f >> 10, pt_i = f & 1023;
        if (!(page_dir[pd_i] & PAGE_PRESENT))
            page_dir[pd_i] = (u32)new_table() | PAGE_PRESENT | PAGE_WRITE;
        u32 *pt = (u32 *)(page_dir[pd_i] & ~0xFFFu);
        pt[pt_i] = (f << 12) | PAGE_PRESENT | PAGE_WRITE;
    }
    identity_limit = frames >= (1u << 20) ? 0xFFFFFFFFu : frames << 12;

    u32 cr0;
    __asm__ volatile("mov %0, %%cr3" : : "r"((u32)page_dir));
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000;
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0));
}

static int vmm_map_nolock(u32 virt, u32 phys, u32 flags) {
    u32 pd_i = virt >> 22, pt_i = (virt >> 12) & 1023;
    u32 pde_flags = PAGE_PRESENT | PAGE_WRITE | ((flags & PAGE_USER) ? PAGE_USER : 0);
    if (!(page_dir[pd_i] & PAGE_PRESENT)) {
        if (!pmm_free_count()) return -1;
        page_dir[pd_i] = (u32)new_table() | pde_flags;
    } else if (flags & PAGE_USER) {
        page_dir[pd_i] |= PAGE_USER;
    }
    u32 *pt = (u32 *)(page_dir[pd_i] & ~0xFFFu);
    pt[pt_i] = (phys & ~0xFFFu) | flags | PAGE_PRESENT;
    invlpg(virt);
    return 0;
}

static int vmm_unmap_nolock(u32 virt, u32 *phys) {
    u32 pde = page_dir[virt >> 22];
    if (!(pde & PAGE_PRESENT)) return -1;
    u32 *pt = (u32 *)(pde & ~0xFFFu);
    u32 pte = pt[(virt >> 12) & 1023];
    if (!(pte & PAGE_PRESENT)) return -1;
    if (phys) *phys = pte & ~0xFFFu;
    pt[(virt >> 12) & 1023] = 0;
    invlpg(virt);
    return 0;
}

int vmm_map(u32 virt, u32 phys, u32 flags) {
    u32 f = irq_lock();
    int r = vmm_map_nolock(virt, phys, flags);
    irq_unlock(f);
    return r;
}

int vmm_unmap(u32 virt, u32 *phys) {
    u32 f = irq_lock();
    int r = vmm_unmap_nolock(virt, phys);
    irq_unlock(f);
    return r;
}

int vmm_translate(u32 virt, u32 *phys) {
    u32 pde = page_dir[virt >> 22];
    if (!(pde & PAGE_PRESENT)) return -1;
    u32 pte = ((u32 *)(pde & ~0xFFFu))[(virt >> 12) & 1023];
    if (!(pte & PAGE_PRESENT)) return -1;
    if (phys) *phys = (pte & ~0xFFFu) | (virt & 0xFFF);
    return 0;
}

u32 vmm_identity_limit(void) { return identity_limit; }
u32 vmm_kernel_pd(void)      { return (u32)page_dir; }

MODULE(3, "vmm", "lapozas, virtualis memoria", vmm_init);
