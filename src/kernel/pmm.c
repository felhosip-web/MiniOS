#include "kernel/pmm.h"
#include "kernel/mem.h"
#include "kernel/bootinfo.h"
#include "kernel/bootlog.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "lib/kprintf.h"

extern char kernel_end[];

#define MAX_FRAMES (1u << 20)
#define WORDS      (MAX_FRAMES / 32)

static u32 bitmap[WORDS];
static u32 total_frames;
static u32 init_free;
static u32 free_frames;
static u32 reserved_end_frame;
static u32 max_frame;
static u32 hint;

static inline void set_used(u32 f) { bitmap[f >> 5] |=  (1u << (f & 31)); }
static inline void set_free(u32 f) { bitmap[f >> 5] &= ~(1u << (f & 31)); }
static inline int  is_used(u32 f)  { return bitmap[f >> 5] & (1u << (f & 31)); }

static void pmm_mark_usable(u64 base, u64 end) {
    if (base >= 0x40000000ULL) return;      /* 1 GB folott: a felhasznaloi cimter hatara */
    if (end > 0x40000000ULL) end = 0x40000000ULL;
    if (end <= base) return;
    u32 first = (u32)((base + 0xFFF) >> 12);
    u32 last  = (u32)(end >> 12);
    for (u32 f = first; f < last && f < MAX_FRAMES; f++) {
        if (is_used(f)) { set_free(f); total_frames++; free_frames++; }
    }
    if (last > max_frame) max_frame = last;
}

void pmm_init(void) {
    for (u32 i = 0; i < WORDS; i++) bitmap[i] = 0xFFFFFFFF;
    total_frames = free_frames = 0;
    max_frame = 0;
    hint = 0;

    struct bootinfo *bi = bootinfo_get();
    int used_e820 = 0;

    if (bootinfo_valid(bi) && (bi->flags & BOOTINFO_FLAG_E820) && bi->e820_count > 0) {
        u32 n = bi->e820_count;
        if (n > BOOTINFO_MAX_E820) n = BOOTINFO_MAX_E820;
        for (u32 i = 0; i < n; i++) {
            struct e820_entry *e = &bootinfo_e820()[i];
            if (e->type != 1) continue;
            u64 base = ((u64)e->base_hi << 32) | e->base_lo;
            u64 end  = base + (((u64)e->len_hi << 32) | e->len_lo);
            pmm_mark_usable(base, end);
            used_e820 = 1;
        }
    }

    /* Vegso fallback: ha nincs hasznalhato E820, epitunk egy minimalis, biztonsagos terkepet. */
    if (!used_e820) {
        u32 low_kb = 640;
        u32 high_kb = 0;
        if (bootinfo_valid(bi)) {
            if (bi->mem_low_kb > 0 && bi->mem_low_kb <= 640) low_kb = bi->mem_low_kb;
            high_kb = bi->mem_high_kb;
        }
        bootlog_warn("pmm", "nincs E820 memoria-terkep, biztonsagos fallback hasznalata "
                            "(low=%u KB, high=%u KB)", low_kb, high_kb);
        pmm_mark_usable(0, (u64)low_kb * 1024ULL);
        if (high_kb > 0)
            pmm_mark_usable(0x00100000ULL, 0x00100000ULL + (u64)high_kb * 1024ULL);
        /* Nincs firmware-altal igazolt high memoria: nem vehetunk fel 16 MB-os
           feltetelezett tartomanyt, mert az nem biztos, hogy RAM (vagy foglalt). */
    }

    u32 res_end = HEAP_START + HEAP_SIZE;
    if ((u32)kernel_end > res_end) res_end = (u32)kernel_end;
    reserved_end_frame = (res_end + 0xFFF) >> 12;
    for (u32 f = 0; f < reserved_end_frame && f < MAX_FRAMES; f++) {
        if (!is_used(f)) { set_used(f); if (free_frames) free_frames--; }
    }
    init_free = free_frames;
    if (init_free == 0)
        bootlog_warn("pmm", "nincs hasznalhato fizikai memoria (az allokacio hibat ad)");
}

static u32 pmm_alloc_nolock(void) {
    for (u32 n = 0; n < WORDS; n++) {
        u32 w = (hint + n) & (WORDS - 1);
        if (bitmap[w] == 0xFFFFFFFF) continue;
        for (u32 b = 0; b < 32; b++) {
            if (!(bitmap[w] & (1u << b))) {
                bitmap[w] |= (1u << b);
                free_frames--;
                hint = w;
                return ((w << 5) + b) << 12;
            }
        }
    }
    return 0;
}

static int pmm_free_nolock(u32 phys) {
    if (phys & 0xFFF) return -1;
    u32 f = phys >> 12;
    if (f < reserved_end_frame || f >= max_frame) return -1;
    if (!is_used(f)) return -1;
    set_free(f);
    free_frames++;
    if ((f >> 5) < hint) hint = f >> 5;
    return 0;
}

u32 pmm_alloc(void) {
    u32 fl = irq_lock();
    u32 r = pmm_alloc_nolock();
    irq_unlock(fl);
    return r;
}

int pmm_free(u32 phys) {
    u32 fl = irq_lock();
    int r = pmm_free_nolock(phys);
    irq_unlock(fl);
    return r;
}

u32 pmm_free_count(void) { return free_frames; }
u32 pmm_max_frame(void)  { return max_frame; }

void pmm_info(void) {
    struct bootinfo *bi = bootinfo_get();
    kprintf("Fizikai memoria (PMM, 4 KB lapkeretek):\n");
    if (bootinfo_valid(bi))
        kprintf("  forras: %s%s\n",
                (bi->flags & BOOTINFO_FLAG_E820) ? "E820" : "fallback",
                (bi->flags & BOOTINFO_FLAG_MEMFALLBACK) ? "+E801/88h" : "");
    kprintf("  RAM osszesen: %u keret (%u MB)\n", total_frames, total_frames / 256);
    kprintf("  kernel/heap:  %u keret (fenntartott)\n", total_frames - init_free);
    kprintf("  foglalt:      %u keret (%u KB)\n",
            init_free - free_frames, (init_free - free_frames) * 4);
    kprintf("  szabad:       %u keret (%u MB)\n", free_frames, free_frames / 256);

    kprintf("  terkep (1 jel = 2 MB):\n  ");
    u32 cols = (max_frame + 511) / 512;
    if (cols > 76) cols = 76;
    for (u32 c = 0; c < cols; c++) {
        int all_used = 1, all_free = 1;
        for (u32 w = 0; w < 16; w++) {
            u32 v = bitmap[c * 16 + w];
            if (v != 0xFFFFFFFF) all_used = 0;
            if (v != 0) all_free = 0;
        }
        kprintf("%c", all_free ? '.' : all_used ? '#' : '+');
    }
    kprintf("\n  # foglalt  . szabad  + vegyes\n");
}

MODULE(2, "pmm", "fizikai lapkeret-kezelo", pmm_init);
