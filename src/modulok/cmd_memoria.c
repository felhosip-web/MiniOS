#include "kernel/kit.h"
#include "kernel/mem.h"
#include "kernel/pmm.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

static void *slots[16];
static u32   pframes[32];

static void cmd_memoria(const char *arg) { (void)arg; mem_info(); }
COMMAND("memoria|meminfo", "", "Memoria allapot (E820, kupac)", cmd_memoria);

static void cmd_foglal(const char *arg) {
    u32 kb = parse_uint(arg);
    if (kb == 0 || kb > 1024) { kprintf("Hasznalat: foglal <1-1024>\n"); return; }
    int id = -1;
    for (int i = 0; i < 16; i++) if (!slots[i]) { id = i; break; }
    if (id < 0) { kprintf("Mind a 16 hely foglalt (felszabadit <id>)\n"); return; }
    volatile u8 *p = kmalloc(kb * 1024);
    if (!p) { kprintf("Nincs eleg hely a kupacban\n"); return; }
    for (u32 i = 0; i < kb * 1024; i++) p[i] = 0xAA;
    slots[id] = (void *)p;
    kprintf("#%d: %u KB @ 0x%08X\n", id, kb, (u32)p);
}
COMMAND("foglal|alloc", "<KB>", "Kupac-blokk foglalasa", cmd_foglal);

static void cmd_felszabadit(const char *arg) {
    u32 id = parse_uint(arg);
    if (id >= 16 || !slots[id]) { kprintf("Nincs ilyen foglalas\n"); return; }
    kfree(slots[id]);
    slots[id] = 0;
    kprintf("Felszabaditva: #%u\n", id);
}
COMMAND("felszabadit|free", "<id>", "Kupac-blokk felszabaditasa", cmd_felszabadit);

static void cmd_kupac(const char *arg) { (void)arg; heap_dump(); }
COMMAND("kupac|heap", "", "Kupac blokkjainak listaja", cmd_kupac);

static void cmd_fizikai(const char *arg) { (void)arg; pmm_info(); }
COMMAND("fizikai|pmm", "", "Fizikai memoria terkep", cmd_fizikai);

static void cmd_keretfoglal(const char *arg) {
    (void)arg;
    int id = -1;
    for (int i = 0; i < 32; i++) if (!pframes[i]) { id = i; break; }
    if (id < 0) { kprintf("Mind a 32 hely foglalt (keretfelszab <id>)\n"); return; }
    u32 f = pmm_alloc();
    if (!f) { kprintf("Elfogytak a lapkeretek\n"); return; }
    volatile u8 *p = (volatile u8 *)f;
    for (u32 i = 0; i < FRAME_SIZE; i++) p[i] = 0x55;
    pframes[id] = f;
    kprintf("f#%d: 0x%08X\n", id, f);
}
COMMAND("keretfoglal|palloc", "", "Egy 4 KB-os lapkeret foglalasa", cmd_keretfoglal);

static void cmd_keretfelszab(const char *arg) {
    u32 id = parse_uint(arg);
    if (id >= 32 || !pframes[id]) { kprintf("Nincs ilyen lapkeret\n"); return; }
    if (pmm_free(pframes[id]) != 0) { kprintf("Hiba a felszabaditasnal\n"); return; }
    pframes[id] = 0;
    kprintf("Felszabaditva: f#%u\n", id);
}
COMMAND("keretfelszab|pfree", "<id>", "Lapkeret felszabaditasa", cmd_keretfelszab);
