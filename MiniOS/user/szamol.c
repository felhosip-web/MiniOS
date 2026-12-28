#include "ulib.h"

/* Prim-szita: CPU-igenyes program (a preemptiv utemezes lathato, ha tobb fut egyszerre).
   A szita bitterkepe a brk-val foglalt halomban van. */
int main(int argc, char **argv) {
    int n = argc > 1 ? u_atoi(argv[1]) : 200000;
    if (n < 2 || n > 1500000) { u_puts("hasznalat: szamol [2..1500000]\n"); return 1; }

    unsigned bytes = (unsigned)n / 8 + 1;
    unsigned char *bits = (unsigned char *)u_brk(0);
    if (u_brk(bits + bytes) < 0) { u_puts("nincs eleg memoria (brk)\n"); return 2; }

    int t0 = u_uptime();
    for (unsigned i = 0; i < bytes; i++) bits[i] = 0;
    int count = 0;
    for (int i = 2; i <= n; i++) {
        if (bits[i >> 3] & (1 << (i & 7))) continue;
        count++;
        for (long j = (long)i * i; j <= n; j += i) bits[j >> 3] |= (unsigned char)(1 << (j & 7));
    }
    u_puts("PID "); u_putdec(u_getpid()); u_puts(": primek "); u_putdec(n);
    u_puts("-ig: "); u_putdec(count);
    u_puts("  ("); u_putdec(u_uptime() - t0); u_puts(" ms)\n");
    u_brk(bits);                               /* a halom visszaadasa */
    return 0;
}
