#include "ulib.h"

/* szoszam <fajl> : bajtok, szavak es sorok szama a MiniOS fajlrendszerebol.
   Pelda sajat, onallo programra: nem a kernelbe fordul, lemezrol indul. */
int main(int argc, char **argv) {
    if (argc < 2) { u_puts("hasznalat: szoszam <fajl>\n"); return 2; }
    int fd = u_open(argv[1], 0);
    if (fd < 0) { u_puts("nem nyithato meg: "); u_puts(argv[1]); u_puts("\n"); return 1; }

    char buf[512];
    int bytes = 0, words = 0, lines = 0, in_word = 0, r;
    while ((r = u_read(fd, buf, sizeof(buf))) > 0) {
        for (int i = 0; i < r; i++) {
            char c = buf[i];
            if (c == '\n') lines++;
            if (c == ' ' || c == '\n' || c == '\t' || c == '\r') in_word = 0;
            else if (!in_word) { in_word = 1; words++; }
        }
        bytes += r;
    }
    u_close(fd);
    u_putdec(lines); u_puts(" sor, ");
    u_putdec(words); u_puts(" szo, ");
    u_putdec(bytes); u_puts(" bajt  ("); u_puts(argv[1]); u_puts(")\n");
    return 0;
}
