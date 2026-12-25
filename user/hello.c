#include "ulib.h"

static volatile int adat[4] = { 10, 20, 30, 40 };     /* .data: a betolto masolja a fajlbol */
static volatile int bss_tomb[64];                      /* .bss: a betolto nullazza */

int main(int argc, char **argv) {
    u_puts("Szia! Ez egy valodi felhasznaloi folyamat (Ring 3).\n");
    u_puts("  PID:           "); u_putdec(u_getpid()); u_puts("\n");
    u_puts("  argumentumok:  "); u_putdec(argc);
    for (int i = 0; i < argc; i++) { u_puts(i ? ", " : " ["); u_puts(argv[i]); }
    u_puts("]\n");
    int osszeg = 0, nullak = 1;
    for (int i = 0; i < 4; i++) osszeg += adat[i];
    for (int i = 0; i < 64; i++) if (bss_tomb[i]) nullak = 0;
    u_puts("  .data osszeg:  "); u_putdec(osszeg); u_puts(osszeg == 100 ? "  (rendben)\n" : "  (HIBA)\n");
    u_puts("  .bss nullazva: "); u_puts(nullak ? "igen\n" : "NEM (HIBA)\n");
    u_puts("  uptime:        "); u_putdec(u_uptime()); u_puts(" ms\n");
    return 0;
}
