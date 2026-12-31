# Betoltes (stage1 -> stage2 -> kernel)

    LBA 0        stage1 (boot szektor, 512 bajt, src/boot/stage1.S, GNU as)   -> 0x7C00
    LBA 1-2      stage2 (src/boot/stage2.asm, NASM)                            -> 0x7E00
    LBA 3...     kernel                                                        -> 0x8200
    Betoltes:    SECTORS (Makefile) szektor a 0x7E00 cimre (stage2 + kernel)

## A stage1 betolto (miert nem egyetlen BIOS-hivas)
Egyetlen nagy olvasas tobb BIOS-szabalyt serthet: egy hivas legfeljebb 127 szektor (egyes BIOS-oknal kevesebb), CHS-nel a hivas nem
leptheti at a savhatart, es a cel-puffer nem leptheti at a 64 KiB-os fizikai (DMA) hatart - a 0x7E00-tol indulo betoltes a 0x10000
hatart mindig atlepne. Ezert a stage1 **darabonkent** tolt:

- darabmeret: legfeljebb 32 szektor, es legfeljebb a kovetkezo 64 KiB-os hatarig; CHS-modban legfeljebb a sav vegeig
- ha a BIOS tamogatja (merevlemez): kiterjesztett LBA-olvasas (int 13h/42h); kulonben CHS, a geometria az int 13h/08h-bol
- darabonkent 3 probalkozas, kozben lemez-ujrainditassal; tartos hiba eseten `Lemezhiba 0x<BIOS-kod>` es megallas
- haladasjelzes: `>` indulaskor, egy `.` darabonkent
- a kod+adat az MBR 446. bajtja ele fer (az assembler `.org 446` vedi: 442 bajtot hasznal), igy a `telepit` altal megorzott
  particiotabla nem serul

## Stage2 (valos mod -> vedett mod)
- `cld` + szegmensek + ideiglenes verem beallitasa; a BIOS `DL` (boot drive) megorzese.
- **Bootinfo** (`0x5000`, `kernel/bootinfo.h`): magic+verzio (v2), boot_drive, memoria-informacio,
  E820 tabla (max 32, `0x20..0x31F`), majd `0x320`-nal `bootinfo_video` (BIOS videomodus,
  oszlopok, sorok, VGA jelenlet) és `BOOTINFO_FLAG_VIDEO` / `BOOTINFO_FLAG_GFXBOOT`.
  A regi 0..0x31F elrendezes valtozatlan, a kernel v1 bootinfot is elfogad.
  Stabil ABI: kesobbi EFI/64 bites boot ut is kitoltheti ugyanezt a blokkot.
- **Grafikus inditas**: `make GFXBOOT=1` a stage2 utolso bajtjaba `G`-t ir, amire a stage2
  beallitja a `BOOTINFO_FLAG_GFXBOOT` jelzetet; a kernel a shell elott egybol a
  320x200/256 szines VGA 13h demo-kepernyon indul (ESC/q: vissza a szoveges shellbe).
  Ugyanez elerheto a csatolt lemez `/etc/autostart` fajlaba irt `grafika` sorral is.
- **Memoria-felismeres**: E820 (`int 15h/E820`) eloszor; ha nincs, fallback `E801h`, majd `88h`. Fallback eseten
  a stage2 szintetikus, E820-kompatibilis bejegyzeseket is gyart (1M alatt + 1M felett), hogy a PMM-nek egységes bemenete legyen.
- GDT, PE bit, `jmp CODE_SEG:pm_start`, `ESP=0x90000`, majd `call 0x8200`.

## Ellenorzes (tesztek/boot_emu.py, QEMU nelkul)
A tenyleges, lefordított 512 bajtos szektort egy valos modu x86-emulator futtatja szigoru BIOS-modellen: 17 betoltesi meret (1..700 szektor)
x ~50 BIOS-beallitas (EDD / CHS, 11 lemezgeometria, floppy, 127/63/32 szektoros BIOS-korlat, tranziens hibak, particiotabla-felulirt MBR),
a betoltott tartalmat bajtra egyezteti a lemezzel. A BIOS-modell elutasitja: korlaton feluli szektorszam, savhatar-atlepes, 64 KiB-hatar-atlepes.
Elrontott valtozatok (nagy darab, DMA-hatar-kezeles nelkul, savhatar-kezeles nelkul, ujraprobalkozas nelkul) bukasra vannak bizonyitva.
Extra: a stage2 'M2' magic-ellenorzes (rossz kepre megall) es a stage2.bin sanity (meret/magic), ha elerheto `nasm`.
Fontos: ez emulator + BIOS-modell, nem valodi BIOS; a QEMU-s / valodi gepes inditas tovabbra is a te probad.

Ellenorzes: `python3 tesztek/t_stage2.py src/boot/stage2.asm` a GFXBOOT kapcsolot, a verziot
és a video-mezok cimet ellenorzi a tenyleges NASM-kodbol.

Fordítas: `make` (a stage1-hez `as`+`ld`, a stage2-hoz `nasm`), `make GFXBOOT=1` grafikus
inditashoz. SECTORS legfeljebb 900.
