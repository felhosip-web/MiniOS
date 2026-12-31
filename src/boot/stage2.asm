[org 0x7E00]
[bits 16]

; MiniOS stage2
; Szerzodes:
;  - stage1 betolti a stage2-t (LBA1, 2 szektor) es a kernelt (LBA3..) ide, majd ugrik 0x0000:0x7E00-ra, DL=boot drive.
;  - stage2 bootinfo-t tolt ki 0x5000-nal (lasd kernel/bootinfo.h), felismeri a memoriat (E820 -> E801 -> 88h),
;    atvalt vedett modba, majd meghivja a kernelt 0x8200-nal. A kernel visszaterese eseten megall.
;  - A bootinfo magic/verzio stabil ABI: EFI/64 bites atallasnal is ez marad a kezdeti atadasi pont.

BOOTINFO_ADDR  equ 0x5000
BOOTINFO_MAGIC equ 0x544F424D      ; 'MBOT' little-endian

stage2:
    jmp short stage2_start
    db 'M2'                         ; stage1 altal ellenorizheto magic (offset 2-3)
stage2_start:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00                  ; ideiglenes verem a valos modu rutinokhoz
    push dx                         ; BIOS DL (boot drive) mentese

    call init_bootinfo
    pop dx
    movzx eax, dl
    mov [BOOTINFO_ADDR + 12], eax   ; boot_drive (init_bootinfo utan, mert az nullaz)

    call detect_memory
    call detect_memory_fallback
    call detect_video

    cli
    lgdt [gdt_descriptor]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp CODE_SEG:pm_start

init_bootinfo:
    ; bootinfo nullazasa (elso 64 bajt fejlec) + alapertelmezesek
    mov di, BOOTINFO_ADDR
    mov cx, 16                      ; 16 dword = 64 bajt
    xor eax, eax
    rep stosd
    mov dword [BOOTINFO_ADDR + 0], BOOTINFO_MAGIC
    mov dword [BOOTINFO_ADDR + 4], 2          ; version (video adatokkal bovitett ABI)
    mov dword [BOOTINFO_ADDR + 16], 640       ; mem_low_kb alapertek
    ; alacsony memoria (INT 12h, KB)
    int 0x12
    jc .no_low
    test ax, ax
    jz .no_low
    movzx eax, ax
    mov [BOOTINFO_ADDR + 16], eax
.no_low:
    ret

; ---- E820 memoria-terkep ----
detect_memory:
    mov di, BOOTINFO_ADDR + 32      ; e820 tabla
    xor ebx, ebx
    xor bp, bp                      ; bejegyzes-szamlalo
.next:
    mov eax, 0xE820
    mov edx, 0x534D4150             ; 'SMAP'
    mov ecx, 24
    mov dword [es:di+20], 1         ; ACPI 3.0 attr mezo alapertelmezese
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
    ; tabla megtelt: fogadjuk el amit kaptunk
.done:
    mov [BOOTINFO_ADDR + 24], bp    ; e820_count
    cmp bp, 0
    je .no_e820
    or dword [BOOTINFO_ADDR + 8], 1 ; flags: E820 valid
.no_e820:
    ret

; ---- Fallback: E801h, majd 88h; ha E820 nincs, szintetikus E820 bejegyzeseket is gyartunk ----
detect_memory_fallback:
    mov eax, [BOOTINFO_ADDR + 24]
    test eax, eax
    jnz .has_e820

    ; E801h
    xor cx, cx
    xor dx, dx
    mov ax, 0xE801
    int 0x15
    jc .try_88
    ; egyes BIOS-ok AX/BX-be, masok CX/DX-be adjak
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
    push ax                         ; E801 also tartomany: KB 1M..16M
    push bx                         ; E801 felso tartomany: 64KB blokkok 16M felett
    movzx eax, ax
    movzx ebx, bx
    shl ebx, 6                      ; 64KB blokkok -> KB (ossz, diagnosztikai)
    add eax, ebx
    mov [BOOTINFO_ADDR + 20], eax   ; mem_high_kb
    or dword [BOOTINFO_ADDR + 8], 2 ; flags: fallback mem info
    pop bx
    pop ax
    call synth_e820_from_e801       ; ket kulon tartomany, a 15..16M res nem epsz ki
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
    ret

.no_mem:
    ret

.has_e820:
    ; probaljunk mem_high_kb-t is kitolteni (nem kotelezo)
    xor cx, cx
    xor dx, dx
    mov ax, 0xE801
    int 0x15
    jc .done2
    mov si, ax
    or si, bx
    jnz .he_got
    mov ax, cx
    mov bx, dx
.he_got:
    movzx eax, ax
    movzx ebx, bx
    shl ebx, 6
    add eax, ebx
    mov [BOOTINFO_ADDR + 20], eax
.done2:
    ret

; szintetikus E820-bejegyzes hozzaadasa: eax=base, ebx=hossz (bajt), ecx=tipus
; di = tablalejaro mutato, bp = bejegyzes-szamlalo
add_e820_entry:
    mov dword [di+0], eax
    mov dword [di+4], 0
    mov dword [di+8], ebx
    mov dword [di+12], 0
    mov dword [di+16], ecx
    mov dword [di+20], 1
    add di, 24
    inc bp
    ret

; szintetikus E820 a low/high KB alapjan (88h fallback: 1M-tol folytonos)
synth_e820_from_high:
    mov di, BOOTINFO_ADDR + 32
    xor bp, bp
    mov ecx, [BOOTINFO_ADDR + 16]   ; low KB
    test ecx, ecx
    jz .no_low_entry
    xor eax, eax
    mov ebx, ecx
    shl ebx, 10                     ; bajt
    mov ecx, 1                      ; type = usable
    call add_e820_entry
.no_low_entry:
    mov ebx, [BOOTINFO_ADDR + 20]   ; high KB (1M felett, folytonos)
    test ebx, ebx
    jz synth_e820_finish
    shl ebx, 10
    mov eax, 0x00100000             ; base = 1MB
    mov ecx, 1
    call add_e820_entry
    jmp synth_e820_finish

; E801: AX = KB 1M..16M, BX = 64KB blokkok 16M felett; a ket tartomany kozotti
; 15..16M lyukat NEM szabad hasznalhatonak nyilvanitani.
synth_e820_from_e801:
    push ax
    push bx
    mov di, BOOTINFO_ADDR + 32
    xor bp, bp
    mov ecx, [BOOTINFO_ADDR + 16]   ; low KB
    test ecx, ecx
    jz .no_low_entry
    xor eax, eax
    mov ebx, ecx
    shl ebx, 10
    mov ecx, 1
    call add_e820_entry
.no_low_entry:
    pop bx
    pop ax
    movzx eax, ax
    shl eax, 10                     ; 1M..16M hossz bajtban
    test eax, eax
    jz .no_mid_entry
    mov ebx, eax                    ; length
    mov eax, 0x00100000             ; base = 1MB
    mov ecx, 1
    call add_e820_entry
.no_mid_entry:
    movzx ebx, bx
    shl ebx, 16                     ; 64KB blokkok -> bajt (16M felett)
    test ebx, ebx
    jz synth_e820_finish
    mov eax, 0x01000000             ; base = 16MB
    mov ecx, 1
    call add_e820_entry
    jmp synth_e820_finish

synth_e820_finish:
    mov [BOOTINFO_ADDR + 24], bp
    test bp, bp
    jz .none
    or dword [BOOTINFO_ADDR + 8], 5 ; flags: E820(szintetikus) + fallback
.none:
    ret

; Video-informacio a valos modbol: BIOS-modus, oszlop/sor szam, VGA jelenlet,
; valamint a GFXBOOT kapcsolo (stage2 utolso bajtja = 'G' -> indulaskor grafika).
detect_video:
    ; a video blokk (0x320..0x327, 8 bajt) teljes nullazasa, hogy a 16 bites
    ; mezok felso bajtja es a has_vga/pad is ismert erteku legyen
    mov di, BOOTINFO_ADDR + 0x320
    xor ax, ax
    mov cx, 4                       ; 4 szo = 8 bajt
    rep stosw
    mov ah, 0x0F
    int 0x10                        ; AL = modus, AH = oszlop, BH = aktualis lap
    mov [BOOTINFO_ADDR + 0x320], al ; video.mode
    mov [BOOTINFO_ADDR + 0x322], ah ; video.cols
    mov bl, [0x0484]                ; BDA: sorok szama - 1 (40:84)
    inc bl
    mov [BOOTINFO_ADDR + 0x324], bl ; video.rows
    mov ax, 0x1A00
    int 0x10                        ; VGA BIOS jelenlet: AL = 1Ah
    cmp al, 0x1A
    jne .no_vga
    mov byte [BOOTINFO_ADDR + 0x326], 1
.no_vga:
    or dword [BOOTINFO_ADDR + 8], 4 ; flags: video ervenyes
    cmp byte [gfxboot_flag], 0x47   ; 'G' -> grafikus indulasi opcio
    jne .no_gfxboot
    or dword [BOOTINFO_ADDR + 8], 8 ; flags: GFXBOOT
.no_gfxboot:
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

    ; kernel belepesi pont
    call 0x8200

.halt:
    cli
    hlt
    jmp .halt

times 0x3FF - ($ - $$) db 0         ; rogzitett hely: a stage2 utolso bajtja
gfxboot_flag:
%ifdef GFXBOOT
    db 0x47                         ; 'G': grafikus modban indul (BOOTINFO_FLAG_GFXBOOT)
%else
    db 0
%endif
times 1024 - ($ - $$) db 0
