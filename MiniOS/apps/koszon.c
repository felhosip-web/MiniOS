#include "ulib.h"

/* koszon [nev ...] : minden argumentumot koszont; az indulasi idot is kiirja. */
int main(int argc, char **argv) {
    if (argc < 2) { u_puts("Szia, vilag! (adj meg neveket: koszon Anna Bela)\n"); return 0; }
    for (int i = 1; i < argc; i++) { u_puts("Szia, "); u_puts(argv[i]); u_puts("!\n"); }
    u_puts("PID "); u_putdec(u_getpid()); u_puts(", "); u_putdec(u_uptime()); u_puts(" ms\n");
    return 0;
}
