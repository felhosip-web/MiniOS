/* MiniOS - 1. szint: boot szektor (512 bajt), GNU as (Intel szintaxis), 16 bites mod.

   Betolti a lemez 2. szektorjatol (LBA 1) a stage2-t es a kernelt (SECTORS db szektor) a 0x7E00 cimre.

   A BIOS-szerzodes betartasa (egyetlen nagy hivas helyett darabokban olvas):
     - egy hivasban legfeljebb MAX_CHUNK (32) szektor (a BIOS-ok 127, regebbiek 63/17 felett nem biztosak)
     - CHS-modban egy hivas nem leptheti at a savhatart (a szektorszam a sav vegeig tarthat)
     - egyik darab sem leptheti at a 64 KiB-os (0x10000-szeres) fizikai DMA-hatart
     - kiterjesztett (LBA, int 13h/42h) olvasas, ha a BIOS tamogatja (merevlemez); kulonben CHS,
       a geometria az int 13h/08h-bol (szektor/sav, fejek szama)
     - darabonkent 3 probalkozas, kozben lemez-ujrainditassal (int 13h/00h)
     - betoltes utan ellenorzi a stage2 magic-et ('M2' a 0x7E02-n); hiba eseten megall
   A kod+adat az MBR 446. bajtja ele fer (utana particiotabla van, a telepit megorzi).
   A SECTORS erteket a Makefile adja: as --defsym SECTORS=...  */

    .code16
    .intel_syntax noprefix
    .text
    .globl _start

    .ifndef SECTORS
    .set SECTORS, 248
    .endif
    .set LOAD_SEG, 0x07E0           /* 0x7E00 / 16 */
    .set MAX_CHUNK, 32

_start:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov [boot_drive], dl            /* a BIOS DL-ben adja a boot lemez szamat */

    mov al, '>'                     /* a stage1 elindult */
    call putc

    mov word ptr [rem], SECTORS
    mov word ptr [cur_lba], 1       /* a stage2 a 2. szektorban kezdodik */
    mov word ptr [dest_seg], LOAD_SEG

    /* kiterjesztett olvasas (LBA) tamogatasa? csak merevlemezen (DL >= 0x80) */
    mov dl, [boot_drive]
    test dl, 0x80
    jz use_chs
    mov ah, 0x41
    mov bx, 0x55AA
    int 0x13
    jc use_chs
    cmp bx, 0xAA55
    jne use_chs
    test cl, 1
    jz use_chs
    mov bp, 1
    jmp next_chunk

use_chs:                            /* geometria: CL(0-5) = szektor/sav, DH = utolso fej */
    mov dl, [boot_drive]
    mov ah, 0x08
    int 0x13
    xor bp, bp                      /* BP = EDD-flag (0: CHS, 1: LBA); BIOS utan is biztos 0 */
    jc fail_ah
    and cl, 0x3F
    xor ch, ch
    mov [spt], cx
    mov dl, dh
    xor dh, dh
    inc dx
    mov [heads], dx
    test cx, cx
    jz fail

next_chunk:
    mov ax, [rem]
    test ax, ax
    jz done
    cmp ax, MAX_CHUNK
    jbe 1f
    mov ax, MAX_CHUNK
1:  /* 64 KiB-os DMA-hatar: a hatarig hatralevo szektorok = (0x1000 - (dest_seg & 0xFFF)) / 32 */
    mov bx, [dest_seg]
    and bx, 0x0FFF
    mov cx, 0x1000
    sub cx, bx
    shr cx, 5
    cmp ax, cx
    jbe 2f
    mov ax, cx
2:  test bp, bp
    jne 3f
    /* CHS: legfeljebb a sav vegeig (spt - lba % spt) */
    push ax
    mov ax, [cur_lba]
    xor dx, dx
    div word ptr [spt]              /* dx = lba % spt */
    mov bx, [spt]
    sub bx, dx
    pop ax
    cmp ax, bx
    jbe 3f
    mov ax, bx
3:  mov [chunk], ax
    mov byte ptr [tries], 3

retry:
    mov dl, [boot_drive]
    test bp, bp
    je chs_read
    /* A DAP mezoi kozvetlenul a chunk / dest_seg / cur_lba valtozokra esnek (lasd lent),
       ezert nincs szukseg masolasra. */
    mov si, offset dap
    mov ah, 0x42
    int 0x13
    jmp check

chs_read:
    mov ax, [cur_lba]
    xor dx, dx
    div word ptr [spt]              /* ax = savindex, dx = lba % spt */
    inc dx
    mov cl, dl                      /* szektor (1-tol) */
    xor dx, dx
    div word ptr [heads]            /* ax = cilinder, dx = fej */
    mov ch, al                      /* cilinder also 8 bit */
    mov bl, ah
    and bl, 3
    shl bl, 6
    or cl, bl                       /* cilinder felso 2 bit a CL 6-7. bitjen */
    mov dh, dl                      /* fej */
    mov dl, [boot_drive]
    mov bx, [dest_seg]
    mov es, bx
    xor bx, bx
    mov al, byte ptr [chunk]
    mov ah, 0x02
    int 0x13

check:
    jnc ok
    mov [errcode], ah               /* a BIOS hibakodja */
    xor ax, ax
    mov dl, [boot_drive]
    int 0x13                        /* lemez ujrainditasa, majd ujra */
    dec byte ptr [tries]
    jnz retry
    jmp fail

ok:
    mov ax, [chunk]
    sub [rem], ax
    add [cur_lba], ax
    shl ax, 5                       /* szektor = 32 paragrafus */
    add [dest_seg], ax
    mov al, '.'                     /* haladas-jelzes */
    call putc
    jmp next_chunk

done:
    /* a stage2 fejlecenek ellenorzese: a kep biztosan oda kerult-e */
    mov ax, [0x7E02]
    cmp ax, 0x324D                  /* 'M2' little-endian */
    je jump_stage2
    mov si, offset msg_stage2
    call print
    jmp halt

jump_stage2:
    mov dl, [boot_drive]
    jmp 0x0000:0x7E00               /* ugras a stage2-re (az ES/DS-t ott allitja be) */

fail_ah:
    mov [errcode], ah
fail:
    mov si, offset msg_err
    call print
    mov al, [errcode]
    mov bl, al
    shr al, 4
    call hexdigit
    mov al, bl
    and al, 0x0F
    call hexdigit
halt:
    cli
    hlt
    jmp halt

hexdigit:
    add al, '0'
    cmp al, '9'
    jbe putc
    add al, 7
putc:
    mov ah, 0x0E
    xor bh, bh
    int 0x10
    ret

print:
    lodsb
    test al, al
    jz 1f
    call putc
    jmp print
1:  ret

boot_drive: .byte 0
tries:      .byte 0
errcode:    .byte 0
spt:        .word 0
heads:      .word 0
rem:        .word 0

/* EDD DAP (16 bajt): a darabszam, a cel-szegmens es a 64 bites LBA kozvetlenul
   a CHS-utvonal altal is hasznalt valtozok, igy az int 13h/42h nem igényel masolast. */
dap:        .byte 0x10, 0           /* DAP merete, fenntartott */
chunk:      .word 0                 /* +2: szektorszam */
dap_off:    .word 0                 /* +4: cel-eltolas = 0 */
dest_seg:   .word 0                 /* +6: cel-szegmens */
cur_lba:    .long 0, 0              /* +8: 64 bites LBA (felső szó mindig 0) */

msg_err:    .asciz "\r\nHiba 0x"
msg_stage2: .asciz "\r\nHibas stage2"

    /* A boot-kod terulete az MBR 446. bajtjaig tart: utana a particiotabla van (a telepit megorzi).
       A .org hibaval all le, ha a kod+adat tulnyulna ezen ("attempt to move .org backwards"). */
    .org 446

    .org 510
    .word 0xAA55
