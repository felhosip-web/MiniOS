#include "ulib.h"

/* rajz : minimalis grafikus program a felhasznaloi rendszerhivasokbol.
   A futtatasahoz eloter folyamatnak kell lenni (futtat rajz); ESC/q: kilepes. */
int main(int argc, char **argv) {
    (void)argc; (void)argv;

    int info = u_video_info();
    int boot_mode = (info >> 16) & 0xFFFF;
    u_puts("BIOS videomodus: ");
    u_puthex((u32)boot_mode);
    u_puts("\n");

    int r = u_video_enter();
    if (r < 0) { u_puts("Grafikus mod nem sikerult (csak eloter folyamat lehet tulajdonos)\n"); return 1; }

    u_video_clear(1);                             /* sotet kek hatter */
    /* Keret es fejlec */
    u_video_rect(0, 0, 320, 22, 9);
    u_video_text(12, 8, "MINIOS RAJZ - USER GRAFIKUS API", 15);
    u_video_rect(4, 26, 312, 160, 1);
    /* Vonalak es teglalapok */
    for (int i = 0; i < 6; i++) {
        u_video_rect(14 + i * 48, 36, 44, 44, (u8)(16 + i * 36));
        u_video_line(14 + i * 48, 90, 58 + i * 48, 130, (u8)(4 + i));
        u_video_line(58 + i * 48, 90, 14 + i * 48, 130, (u8)(12 + i));
    }
    u_video_text(14, 142, "PIXEL / VONAL / TEGLALAP / SZOVEG", 14);
    u_video_text(14, 158, "NYOMJ ESC VAGY Q A KILEPESHEZ", 15);

    char c = 0;
    while (c != 0x1B && c != 'q' && c != 'Q') {
        int n = u_read(0, &c, 1);
        if (n <= 0) break;
    }

    u_video_exit();
    u_puts("Vissza a szoveges konzolra (VGA allapot visszaallitva).\n");
    return 0;
}
