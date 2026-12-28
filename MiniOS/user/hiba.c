#include "ulib.h"

#pragma GCC diagnostic ignored "-Winfinite-recursion"
static int mely(int n) {                       /* vegtelen rekurzio: veremtulcsordulas */
    volatile char tomb[1024];
    tomb[0] = (char)n;
    return mely(n + 1) + tomb[0];
}

static void ellenorzes(const char *mit, int r, int vart) {
    u_puts("  "); u_puts(mit); u_puts(": "); u_putdec(r);
    u_puts(r == -vart ? "  (rendben)\n" : "  (VARATLAN!)\n");
}

int main(int argc, char **argv) {
    const char *mod = argc > 1 ? argv[1] : "";
    if (u_streq(mod, "nullptr"))     { return *(volatile int *)0; }
    if (u_streq(mod, "kernel"))      { return *(volatile int *)0x1000; }              /* kernel memoria olvasasa */
    if (u_streq(mod, "kernelirasa")) { *(volatile int *)0x00100000 = 1; return 0; }   /* kernel memoria irasa */
    if (u_streq(mod, "cli"))         { __asm__ volatile("cli"); return 0; }           /* privilegizalt utasitas */
    if (u_streq(mod, "hlt"))         { __asm__ volatile("hlt"); return 0; }
    if (u_streq(mod, "div0"))        { volatile int a = 1, b = 0; return a / b; }
    if (u_streq(mod, "int"))         { __asm__ volatile("int $0x21"); return 0; }     /* nem engedelyezett kapu */
    if (u_streq(mod, "verem"))       { return mely(0); }
    if (u_streq(mod, "kod"))         { *(volatile char *)0x40000000 = 0; return 0; }   /* a kod lapja csak olvashato */
    if (u_streq(mod, "hurok"))       { for (;;) {} }                                   /* Ctrl+C-vel leallithato */
    if (u_streq(mod, "szuro")) {                                                       /* rosszindulatu rendszerhivasok */
        u_puts("rosszindulatu rendszerhivasok (a kernelnek tulelnie kell):\n");
        ellenorzes("write(kernel cim)",        u_write(1, (void *)0x1000, 16), E_FAULT);
        ellenorzes("write(tulcsordulo hossz)", u_write(1, (void *)0x7FFFFFF0, 4096), E_FAULT);
        ellenorzes("write(0 pointer)",         u_write(1, (void *)0, 8), E_FAULT);
        ellenorzes("read(kernel cim)",         u_read(0, (void *)0x1000, 8), E_FAULT);
        ellenorzes("open(kernel cim)",         u_open((const char *)0x1000, 0), E_FAULT);
        ellenorzes("write(ervenytelen fd)",    u_write(77, "x", 1), E_BADF);
        ellenorzes("close(ervenytelen fd)",    u_close(-5), E_BADF);
        ellenorzes("ismeretlen rendszerhivas", sys0(9999), E_NOSYS);
        ellenorzes("brk(hatalmas)",            u_brk((void *)0x7FFFF000), E_NOMEM);
        u_puts("a program tovabb fut, a kernel nem omlott ossze.\n");
        return 0;
    }
    u_puts("hasznalat: hiba <nullptr|kernel|kernelirasa|cli|hlt|div0|int|verem|kod|hurok|szuro>\n");
    return 1;
}
