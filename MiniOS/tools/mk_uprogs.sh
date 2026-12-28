#!/bin/sh
# A beagyazott felhasznaloi programok tablajat generalja (build/uprogs.c).
# Hasznalat: mk_uprogs.sh <kimenet.c> <program>...
out="$1"; shift
{
    printf '%s\n' '/* GENERALT - ne szerkeszd */'
    printf '%s\n' '#include "kernel/progs.h"'
    for p in "$@"; do
        printf '%s\n' "__asm__(\".section .rodata\\n.balign 4\\n.globl uprog_${p}_start\\nuprog_${p}_start:\\n.incbin \\\"build/user/${p}.elf\\\"\\n.globl uprog_${p}_end\\nuprog_${p}_end:\\n.previous\\n\");"
        printf '%s\n' "extern const unsigned char uprog_${p}_start[], uprog_${p}_end[];"
    done
    printf '%s\n' 'const struct builtin_prog builtin_progs[] = {'
    for p in "$@"; do printf '%s\n' "    { \"$p\", uprog_${p}_start, uprog_${p}_end },"; done
    printf '%s\n' '};'
    printf '%s\n' "const unsigned builtin_prog_count = $#;"
} > "$out"
