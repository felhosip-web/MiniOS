#include "kernel/kit.h"
#include "kernel/pmm.h"
#include "kernel/vmm.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

static void cmd_lekepez(const char *arg) {
    u32 va = parse_uint(arg) & ~0xFFFu, pa;
    if (va < vmm_identity_limit()) { kprintf("A RAM identitas-teruletet nem irjuk felul\n"); return; }
    if (vmm_translate(va, &pa) == 0) { kprintf("Mar le van kepezve\n"); return; }
    u32 f = pmm_alloc();
    if (!f) { kprintf("Elfogytak a lapkeretek\n"); return; }
    if (vmm_map(va, f, PAGE_WRITE) != 0) { pmm_free(f); kprintf("Nincs hely laptablanak\n"); return; }
    *(volatile u32 *)va = 0xCAFEBABE;
    kprintf("0x%08X -> fizikai 0x%08X\n", va, f);
    kprintf("Olvasas a fizikai cimrol: 0x%08X\n", *(volatile u32 *)f);
}
COMMAND("lekepez|vmap", "<cim>", "Virtualis cim lekepezese uj keretre", cmd_lekepez);

static void cmd_lekeptorol(const char *arg) {
    u32 va = parse_uint(arg) & ~0xFFFu, pa;
    if (va < vmm_identity_limit() || vmm_unmap(va, &pa) != 0) {
        kprintf("Nincs ilyen lekepezes\n");
        return;
    }
    pmm_free(pa);
    kprintf("Lekepezes torolve, keret felszabaditva\n");
}
COMMAND("lekeptorol|vunmap", "<cim>", "Lekepezes torlese", cmd_lekeptorol);

static void cmd_cimfordit(const char *arg) {
    u32 va = parse_uint(arg), pa;
    if (vmm_translate(va, &pa) == 0) kprintf("0x%08X -> 0x%08X", va, pa);
    else                             kprintf("0x%08X nincs lekepezve", va);
    kprintf("  (PD #%u, PT #%u)\n", va >> 22, (va >> 12) & 1023);
}
COMMAND("cimfordit|vtrans", "<cim>", "Virtualis cim forditasa", cmd_cimfordit);
