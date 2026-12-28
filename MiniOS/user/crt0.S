/* Felhasznaloi program indulasa: a kernel a stack tetejere argc-t, utana az argv tombot rakja. */
    .text
    .globl _start
_start:
    xorl %ebp, %ebp
    movl (%esp), %eax          /* argc */
    leal 4(%esp), %ebx         /* argv */
    pushl %ebx
    pushl %eax
    call main
    addl $8, %esp
    movl %eax, %ebx            /* kilepesi kod */
    movl $1, %eax              /* SYS_EXIT */
    int $0x80
1:  jmp 1b

    .section .note.GNU-stack,"",@progbits
