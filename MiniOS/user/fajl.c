#include "ulib.h"

/* Fajl-rendszerhivasok: letrehozas, iras, olvasas + vedett utvonal teszt. */
int main(void) {
    const char *szoveg = "Ezt a felhasznaloi program irta a MiniOS fajlrendszerebe.\n";
    char puffer[96];
    int hiba = 0;

    int fd = u_open("/proba.txt", O_CREAT | O_WRITE);
    if (fd < 0) { u_puts("open(iras) hiba\n"); return 1; }
    u_write(fd, szoveg, u_strlen(szoveg));
    u_close(fd);

    fd = u_open("/proba.txt", 0);
    if (fd < 0) { u_puts("open(olvasas) hiba\n"); return 1; }
    int n = u_read(fd, puffer, sizeof(puffer) - 1);
    u_close(fd);
    if (n < 0) { u_puts("read hiba\n"); return 1; }
    puffer[n] = 0;
    u_puts("visszaolvasva: "); u_puts(puffer);

    /* a /boot, /bin, /etc csak olvashato a programoknak */
    int r = u_open("/bin/hello", O_WRITE);
    u_puts("irasra nyitas /bin/hello: "); u_putdec(r); u_puts(r == -E_PERM ? "  (rendben: vedett)\n" : "  (HIBA!)\n");
    if (r != -E_PERM) hiba = 1;

    /* iras olvasasra nyitott fajlba */
    fd = u_open("/proba.txt", 0);
    r = u_write(fd, "x", 1);
    u_puts("iras olvasasra nyitott fd-re: "); u_putdec(r); u_puts(r == -E_BADF ? "  (rendben)\n" : "  (HIBA!)\n");
    if (r != -E_BADF) hiba = 1;
    u_close(fd);
    return hiba;
}
