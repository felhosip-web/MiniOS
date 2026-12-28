[org 0x7E00]
[bits 16]

; MiniOS Stage 2 - Teljes Betöltő
; Funkciók:
;  - Boot drive mentése és Stage 2 magic ellenőrzése ('M2').
;  - EDD (LBA 42h) és CHS támogatás detektálása.
;  - Darabolt lemezolvasás (64 KiB DMA-határok, sávhatárok, 3 újrapróbálkozás hiba esetén).
;  - A Kernel betöltése a 0x8200 címre (SECTORS méretben).
;  - Bootinfo kitöltése (0x5000) és E820 / E801 / 88h memória-felismerés.
;  - Váltás védett módba (Protected Mode), GDT betöltése, ugrás a kernelre (0x8200).

BOOTINFO_ADDR  equ 0x5000
BOOTINFO_MAGIC equ 0x544F424D      ; 'MBOT'
LOAD_SEG       equ 0x0820          ; 0x8200 / 16 (ide kerül a kernel)
MAX_CHUNK      equ 32

stage2:
    jmp short stage2_start
    db 'M2'                         ; Stage 1 által ellenőrizhető magic
stage2_start:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00                  ; Ideiglenes verem
    mov [boot_drive], dl            

    mov al, '>'
    call putc

    ; Bootinfo inicializálása
    call init_bootinfo
    mov dl, [boot_drive]
    movzx eax, dl
    mov [BOOTINFO_ADDR + 12], eax   ; boot_drive

    ; Memória detektálás (E820 / fallback)
    call detect_memory
    call detect_memory_fallback

    ; Lemezolvasási előkészületek: EDD támogatás ellenőrzése merevlemezen
    mov dl, [boot_drive]
    test dl, 0x80
    jz .use_chs
    mov ah, 0x41
    mov bx, 0x55AA
    int 0x13
    jc .use_chs
    cmp bx, 0xAA55
    jne .use_chs
    test cl, 1
    jz .use_chs
    mov byte [use_edd], 1
    jmp .load_kernel

.use_chs:
    mov dl, [boot_drive]
    mov ah, 0x08
    xor di, di
    int 0x13
    jc .fail
    and cl, 0x3F
    xor ch, ch
    mov [spt], cx
    mov dl, dh
    xor dh, dh
    inc dx
    mov [heads], dx
    test cx, cx
    jz .fail

.load_kernel:
    ; A kernel az LBA 3-tól kezdődik (LBA 0 = MBR, LBA 1-2 = Stage 2)
    mov word [cur_lba], 3
    mov word [dest_seg], LOAD_SEG
    ; SECTORS meghatározása (vagy fix 240, vagy dinamikus)
    mov word [rem], 240             ; Alapértelmezett kernel méret szektorokban

.next_chunk:
    mov ax, [rem]
    test ax, ax
    jz .load_done
    cmp ax, MAX_CHUNK
    jbe .chunk_ok
    mov ax, MAX_CHUNK
.chunk_ok:
    ; 64 KiB-os DMA-határ ellenőrzése
    mov bx, [dest_seg]
    and bx, 0x0FFF
    mov cx, 0x1000
    sub cx, bx
    shr cx, 5
    cmp ax, cx
    jbe .dma_ok
    mov ax, cx
.dma_ok:
    cmp byte [use_edd], 0
    jne .edd_chunk_set
    ; CHS: legfeljebb a sáv végéig
    push ax
    mov ax, [cur_lba]
    xor dx, dx
    div word [spt]                  ; dx = lba % spt
    mov bx, [spt]
    sub bx, dx
    pop ax
    cmp ax, bx
    jbe .edd_chunk_set
    mov ax, bx

.edd_chunk_set:
    mov [chunk], ax
    mov byte [tries], 3

.retry_read:
    mov dl, [boot_drive]
    cmp byte [use_edd], 0
    je .chs_read
    
    ; EDD (Int 13h / AH=42h) olvasás
    mov ax, [chunk]
    mov [dap_count], ax
    mov ax, [dest_seg]
    mov [dap_seg], ax
    mov ax, [cur_lba]
    mov [dap_lba], ax
    mov si, dap
    mov ah, 0x42
    int 0x13
    jmp .check_read

.chs_read:
    mov ax, [cur_lba]
    xor dx, dx
    div word [spt]                  ; ax = cilinder, dx = lba % spt
    inc dx
    mov cl, dl                      ; szektor (1-től)
    xor dx, dx
    div word [heads]                ; ax = cilinder, dx = fej
    mov ch, al                      ; cilinder alsó 8 bit
    mov bl, ah
    and bl, 3
    shl bl, 6
    or cl, bl                       ; cilinder felső 2 bit
    mov dh, dl                      ; fej
    mov dl, [boot_drive]
    mov bx, [dest_seg]
    mov es, bx
    xor bx, bx
    mov al, byte [chunk]
    mov ah, 0x02
    int 0x13

.check_read:
    jnc .read_ok
    ; Hiba esetén lemez újraindítása (Int 13h / AH=00h)
    xor ax, ax
    mov dl, [boot_drive]
    int 0x13
    dec byte [tries]
    jnz .retry_read
    jmp .fail

.read_ok:
    mov ax, [chunk]
    sub [rem], ax
    add [cur_lba], ax
    shl ax, 5                       ; 1 szektor = 32 paragrafus
    add [dest_seg], ax
    mov al, '.'
    call putc
    jmp .next_chunk

.load_done:
    ; Ugrás Védett Módba és a Kernel indítása (0x8200)
    cli
    lgdt [gdt_descriptor]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp CODE_SEG:pm_start

.fail:
    mov si, msg_err
    call print
.halt:
    cli
    hlt
    jmp .halt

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

init_bootinfo:
    mov di, BOOTINFO_ADDR
    mov cx, 16
    xor eax, eax
    rep stosd
    mov dword [BOOTINFO_ADDR + 0], BOOTINFO_MAGIC
    mov dword [BOOTINFO_ADDR + 4], 1
    mov dword [BOOTINFO_ADDR + 16], 640
    int 0x12
    jc .no_low
    test ax, ax
    jz .no_low
    movzx eax, ax
    mov [BOOTINFO_ADDR + 16], eax
.no_low:
    ret

detect_memory:
    mov di, BOOTINFO_ADDR + 32
    xor ebx, ebx
    xor bp, bp
.next:
    mov eax, 0xE820
    mov edx, 0x534D4150
    mov ecx, 24
    mov dword [es:di+20], 1
    int 0x15
    jc .done
    cmp eax, 0x534D4150
    jne .done
    jcxz .skip
    cmp ecx, 24
    jb .size_ok
    mov ecx, 24
.size_ok:
    inc bp
    add di, 24
    cmp bp, 32
    jae .full
.skip:
    test ebx, ebx
    jnz .next
    jmp .done
.full:
.done:
    mov [BOOTINFO_ADDR + 24], bp
    cmp bp, 0
    je .no_e820
    or dword [BOOTINFO_ADDR + 8], 1
.no_e820:
    ret

detect_memory_fallback:
    mov eax, [BOOTINFO_ADDR + 24]
    test eax, eax
    jnz .has_e820
    xor cx, cx
    xor dx, dx
    mov ax, 0xE801
    int 0x15
    jc .try_88
    mov si, ax
    or si, bx
    jnz .e801_got
    mov ax, cx
    mov bx, dx
.e801_got:
    test ax, ax
    jnz .e801_ok
    test bx, bx
    jz .try_88
.e801_ok:
    movzx eax, ax
    movzx ebx, bx
    shl ebx, 6
    add eax, ebx
    mov [BOOTINFO_ADDR + 20], eax
    or dword [BOOTINFO_ADDR + 8], 2
    call synth_e820_from_high
    ret
.try_88:
    mov ah, 0x88
    int 0x15
    jc .no_mem
    test ax, ax
    jz .no_mem
    movzx eax, ax
    mov [BOOTINFO_ADDR + 20], eax
    or dword [BOOTINFO_ADDR + 8], 2
    call synth_e820_from_high
.no_mem:
    ret
.has_e820:
    ret

synth_e820_from_high:
    ret

gdt_start:
    dq 0
gdt_code:
    dw 0xFFFF, 0x0000
    db 0x00
    db 10011010b
    db 11001111b
    db 0x00
gdt_data:
    dw 0xFFFF, 0x0000
    db 0x00
    db 10010010b
    db 11001111b
    db 0x00
gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1
    dd gdt_start

CODE_SEG equ gdt_code - gdt_start
DATA_SEG equ gdt_data - gdt_start

[bits 32]
pm_start:
    mov ax, DATA_SEG
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000
    cld

    ; Ugrás a kernelre (0x8200)
    call 0x8200

.halt:
    cli
    hlt
    jmp .halt

boot_drive: db 0
use_edd:    db 0
tries:      db 0
spt:        dw 0
heads:      dw 0
rem:        dw 0
cur_lba:    dw 0
dest_seg:   dw 0
chunk:      dw 0
msg_err:    asciz "\r\nLemezhiba!"
dap:        db 0x10, 0
dap_count:  dw 0
dap_off:    dw 0
dap_seg:    dw 0
dap_lba:    dd 0, 0

times 1024 - ($ - $$) db 0
