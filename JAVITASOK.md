# Javitasok a minios-ring3-complete.zip-hez (0.6.0 -> 0.6.2-ring3)

## Forditasi hibak (a csomag eredetileg nem fordult le)
1. src/kernel/monfs.h - a superblock 4092 bajt volt (kellett: 4096), az inode 116 (kellett: 128).
   Superblock: ujra 64 bajtos fejlec (`u32 reserved2` a checksum utan), inode: `reserved[16]`.
   (Az sb_checksum() a 60..63. bajtot kihagyja, ez igy pont a reserved2.)
2. src/kernel/gdt_tss.c, src/kernel/syscall.c - az inline asm sztringekben nyers sortores volt
   `\n` helyett ("lgdt %0<ujsor>" ...). Visszaalakitva.
3. syscall_entry_asm nem volt deklaralva.

## Futasi hibak, amiket a forditas nem mutat
4. Ring 3 visszateres (syscall.c): a SYS_EXIT egy menet kozben elmentett ESP-re `ret`-elt, ami nem
   visszateresi cim volt -> a shellbe nem lehetett visszaterni. Uj: ring3_enter()/ring3_leave() asm
   (callee-saved regiszterek + EFLAGS mentese, tiszta visszateres).
5. Felhasznaloi cimter: 0x00800000 az identitas-lekepezett RAM-ban volt (a PDE nem USER, es a kernel
   sajat lapjat irta felul / hagyta lyukasan). Uj: 0x40000000, a RAM-on kivul.
6. A tesztprogram C-ben irt fuggveny volt, az uzenet a kernel .rodata-jabol jott (supervisor lap ->
   #PF ring 3-bol). Uj: helyfuggetlen asm blob (.user.text), az uzenet a blobban van.
7. A TSS esp0 a ring3_run_demo aktualis verme volt -> a ring 3 megszakitasai felulirtak volna a
   mentett regisztereket. Uj: sajat 8 KB kernel verem a ring 3-nak.
8. Syscall pointer-ellenorzes nem volt: SYS_READ/SYS_WRITE/SYS_OPEN barmilyen cimet elfogadott
   (felhasznaloi program tetszoleges kernel-memoriat olvashatott/irhatott). Uj: csak a
   0x40000000..0x40003000 ablak, az utvonal masolasa hataroltan.
9. Kivetelkezelo: ring 3-bol jovo hiba (#GP, #PF...) kernel panic-ot okozott. Uj: a program kilovese,
   vissza a shellbe (r3fault parancs teszteli).
10. cmd_telepit.c - 512 KB-os static puffer (.bss) miatt a kernel .bss-e 0xC0D80-ig nyult:
    atfedte a boot vermet (0x90000) es a VGA/ROM teruletet (0xA0000+). Most a kupacbol foglal;
    a kernel_end 0x40D80.

## Journal (0.6.2) - a monfs_write nem naplozott
11. monfs_write sosem hivta a monfs_journal_begin/commit-ot -> irasnal jrnl_active == 0, semmi sem
    kerult a naploba. Ezen felul a napló maga sem volt write-ahead: a metaadatot ELOBB irta a helyere,
    es csak UTANA naplozta, a mutato-blokkok (indirekt) pedig egyaltalan nem kerultek naploba.
    Uj felepites (src/kernel/monfs.c):
    - tranzakcio alatt a metaadat-blokkok (inode tabla, bitmap, konyvtar, mutato blokkok) csak RAM-ban
      valtoznak (meta_read/meta_write, max. 12 blokk/tranzakcio);
    - commit: elobb naplo (rekordok + COMMIT), csak utana checkpoint a vegleges helyre;
    - mount-kor mindig replay: a commitolt, de nem checkpointolt tranzakciot befejezi, a commit
      nelkulit eldobja;
    - monfs_write blokkonkent egy tranzakcio (az adat "ordered" modban a meg nem hivatkozott blokkba);
    - create/mkdir/unlink egy tranzakcio, hiba eseten monfs_journal_abort() (semmi sem keruel a lemezre);
    - monfs_format: legalabb 13 naplo-blokk (a 32 alapertek rendben van).
    Ellenorzes: tesztek/futtat.sh - osszeomlas-szimulacio minden lemezirasi ponton (write, create,
    mkdir, dupla-indirekt write, unlink), a visszajatszas kozbeni aramkimaradassal is, fuggetlen
    konzisztencia-ellenorzovel (szivargo blokk, kettos foglalas, arva inode, logo mutato).
    A regi kodon ugyanez 67 futasbol 48-at elbukik, az ujon 357/357 rendben.
    Ismert hatar: egy MEGLEVO adatblokk felulirasa nem atomi (nincs adat-naplozas), es blokkonkent
    egy commit lassabb, mint a korabbi, naplo nelkuli iras.

## Nem valtoztattam (de erdemes tudni)
- (MEGOLDVA a 0.11.0-ban, lasd BOOT.md) stage1: a regi valtozat SECTORS szektort egyetlen BIOS-hivasban olvasott (127-es korlat, savhatar, 64 KiB DMA-hatar).
- diskmgr.c: a -Warray-bounds figyelmeztetes fals pozitiv (a ciklus 4 lemezre korlatozott).
- monfs: format/irasok kozben az irq_lock hosszan tiltja a megszakitasokat (ATA PIO).

## 0.11.1 - sys_read / sys_write / sys_open: ellenorzes a mellekhatas elott
- `sys_read` elobb olvasott a fajlbol / fogadott billentyut, es csak utana ellenorizte a celcimet (`copy_to_user`): hibas pointernel az adat
  elfogyott (a fajlpozicio elore lepett, a billentyuk kikerultek a pufferbol, megjelent a visszhang), a program pedig hibat kapott.
  Most a teljes celterulet (`user_range_ok`) a muvelet elott kerul ellenorzesre.
- `sys_write`: hibas forrasnal nem keletkezik reszleges iras (fajl / konyzol).
- `sys_open(O_CREAT)`: tele fd-tablanal nem hoz letre fajlt (elobb a hely, aztan a letrehozas).

## 0.11.2 - boot-atadas, kernelverem, ring-3 beleresi allapot, konzol-szerializacio
- **TSS.esp0** (`task.c`, `task.h`, `proc.c`): kernel szalra valtaskor nem allt vissza az indulasi veremre
  (`0x90000`), igy a kovetkezo megszakitas az elozo (esetleg mar felszabaditott) folyamat kernelvermere tette
  a keretet. Most a `proc_switch_hook` MINDEN valtasnal beallitja `tss.esp0`-t (`KERNEL_STACK_TOP` kernel
  szalaknak, `stack + TASK_STACK_SIZE` folyamatoknak).
- **Ring 3 -> kernel beleresi allapot** (`irq.h`, `exception.c`, `syscall.c`, `pit.c`, `keyboard.c`):
  a CPU ilyenkor nem tolti ujra DS/ES/FS/GS-t, es a felhasznalo `DF` flagje is megmaradhat. Kivetel,
  megszakitas es syscall beleresen `cld` + kernel adatszegmensek (`0x10`) betoltese; `irq_kernel_state()`
  kozos segedfuggveny.
- **Konzol-szerializacio** (`vga.c`, `vga.h`, `syscall.c`): `vga_begin()`/`vga_end()` megszakitas-
  es preemptcio-tilassal vedik a `vga_putc`/`vga_clear` muveletet, illetve a `sys_write`
  256 bajtos darabjait es a `sys_read` visszhangjanak egy-egy karakteret; a darabok/karakterek
  kozott ket folyamat kimenete elmeletileg megszakadhat, de egy-egy kiiras nem keveredik ossze.
- **Vedett utvonalak** (`syscall.c`): `path_is()` konyvtarhatar-tudatosan ellenorzi `/boot`, `/bin`,
  `/etc` elotagot (`/etcinfo` mar nem vedett, `/etc/x` tovabbra is az); teszt: `tesztek/t_syscall.c`.
- **`monfs_create` errno** (`monfs.c`, `syscall.c`): `-E_INVAL`/`-E_NOENT`/`-E_NOMEM`/`-E_IO`
  pontos hibakod, amit `sys_open(O_CREAT)` tovabbad; a regi `< 0` vizsgalatok valtozatlanul mukodnek.
- **Boot-atadas** (`BOOT.md`, `bootinfo.h/.c`, `e820.h`, `pmm.c`, `stage1.S`, `stage2.asm`,
  `tesztek/boot_emu.py`): verziozott `0x5000` bootinfo ABI (EFI/64 bites loaderhez is hasznalhato),
  `stage1` stage2 magic ellenorzes (`M2`), `stage2` E820 -> E801 -> 88h memoria-felismeres
  szintetikus E820 bejegyzesekkel, `PMM` biztonsagos fallback.

## 0.11.3 - felhasznalobarát panik- es hiba-kepernyo
- **Kozponti panic-modul** (`panic.h`, `panic.c`): `kernel_panic()` szoftveres fatalis hibakhoz,
  `exception_panic()` CPU-kivetelekhez. A panik nem all vissza es nem indit ujra egyetlen
  veletlen billentyure: szines, keretes, kozerheto magyar kepernyo magyarazza a tortenest
  ("Mi tortent?", "Ok:", "Teendo:", reszletek fejlesztoknek), es explicit `[R]` ujrainditast
  vagy `[S]` leallitast var. Minden szoveg ASCII (a VGA betutipus nem kezel UTF-8-at).
- **Kivetel-feloldas** (`exception.c`, `panic.c`): a 32 CPU-kivetel emberi nevet es okot kap
  (#PF: NULL mutato / nincs lekepezve / jogosulatlan lap, iras/olvasas, CR2; #GP: szelektor-index
  es tabla; #DE, #UD, #DF, #SS, ...). Az uptime, verzio es az aktiv folyamat is lathato.
- **Programhiba, nem panik** (`proc.c`, `panic.c`, `cmd_folyamat.c`): ring 3 hibaja `[WARN]`
  sorral, kozerheto okkal, hibas cimmel es EIP-vel jelenik meg; a `futtat` a kilepesi kod
  helyett rovid okot es ujraprobalasi tippet ad, a `folyamatok` zombi-sorai is okot mutatnak.
- **Hibakod-szovegek** (`lib/kerrno.h/.c`): a syscall ABI negativ kodjaihoz kozos magyar
  magyarazat (`cmd_folyamat.c`, `cmd_fs.c` hasznalja); `elf.c` reszletes uzenetei tovabbra is
  megjelennek.
- **Konzisztens boot-figyelmeztetesek** (`bootinfo.c`, `pmm.c`): `bootlog_warn` `[WARN]` badge
  es idobelyeg a regi bootinfo / hianyzo E820 esetekre.
- **Tesztelheto panik** (`cmd_teszt.c`): `osszeomlas <div0|ud|gp|pf|panik>` elobb jelzi,
  melyik panik-kepernyot probalja ki; a `panik` kozvetlenul a szoftveres panik-utat mutatja.

## 0.11.4 - MonFS fajlrendszer atvizsgalasa: adatbiztonsag, errno, puffervedelem
- **Superblock-ellenorzes es kompatibilitas** (`monfs.c`): a csatolas elott teljes geometriai
  validacio (tartomanyok, meretek, inode-/bitmap-fedettség, verzió) es ellenorzoosszeg;
  serult, de `MONFS_MAGIC`-gal rendelkezo lemeznel `[WARN]` boot-uzenet. A klaszikus
  (56..63 kihagyott) checksum-formatot olvasva elfogadja, de minden iras a kanonikus v2
  (csak 56..59 kihagyott) formatot hasznalja, igy a korabbi kernel/host tool felől is
  visszafele kompatibilis marad. `monfs_info()` a PISZKOS allapotnal `fsck auto`-t javasol,
  a bootlog is figyelmeztet erre.
- **Tranzakcio-allapot** (`monfs.c`, `monfsck.c`): `monfs_journal_commit()` `DIRTY`-re allitja
  `sb.state`-et a naplo irasa elott, `CLEAN`-re a checkpoint utan; `abort()` a tranzakcio
  ELOtti allapotot allitja vissza (igy egy korabbi sikertelen replay PISZKOS jelzetet nem torli).
  Sikertelen replay eseten a FS csatolva marad PISZKOS allapotban, hogy az `fsck auto`
  helyre tudja allitani; a teljes, hiba nelkuli javitas a PISZKOS jelzetet torli es menti.
  `monfsck_journal_selftest()` a visszajatszast is `irq_lock` alatt hivja.
- **Biztonsagos formazas** (`monfs.c`): formazaskor a csatolas, a nyitott fajlok es a tranzakcio
  torlodik; a bitterkep es a gyokerkonyvtar elobb kerul kiirasra, a superblock csak legvégül,
  igy a felbeszakadt formazas nem hagy hasznalhatonak tuno, de ures lemezt. Ellenorzi a bitmap
  fedettsegét is; hiba eseten `sb.magic = 0`.
- **Kozos munkapufferek vedelme** (`monfs.c`): `monfs_read`, `monfs_readdir` es `monfs_close`
  is `irq_lock`-ot vesz (a syscall preempcioval fut, a statikus 4 KB-os pufferek maskepp
  osszekeveredhetnek). `monfs_read` tulcsordulas-biztos hosszklampingot kapott,
  `monfs_write` a 32 bites fajlmeret-hatart ellenorzi.
- **Konsekvens negativ errno-k** (`abi.h`, `kerrno.c`, `monfs.c`, `syscall.c`, `loader.c`):
  `E_EXIST` (mar letezo nev), `E_ISDIR` (konyvtar/fajl utkozes), `E_BADF`, `E_MFILE`,
  `E_NAMETOOLONG`, `E_PERM`, `E_NOENT`, `E_INVAL`, `E_IO`, `E_NOMEM`. A `resolve_path`
  es minden nyilvanos muvelet pontos kodot ad vissza; a syscall es a betolto tovabbadja,
  a regi `< 0` vizsgalatok valtozatlanul mukodnek. `monfs_create` a mode-ertekest is
  ellenorzi, `monfs_write` reszleges irasnal a kiirt bajtszamot (POSIX), nem `-1`-et ad.
- **Torlesi vedelmek** (`monfs.c`): nem torolheto a gyoker, a nem ures konyvtar, es a
  jelenleg nyitott inode (use-after-free elkerulese); a `cmd_fs.c` `ir` parancsa az uj
  tartalmat `monfs_replace_file()`-fal csereli ki egyetlen tranzakcioban, igy hiba eseten
  a regi fajl erintetlen marad, konyvtart pedig nem cserel le fajlra.
- **Felhasznaloi hibaustenetek** (`cmd_fs.c`): `mkdir`, `ls`, `ir`, `olvas`, `rm` a konkret
  magyar errno-szoveget mutatja.
- **Ellenorzes**: `t_monfs`, `t_crash` (357 osszeomlasi pont), `t_syscall`, `t_fsck`
  (273 ellenorzes), `monfs_tool` mkfs/put/get/fsck, valamint negativ errno es ket
  checksum-formatu superblock kompatibilitasi proba: mind rendben.

## 0.11.5 - stage1 meret (CI: `.org 446` hiba)
- `src/boot/stage1.S` kód+adat része 474 bajtra nőtt, túllépte az MBR 446 bajtos
  határát, ezért a `make all` `.org backwards` assembler-hibával leállt.
- Az EDD DAP struktúra most közvetlenül a `chunk`, `dest_seg` és `cur_lba`
  változókra esik (16 bajt, nincs 6 szektorolási `mov` másolás), az EDD-jelző
  a BP regiszterben él, a felesleges `xor di,di` és a hosszú hibaüzenetek
  rövidült → 436 bajt (10 bajt tartalék a partíciótábla előtt); a `Hibas stage2`
  üzenet megmaradt a boot-teszt miatt.
- Ellenőrzés: `as --32 --defsym SECTORS=248` = 512 bajt, `0xAA55` a 510. bajton;
  `nasm -f bin -DSECTORS=248 src/boot/stage2.asm` = 1024 bajt;
  `tesztek/boot_emu.py`: 4499 ellenőrzés, 0 hiba; `tesztek/futtat.sh`: mind rendben.
- `src/drivers/pit.c`: hiányzott `#include "kernel/irq.h"` az `irq_kernel_state()`
  híváshoz (a `main`-ről örökölt fordítási hiba), pótolva.

## 0.11.6 - CodeRabbit PR-#2 észrevételek (megszakítás, boot, PMM, MonFS)
- **IRQ szegmens-mentés** (`irq.h`, `pit.c`, `keyboard.c`): a közvetlenül IDT-be
  regisztrált IRQ0/IRQ1 kezelők `0x10`-re állították DS/ES/FS/GS-t, de `iret` előtt
  nem állították vissza a megszakított ring-3 folyamat szelektorait → a következő
  felhasználói memóriaelérés `#GP`-t okozott. Most `IRQ_WRAPPER()` assembly burkoló
  menti vissza a szelektorokat (és `cld`-zik), majd `iret` előtt visszaállítja őket,
  a C handler sima függvényként kapja a CPU-keretet.
- **E801 két tartomány** (`stage2.asm`): az E801 AX (1M..16M KB) és BX (16M feletti
  64 KB blokkok) értékeit külön szintetikus E820-bejegyzésként adjuk ki, így a
  15–16 MiB lyuk nem lesz allokálható; a 88h fallback továbbra is egybefüggő tartományt
  ír le. Közös `add_e820_entry` segéd.
- **PMM biztonságos fallback** (`pmm.c`): ha firmware nem igazolt magas memóriát,
  nem feltételezünk 1M..16M RAM-ot; 0 szabad keretnél `[WARN]` hiba jelzése.
- **`mem_info` bootinfo-védelem** (`mem.c`): érvénytelen bootinfo / E820 flag nélkül
  nem olvassa a `0x5020`-nál lévő táblát (régi stage2-nél ott attribútum áll).
- **MonFS**: superblock-írás kanonikus v2 checksummal (visszamenőlegesen kompatibilis),
  `abort()` megőrzi a tranzakció előtti PISZKOS állapotot, `fsck auto` sikeres teljes
  javítás után törli és menti azt; új `monfs_replace_file()` atomi felülírás
  (`cmd_fs.c` `ir`), amely konyvtarcélt `-E_ISDIR`-rel utasít el és hiba esetén
  megőrzi a régi tartalmat.
- **Panic-kepernyő** (`panic.c`): `#SX` a 30. vektorra került (31: fenntartott), és a
  80 karakteres keretsorok után nincs felesleges `\n` (nem görgeti ki a felső szegélyt),
  és a cím beigazítása is az 80 oszlopos kerethez igazodik.
- **Dokumentáció**: `JAVITASOK.md` konzol-szerializációs állítása darabszintűre pontosítva.

## 0.12.0 - video driver javitas, VGA 13h grafika, felhasznaloi grafikus API
- **Szoveges konzol allapot-szinkron** (`vga.c`, `screen.c`): a `kprintf`/`vga_putc` és a `scr_*`
  fuggvenyek kulon szoftveres kurzor- és szinallapotot tartottak, igy a ket utvonal keverese
  szetcsuszott kurzort és szinet eredmenyezett. A `scr_*` most minden writing muveletet
  `vga_begin()`/`vga_end()` (IRQ + preemptcio-tilt) alatt vegez, es a CRTC-kurzort mindig
  szinkronizalja (rejtett kurzor eseten is); `vga_put_at` szinten `vga_begin()`-t hasznal
  `irq_lock()` helyett. A `scr_scroll` tobb nem engedi el kozben a zarolast (`scr_scroll_locked`),
  igy a gorgetes kozben nem csuszhat be masik folyamat; uj `scr_save_state()`/`scr_restore_state()`
  es `vga_text_save()`/`vga_text_restore()`/`vga_cursor_save()`/`vga_cursor_restore()`/
  `vga_cursor_pos()` a grafikus modbol valo visszatereshez (a kurzor szoftveres allapota
  rejtett kurzor eseten is megmarad).
- **VGA 13h grafikus vezerlo** (`drivers/video.c`, `drivers/video.h`): 320x200 / 256 szin,
  BIOS-hivas nelkul kozvetlenül a VGA regiszterekbol beallitott modus, 0xA0000 linearis
  framebuffer, 16 EGA + 6x6x6 RGB + szurke paletta, 5x7 bitmap font. Primitvek:
  `video_clear`, `video_pixel`, `video_pixel_get`, `video_rect`, `video_frame`, `video_line`
  (pontos Cohen-Sutherland levagassal es 64 bites koztes szamitassal a 32 bites
  tulcsordulas ellen), `video_text`, `video_demo`. `video_enter()` a teljes VGA-allapotot
  (szoveges memoria, regiszterek, DAC paletta, CRTC kurzor) elmenti; `video_exit()` mindet
  visszaallitja, igy nincs szukseg BIOS-ra.
- **Belépési pontok**: `grafika` / `gfx` shell parancs (ESC/q: vissza), `make GFXBOOT=1`
  (stage2 `BOOTINFO_FLAG_GFXBOOT`, azonnali grafikus inditas), illetve `/etc/autostart`
  soraként a `grafika` parancs.
- **Bootinfo v2** (`bootinfo.h`, `stage2.asm`): a regi 0..0x31F elrendezes valtozatlan,
  a `0x320`-nal uj `bootinfo_video` (BIOS modus, oszlop, sor, VGA jelenlet) és
  `BOOTINFO_FLAG_VIDEO`/`BOOTINFO_FLAG_GFXBOOT`; `bootinfo_valid()` v1-et is elfogad.
- **int 0x80 grafikus rendszerhivasok** (`abi.h`, `syscall.c`, `user/ulib.h`):
  `SYS_VIDEO_INFO..SYS_VIDEO_TEXT` (11..18), `u_video_info/enter/exit/clear/pixel/line/rect/text`.
  Csak az eloter folyamat foglalhatja el a modot, a rajzolasi hivasok a tulajdonoshoz
  kottak (`-E_PERM` / `-E_INVAL`), a tulajdonos kilepesekor a kernel visszaallitja
  a szoveges konzolt. `u_video_text` szovege `strncpy_from_user`-vel masolodik.
- **Minta alkalmazas** (`apps/rajz.c`): onallo felhasznaloi grafikus program (`futtat rajz`).
- **Ellenorzes**: `tesztek/t_video.c` (47 ellenorzes + 400 determinista fuzz-person,
  ASan/UBSan), `tesztek/t_stage2.py` (GFXBOOT/bootinfo ABI), `tesztek/t_syscall.c`
  (tulajdonosi és pointer-vedelem), `tesztek/futtat.sh`, `boot_emu.py`.
