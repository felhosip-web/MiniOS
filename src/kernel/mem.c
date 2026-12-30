#include "kernel/mem.h"
#include "kernel/e820.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "lib/kprintf.h"

extern char kernel_start[], kernel_end[];

static const char *e820_name(u32 t) {
    switch (t) {
        case 1:  return "hasznalhato";
        case 2:  return "fenntartott";
        case 3:  return "ACPI (felszabadithato)";
        case 4:  return "ACPI NVS";
        default: return "hibas/ismeretlen";
    }
}

#define MAGIC_USED 0xA110C8EDu
#define MAGIC_FREE 0xF4EEB10Cu

struct block {
    u32 size;
    u32 magic;
    struct block *next, *prev;
};
#define HDR ((u32)sizeof(struct block))

static struct block *head;

void heap_init(void) {
    head = (struct block *)HEAP_START;
    head->size  = HEAP_SIZE - HDR;
    head->magic = MAGIC_FREE;
    head->next = head->prev = 0;
}

static void *kmalloc_nolock(u32 size) {
    if (!size) return 0;
    size = (size + 15) & ~15u;
    for (struct block *b = head; b; b = b->next) {
        if (b->magic != MAGIC_FREE || b->size < size) continue;
        if (b->size >= size + HDR + 16) {
            struct block *n = (struct block *)((u8 *)b + HDR + size);
            n->size  = b->size - size - HDR;
            n->magic = MAGIC_FREE;
            n->next  = b->next;
            n->prev  = b;
            if (n->next) n->next->prev = n;
            b->next = n;
            b->size = size;
        }
        b->magic = MAGIC_USED;
        return b + 1;
    }
    return 0;
}

static int kfree_nolock(void *p) {
    if (!p) return 0;
    struct block *b = (struct block *)p - 1;
    if ((u32)b < HEAP_START || (u32)b >= HEAP_START + HEAP_SIZE ||
        b->magic != MAGIC_USED)
        return -1;

    b->magic = MAGIC_FREE;
    if (b->next && b->next->magic == MAGIC_FREE) {
        b->size += HDR + b->next->size;
        b->next->magic = 0;
        b->next = b->next->next;
        if (b->next) b->next->prev = b;
    }
    if (b->prev && b->prev->magic == MAGIC_FREE) {
        b->prev->size += HDR + b->size;
        b->magic = 0;
        b->prev->next = b->next;
        if (b->next) b->next->prev = b->prev;
    }
    return 0;
}

void *kmalloc(u32 size) {
    u32 f = irq_lock();
    void *p = kmalloc_nolock(size);
    irq_unlock(f);
    return p;
}

int kfree(void *p) {
    u32 f = irq_lock();
    int r = kfree_nolock(p);
    irq_unlock(f);
    return r;
}

void heap_dump(void) {
    int n = 0;
    for (struct block *b = head; b; b = b->next, n++) {
        kprintf("  #%d  0x%08X  %u B  %s\n", n, (u32)(b + 1), b->size,
                b->magic == MAGIC_USED ? "HASZNALT" :
                b->magic == MAGIC_FREE ? "szabad" : "SERULT!");
    }
}

void mem_info(void) {
    u32 usable_kb = 0;
    struct bootinfo *bi = bootinfo_get();
    kprintf("BIOS memoriaterkep (E820):\n");
    /* Regi stage2-nel a 0x5018-as cim nem e820_count, hanem a tabla elso attr-mezoje:
       csak ervenyes bootinfo es E820 flag eseten olvassuk a tablat. */
    if (bootinfo_valid(bi) && (bi->flags & BOOTINFO_FLAG_E820)) {
        u32 n = E820_COUNT;
        if (n > BOOTINFO_MAX_E820) n = BOOTINFO_MAX_E820;
        for (u32 i = 0; i < n; i++) {
            struct e820_entry *e = &E820_TAB[i];
            u32 kb = (e->len_hi << 22) | (e->len_lo >> 10);
            kprintf("  0x");
            if (e->base_hi) kprintf("%08X", e->base_hi);
            kprintf("%08X  %u KB  %s\n", e->base_lo, kb, e820_name(e->type));
            if (e->type == 1) usable_kb += kb;
        }
        kprintf("Hasznalhato RAM: %u MB\n", usable_kb / 1024);
    } else if (bootinfo_valid(bi)) {
        kprintf("  nincs E820 tabla; fallback: low=%u KB, high=%u KB\n",
                bi->mem_low_kb, bi->mem_high_kb);
        kprintf("Hasznalhato RAM (becsult): %u MB\n", (bi->mem_low_kb + bi->mem_high_kb) / 1024);
    } else {
        kprintf("  nincs ervenyes bootinfo / E820 tabla\n");
    }
    kprintf("Kernel:  0x%08X - 0x%08X (%u KB)\n", (u32)kernel_start, (u32)kernel_end,
            ((u32)kernel_end - (u32)kernel_start) / 1024);
    kprintf("Verem:   teteje 0x00090000 (lefele no)\n");

    u32 used = 0, freeb = 0, largest = 0, nused = 0, nfree = 0;
    for (struct block *b = head; b; b = b->next) {
        if (b->magic == MAGIC_USED) { used += b->size; nused++; }
        else { freeb += b->size; nfree++; if (b->size > largest) largest = b->size; }
    }
    kprintf("Kupac:   0x%08X, %u KB osszesen\n", HEAP_START, HEAP_SIZE / 1024);
    kprintf("  hasznalt: %u KB (%u blokk)\n", used / 1024, nused);
    kprintf("  szabad:   %u KB (%u blokk), legnagyobb: %u KB\n",
            freeb / 1024, nfree, largest / 1024);
}

MODULE(2, "kupac", "kmalloc/kfree dinamikus memoria", heap_init);
