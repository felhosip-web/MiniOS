/* MiniOS - Stage 1 MBR Boot Sector (max 446 bajt), GNU as (Intel syntax), 16-bit real mode.
   Csak a Stage 2-t (2 szektor, LBA 1) tölti be a 0x7E00 címre, majd ugrás oda.
   A bonyolult darabolt olvasás, EDD/CHS, DMA-határok és kernel-betöltés mind a Stage 2 feladata! */

    .code16
    .intel_syntax noprefix
    .text
    .globl _start

_start:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti

    mov [boot_drive], dl            /* BIOS DL = boot lemez */

    /* Olvassuk be a Stage 2-t (2 szektor az LBA 1-rol) a 0x7E00-ra (ES:BX = 0x07E0:0x0000) */
    mov ax, 0x07E0
    mov es, ax
    xor bx, bx                      /* ES:BX = 0x07E0:0x0000 -> 0x7E00 */

    mov ah, 0x02                    /* BIOS read sectors */
    mov al, 2                       /* 2 szektor (Stage 2) */
    mov ch, 0                       /* Cylinder 0 */
    mov cl, 2                       /* Sector 2 (LBA 1, mivel az LBA 0 az MBR) */
    mov dh, 0                       /* Head 0 */
    mov dl, [boot_drive]
    int 0x13
    jc boot_fail

    /* Ugras a Stage 2-re */
    mov dl, [boot_drive]
    jmp 0x0000:0x7E00

boot_fail:
    mov si, offset msg_err
    call print
hang:
    cli
    hlt
    jmp hang

print:
    lodsb
    test al, al
    jz 1f
    mov ah, 0x0E
    xor bh, bh
    int 0x10
    jmp print
1:  ret

boot_drive: .byte 0
msg_err:    .asciz "Boot hiba!"

    .org 446
    .word 0xAA55
