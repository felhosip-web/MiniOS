#include "kernel/panic.h"
#include "kernel/irq.h"
#include "kernel/io.h"
#include "kernel/proc.h"
#include "kernel/version.h"
#include "drivers/pit.h"
#include "drivers/vga.h"
#include "lib/kprintf.h"

/* Minden szoveg ASCII: a VGA szoveges mod nem tud UTF-8 ekes betuket megjeleniteni. */

static const char *const exc_name[32] = {
    "Osztas nullaval (#DE)",
    "Debug kivetel (#DB)",
    "Nem maszkolhato megszakitas (NMI)",
    "Torespont (#BP)",
    "Szamtulcsordulas (#OF)",
    "BOUND tartomanytules (#BR)",
    "Ismeretlen utasitas (#UD)",
    "Eszkoz nem all rendelkezesre (#NM)",
    "Ketszeres hiba (#DF)",
    "Koprocesszor-tulcsordulas",
    "Ervenytelen TSS (#TS)",
    "Szegmens nincs betoltve (#NP)",
    "Veremhiba (#SS)",
    "Vedelmi hiba (#GP)",
    "Laphiba (#PF)",
    "Fenntartott kivetel",
    "Lebegopontos hiba (#MF)",
    "Igazitasi hiba (#AC)",
    "Hardverhiba (#MC)",
    "SIMD/FP hiba (#XM)",
    "Virtualizacios hiba (#VE)",
    "Vezerlesi vedelmi hiba (#CP)",
    "Fenntartott", "Fenntartott", "Fenntartott", "Fenntartott",
    "Fenntartott", "Fenntartott", "Fenntartott", "Fenntartott",
    "Biztonsagi kivetel (#SX)",                 /* 30 */
    "Fenntartott"                               /* 31 */
};

static const char *exc_explain(u32 vec) {
    switch (vec) {
    case 0:  return "Egy szamitas osztott nullaval, vagy az eredmeny nem fer el.";
    case 5:  return "A tombindex kivul esett a megadott tartomanyon.";
    case 6:  return "A processzor olyan utasitast probalt futtatni, amelyet nem ismer.";
    case 8:  return "A hiba kezelese kozben ujabb hiba tortent: a kernel nem folytathato.";
    case 10: return "A feladatallapot-szegmens (TSS) ervenytelen vagy serult.";
    case 11: return "A kod altal hasznalt szegmens nincs betoltve a memoria-ba.";
    case 12: return "A verem elerte vagy tullepte a kiosztott tartomanyt.";
    case 13: return "Jogosulatlan memoria- vagy I/O-hozzaferes, illetve ervenytelen kapu.";
    case 14: return "Olyan memoria-cimet probalt elerni, amely nincs lekepezve vagy tiltott.";
    default: return "A processzor olyan allapotot jelzett, amelyet a kernel nem kezel.";
    }
}

/* A #PF / #GP reszletei kozerhetoen, a technikai bitjek magyarazataval. */
static void exc_detail(u32 vec, int has_err, u32 err, u32 cr2) {
    if (vec == 14) {
        kprintf("  Hibas cim: 0x%08X (%s, %s)\n", cr2,
                (err & 2) ? "iras" : "olvasas",
                (err & 1) ? "jogosulatlan hozzaferes" : "nincs lekepezve");
        if (cr2 == 0)
            kprintf("  Tipp: NULL mutato hasznalata (a program hibaja).\n");
        else if (!(err & 1))
            kprintf("  Tipp: veremtulcsordulas vagy tombhatar-tulpes is okozhatja.\n");
    } else if (vec == 13 && has_err) {
        kprintf("  Szelektor-index: %u, tabla: %s%s\n", err >> 3,
                (err & 2) ? "IDT" : ((err & 4) ? "LDT" : "GDT"),
                (err & 1) ? " (kulso eszkoz)" : "");
    }
}

static const char *exc_title(u32 vec) {
    return vec < 32 ? exc_name[vec] : "Ismeretlen CPU kivetel";
}

const char *panic_fault_short(u32 vec, u32 cr2) {
    switch (vec) {
    case 0:  return "osztas nullaval";
    case 6:  return "ervenytelen utasitas";
    case 8:  return "ketszeres hiba";
    case 12: return "veremtulcsordulas";
    case 13: return "vedelmi hiba (jogosulatlan muvelet)";
    case 14:
        if (cr2 == 0) return "NULL mutato elerese";
        return "laphiba (nincs lekepezve vagy nincs jogosultsag)";
    default: return exc_title(vec);
    }
}

static void __attribute__((noreturn)) panic_wait_key(void) {
    kprintf("\n------------------------------------------------------------------------------\n");
    vga_set_color(vga_attr(VGA_YELLOW, VGA_BLUE));
    kprintf("  [R] ujrainditas     [S] leallitas     mas billentyu: varakozas\n");
    vga_set_color(vga_attr(VGA_LIGHT_GRAY, VGA_BLUE));
    kprintf("  A kepernyo addig marad, amig R-t vagy S-t nem nyomsz.\n");

    for (;;) {
        while (!(inb(0x64) & 1)) ;               /* varakozas billentyure */
        u8 sc = inb(0x60);
        if (sc & 0x80) continue;                 /* billentyu felengedese */
        if (sc == 0x13) {                        /* R: ujrainditas */
            outb(0x64, 0xFE);                    /* 8042 billentyuzet-vezerlo reset */
            for (;;) __asm__ volatile("hlt");
        }
        if (sc == 0x1F) {                        /* S: biztonsagos leallitas */
            for (;;) __asm__ volatile("cli; hlt");
        }
    }
}

static void panic_banner(const char *cim) {
    vga_hw_set_cursor_shape(VGA_CURSOR_HIDDEN);
    vga_set_color(vga_attr(VGA_WHITE, VGA_BLUE));
    vga_clear();

    /* Minden keretsor pontosan 80 karakter: a vga_putc igy maga lep a kovetkezo sorba,
       ezert nem szabad kulon '\n'-t kuldeni (az ures sorokat és a felgorgetest okozna). */
    vga_set_color(vga_attr(VGA_WHITE, VGA_RED));
    kprintf("+==============================================================================+");
    u32 len = 0;
    while (cim && cim[len] && len < 74) len++;
    u32 left = (78 - len) / 2;
    kprintf("|");
    for (u32 i = 0; i < left; i++) vga_putc(' ');
    for (u32 i = 0; i < len; i++)  vga_putc(cim[i]);
    for (u32 i = left + len; i < 78; i++) vga_putc(' ');
    kprintf("|");
    kprintf("+==============================================================================+\n");
}

static void panic_footer_info(void) {
    u32 ms = pit_uptime_ms();
    struct process *p = proc_current();
    kprintf("  MiniOS v%s   Uptime: %u.%02u s   ", kernel_version, ms / 1000u, (ms % 1000u) / 10u);
    if (p) kprintf("Aktiv folyamat: %s (PID %u)\n", p->name, p->pid);
    else   kprintf("Aktiv folyamat: kernel\n");
}

void kernel_panic(const char *cim, const char *mi_tortent, const char *teendo) {
    __asm__ volatile("cli");
    irq_kernel_state();

    panic_banner(cim ? cim : "KERNEL PANIC");
    vga_set_color(vga_attr(VGA_LIGHT_GRAY, VGA_BLUE));
    kprintf("  Mi tortent?\n");
    vga_set_color(vga_attr(VGA_WHITE, VGA_BLUE));
    kprintf("  %s\n", mi_tortent ? mi_tortent : "A kernel sulyos belso hibat eszlelt.");

    vga_set_color(vga_attr(VGA_LIGHT_GRAY, VGA_BLUE));
    kprintf("\n  Teendo:\n");
    vga_set_color(vga_attr(VGA_WHITE, VGA_BLUE));
    kprintf("  %s\n", teendo ? teendo : "Inditsd ujra a gepet, vagy allitsd le.");

    vga_set_color(vga_attr(VGA_LIGHT_CYAN, VGA_BLUE));
    kprintf("\n  Reszletek (fejlesztoknek):\n");
    vga_set_color(vga_attr(VGA_WHITE, VGA_BLUE));
    panic_footer_info();
    panic_wait_key();
}

void exception_panic(u32 vec, int has_err, u32 err,
                     u32 eip, u32 cs, u32 eflags, u32 cr2) {
    __asm__ volatile("cli");
    irq_kernel_state();

    /* Ring 3-bol erkezo programhiba nem a kernel osszeomlasa: csak a folyamatot lojuk ki. */
    if ((cs & 3) == 3)
        proc_fault(vec, has_err, err, eip, cr2);

    panic_banner("KERNEL PANIC");
    vga_set_color(vga_attr(VGA_LIGHT_GRAY, VGA_BLUE));
    kprintf("  Mi tortent?\n");
    vga_set_color(vga_attr(VGA_WHITE, VGA_BLUE));
    kprintf("  A kernel sulyos belso hibat eszlelt, ezert biztonsagosan leallt, hogy ne\n");
    kprintf("  rontsa el a lemez adatait. A gep ujraindirthato, az adatok megmaradnak.\n\n");

    vga_set_color(vga_attr(VGA_LIGHT_GRAY, VGA_BLUE));
    kprintf("  Ok: %s\n", exc_title(vec));
    vga_set_color(vga_attr(VGA_WHITE, VGA_BLUE));
    kprintf("  %s\n", exc_explain(vec));
    exc_detail(vec, has_err, err, cr2);

    vga_set_color(vga_attr(VGA_LIGHT_CYAN, VGA_BLUE));
    kprintf("\n  Reszletek (fejlesztoknek):\n");
    vga_set_color(vga_attr(VGA_WHITE, VGA_BLUE));
    kprintf("  Kivetel: %u   Hibakod: 0x%08X\n", vec, err);
    kprintf("  EIP: 0x%08X   CS: 0x%08X   EFLAGS: 0x%08X\n", eip, cs, eflags);
    if (vec == 14) kprintf("  CR2: 0x%08X (a hibas memoria-cim)\n", cr2);
    panic_footer_info();
    panic_wait_key();
}

void panic_print_fault(const char *prog_nev, u32 pid,
                       u32 vec, int has_err, u32 err, u32 eip, u32 cr2) {
    vga_set_color(vga_attr(VGA_YELLOW, VGA_BLACK));
    kprintf("[WARN] folyamat: ");
    vga_set_color(vga_attr(VGA_WHITE, VGA_BLACK));
    kprintf("A(z) %s (PID %u) hibat okozott, de a kernel fut tovabb.\n",
            prog_nev ? prog_nev : "?", pid);

    vga_set_color(vga_attr(VGA_LIGHT_GRAY, VGA_BLACK));
    kprintf("  Ok: %s\n", exc_title(vec));
    kprintf("  %s\n", exc_explain(vec));
    if (vec == 14)
        kprintf("  Hibas cim: 0x%08X (%s, %s)\n", cr2,
                (err & 2) ? "iras" : "olvasas",
                (err & 1) ? "jogosulatlan hozzaferes" : "nincs lekepezve");
    else if (vec == 13 && has_err)
        kprintf("  Szelektor-index: %u, tabla: %s\n", err >> 3,
                (err & 2) ? "IDT" : ((err & 4) ? "LDT" : "GDT"));
    kprintf("  Hely: EIP=0x%08X  A folyamat leallt; 'futtat'-tal ujraprobalhatod.\n", eip);
    vga_set_color(vga_attr(VGA_WHITE, VGA_BLACK));
}
