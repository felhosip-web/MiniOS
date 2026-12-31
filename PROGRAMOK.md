# Sajat, onallo programok futtatasa lemezrol

A program a MiniOS-tol fuggetlenul fordul (nem kerul a kernelbe), egy ELF fajl; a MonFS lemezkepre
masolod, a MiniOS-ben csatolod a lemezt, es `futtat`-tal indítod.

## 1. Program irasa
`apps/sajat.c` (mintak: `apps/szoszam.c`, `apps/koszon.c`):

    #include "ulib.h"
    int main(int argc, char **argv) {
        u_puts("Szia a sajat programombol!\n");
        return 0;
    }

Elerheto (user/ulib.h, nincs libc): `u_puts u_putdec u_puthex u_atoi u_streq u_strlen`, rendszerhivasok:
`u_write u_read u_open(utvonal, O_CREAT|O_WRITE) u_close u_getpid u_sleep_ms u_brk u_yield u_uptime u_exit`,
valamint VGA 13h grafikus hivasok (lasd lent).

## 2. Fordítas (onallo ELF)
    sh tools/mkapp.sh sajat.elf apps/sajat.c            # tobb forras is megadhato
    make app SRC=apps/sajat.c                           # -> build/apps/sajat.elf
    make apps                                           # az osszes apps/*.c

Ha mashogy fordítod: **32 bites, statikus, nem PIE** ELF kell, 0x40000000-tol linkelve (`user/user.ld`),
`-ffreestanding -fno-pie -mgeneral-regs-only`. (SSE/FPU utasitas nem engedelyezett.)

## 3. Lemezkep keszitese es a program ra masolasa (a fejleszto gepen)
    make tool                                           # build/monfs_tool
    build/monfs_tool data.img mkfs 16                   # 16 MB-os MonFS lemezkep
    build/monfs_tool data.img put sajat.elf /app/sajat  # (a /app konyvtarat letrehozza, felulir)
    build/monfs_tool data.img ls -r                     # tartalom
    build/monfs_tool data.img get /app/sajat ki.elf     # vissza
    build/monfs_tool data.img fsck                      # ellenorzes (javit | auto: javitas)
    make data.img                                       # gyorsan: az apps/*.c programok -> /app/<nev>
    make put FILE=sajat.elf DEST=/app/sajat             # egy fajl a data.img-be

Particioban levo MonFS-hez: `-o <bajt-eltolas>` (pl. `monfs_tool -o 1048576 lemez.img ls`).

## 4. Futtatás MiniOS-ben (QEMU, masodik lemezzel)
    make run-data          # = qemu ... -drive build/disk.img -drive data.img

A MiniOS-ben:

    meghalytoinfo          # lemezek listaja (a masodik: lemez1)
    csatol lemez1          # a lemez MonFS-ének csatolasa
    ls /app
    futtat sajat           # keresi: /bin/sajat, /app/sajat, /sajat   (vagy teljes utvonal: futtat /app/sajat arg1)
    hatter sajat           # hatterben
    folyamatok / leallit <pid>      # Ctrl+C: az eloteri folyamat leallitasa

A programok a lemezrol toltodnek be (legfeljebb 256 KB-os fajl, 512 KB kod+adat, 1 MB memoria/folyamat).
A kernelbe beagyazott programok (`hello`, `szamol`, `fajl`, `hiba`) akkor is elerhetok, ha mas lemezt csatoltal.

## 5. Automatikus inditas
A csatolt lemez `/etc/autostart` fajljanak minden sora egy shell parancs (`#` megjegyzes):

    # /etc/autostart
    futtat /app/koszon Anna
    hatter /app/szoszam /etc/autostart

    build/monfs_tool data.img put autostart.txt /etc/autostart

Indulaskor a shell a boot-kor csatolt lemezen futtatja; mas lemezhez: `csatol lemez1`, majd `autostart`
(szandekosan nem fut le magatol csatolaskor: idegen lemez nem indit programot a felhasznalo tudta nelkul).

## Hibauzenetek (futtat)
| Uzenet | Teendo |
|---|---|
| nincs ilyen program | `ls /app`, csatoltad-e a lemezt (`csatol`)? |
| nem ELF fajl | nem programot masoltal |
| nem 32 bites ELF | `-m32` |
| nem statikus futtathato (PIE...) | `-fno-pie`, `user/user.ld` |
| a szegmens cime a kernelnek fenntartott tartomanyban van | a linker script nem `user/user.ld` (0x40000000) |
| dinamikusan linkelt program | statikusan linkelj, nincs libc |
| a program tul nagy | max. 512 KB kod+adat |
| csonka fajl | a masolas felbeszakadt: `put` ujra |

## Grafikus programok (VGA 13h, 320x200 / 256 szin)
A shellbol a `grafika` (vagy `gfx`) parancs nyitja meg a demo-kepernyot, ESC/q-vel
visszaterve a teljes szoveges konzolallapotot visszaallitja. Ugyanaz elerheto programbol is:

    #include "ulib.h"
    int main(void) {
        if (u_video_enter() < 0) return 1;      /* csak eloter folyamat lehet tulajdonos */
        u_video_clear(1);                       /* sotet kek hatter */
        u_video_rect(10, 10, 100, 50, 14);      /* sarga teglalap */
        u_video_line(0, 0, 319, 199, 15);       /* atlo */
        u_video_pixel(5, 5, 4);                 /* egyetlen pixel */
        u_video_text(20, 70, "Szia!", 15);      /* 5x7 bitmap font */
        char c;
        while (u_read(0, &c, 1) > 0 && c != 0x1B && c != 'q' && c != 'Q') {}
        u_video_exit();                         /* vissza a szoveges konzolra */
        return 0;
    }

Minta: `apps/rajz.c` (`make apps`, majd `futtat rajz`). Szinek: 0..15 az EGA-paletta,
16..231 a 6x6x6 szinkocka (`16 + r*36 + g*6 + b`, ahol `r,g,b = 0..5`), 232..255 szurke.
`u_video_info()` felső 16 bitje a BIOS-indulasi modus, also 16 bitje az aktualis modus
(`0x03` szoveges, `0x13` grafikus). A tulajdonos kilepesekor a kernel automatikusan
visszaallitja a szoveges modot; mas folyamat nem irhat bele a grafikus kepernyobe.

## Biztonsag
A program Ring 3-ban, sajat cimterben fut; a rendszerhivasok minden pointert ellenoriznek; `/bin`, `/boot`, `/etc`
a programoknak csak olvashato. Hibas program nem allitja le a rendszert (`futtat hiba kernel`).
