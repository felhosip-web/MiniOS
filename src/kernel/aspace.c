#include "kernel/aspace.h"
#include "kernel/pmm.h"
#include "kernel/vmm.h"

extern void *memset(void *d, int c, u32 n);

#define PTE_P 0x1u
#define PTE_W 0x2u
#define PTE_U 0x4u
#define P2V(pa) ((void *)(unsigned long)(pa))

#ifdef MINIOS_HOST            /* gazdagepes teszt: nincs valodi CR3 */
static inline void arch_load_cr3(u32 pd) { (void)pd; }
static inline void arch_invlpg(u32 va)   { (void)va; }
#else
static inline void arch_load_cr3(u32 pd) { __asm__ volatile("mov %0, %%cr3" : : "r"(pd) : "memory"); }
static inline void arch_invlpg(u32 va)   { __asm__ volatile("invlpg (%0)" : : "r"(va) : "memory"); }
#endif

static u32 cur_pd;            /* amelyik lapkonyvtar eppen a CR3-ban van */

void as_switch(const struct aspace *as) {
    if (!as || !as->pd) { as_switch_kernel(); return; }
    if (cur_pd != as->pd) { cur_pd = as->pd; arch_load_cr3(as->pd); }
}

void as_switch_kernel(void) {
    u32 k = vmm_kernel_pd();
    if (cur_pd != k) { cur_pd = k; arch_load_cr3(k); }
}

int as_create(struct aspace *as) {
    u32 pd = pmm_alloc();
    if (!pd) return -E_NOMEM;
    u32 *dst = P2V(pd);
    const u32 *kpd = P2V(vmm_kernel_pd());
    for (u32 i = 0; i < 1024; i++)
        dst[i] = (i < USER_PD_FIRST) ? kpd[i] : 0;   /* kernel kozos, felhasznaloi resz ures */
    as->pd = pd;
    as->pages = 0;
    return 0;
}

void as_destroy(struct aspace *as) {
    if (!as->pd) return;
    as_switch_kernel();                              /* a betoltott lapkonyvtarat nem szabaditjuk fel */
    u32 *pd = P2V(as->pd);
    for (u32 i = USER_PD_FIRST; i < USER_PD_LAST; i++) {
        u32 pde = pd[i];
        if (!(pde & PTE_P)) continue;
        u32 *pt = P2V(pde & ~0xFFFu);
        for (u32 j = 0; j < 1024; j++)
            if (pt[j] & PTE_P) pmm_free(pt[j] & ~0xFFFu);
        pmm_free(pde & ~0xFFFu);
    }
    pmm_free(as->pd);
    as->pd = 0;
    as->pages = 0;
}

int as_map_new(struct aspace *as, u32 va, int writable) {
    va &= ~0xFFFu;
    if (!as->pd || va < USER_BASE || va >= USER_TOP) return -E_FAULT;
    if (as->pages >= MAX_USER_PAGES) return -E_NOMEM;

    u32 *pd = P2V(as->pd);
    u32 pdi = va >> 22, pti = (va >> 12) & 1023;
    if (!(pd[pdi] & PTE_P)) {
        u32 t = pmm_alloc();
        if (!t) return -E_NOMEM;
        memset(P2V(t), 0, 4096);
        pd[pdi] = t | PTE_P | PTE_W | PTE_U;
    }
    u32 *pt = P2V(pd[pdi] & ~0xFFFu);
    if (pt[pti] & PTE_P) return -E_INVAL;            /* mar le van kepezve */

    u32 f = pmm_alloc();
    if (!f) return -E_NOMEM;
    memset(P2V(f), 0, 4096);
    pt[pti] = f | PTE_P | PTE_U | (writable ? PTE_W : 0);
    as->pages++;
    if (as->pd == cur_pd) arch_invlpg(va);
    return 0;
}

int as_unmap_free(struct aspace *as, u32 va) {
    va &= ~0xFFFu;
    if (!as->pd || va < USER_BASE || va >= USER_TOP) return -E_FAULT;
    u32 *pd = P2V(as->pd);
    u32 pde = pd[va >> 22];
    if (!(pde & PTE_P)) return -E_FAULT;
    u32 *pt = P2V(pde & ~0xFFFu);
    u32 pte = pt[(va >> 12) & 1023];
    if (!(pte & PTE_P)) return -E_FAULT;
    pt[(va >> 12) & 1023] = 0;
    pmm_free(pte & ~0xFFFu);
    if (as->pages) as->pages--;
    if (as->pd == cur_pd) arch_invlpg(va);
    return 0;
}

static int walk(const struct aspace *as, u32 va, int check, int write, u32 *pa) {
    if (!as->pd || va < USER_BASE || va >= USER_TOP) return -E_FAULT;
    u32 pde = ((const u32 *)P2V(as->pd))[va >> 22];
    if (!(pde & PTE_P)) return -E_FAULT;
    u32 pte = ((const u32 *)P2V(pde & ~0xFFFu))[(va >> 12) & 1023];
    if (!(pte & PTE_P)) return -E_FAULT;
    if (check) {
        if (!(pde & PTE_U) || !(pte & PTE_U)) return -E_FAULT;
        if (write && (!(pde & PTE_W) || !(pte & PTE_W))) return -E_FAULT;
    }
    if (pa) *pa = (pte & ~0xFFFu) | (va & 0xFFFu);
    return 0;
}

int as_user_phys(const struct aspace *as, u32 va, int write, u32 *pa) { return walk(as, va, 1, write, pa); }
int as_phys_any(const struct aspace *as, u32 va, u32 *pa)             { return walk(as, va, 0, 0, pa); }
