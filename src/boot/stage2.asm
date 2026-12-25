[org 0x7E00]
[bits 16]

stage2:
    call detect_memory
    cli
    lgdt [gdt_descriptor]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp CODE_SEG:pm_start

detect_memory:
    xor ax, ax
    mov es, ax
    mov dword [0x5000], 0
    mov di, 0x5004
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
    inc bp
    add di, 24
    cmp bp, 32
    jae .done
.skip:
    test ebx, ebx
    jnz .next
.done:
    mov [0x5000], bp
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

    call 0x8200

.halt:
    hlt
    jmp .halt

times 1024 - ($ - $$) db 0
