#!/bin/sh
# Sajat MiniOS program forditasa onallo ELF fajlla (nem kerul a kernelbe).
# Hasznalat: mkapp.sh <kimenet.elf> <forras.c> [tovabbi.c ...]
# A program: #include "ulib.h", int main(int argc, char **argv). Lasd: PROGRAMOK.md
set -e
[ $# -ge 2 ] || { echo "hasznalat: mkapp.sh <kimenet.elf> <forras.c> [tovabbi.c ...]" >&2; exit 2; }
out="$1"; shift
CC="${CC:-gcc}"
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
mkdir -p "$(dirname "$out")"
$CC -m32 -c "$root/user/crt0.S" -o "$tmp/crt0.o"
objs=""
for src in "$@"; do
    o="$tmp/$(basename "${src%.c}").o"
    $CC -m32 -ffreestanding -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables \
        -mgeneral-regs-only -O2 -Wall -I"$root/user" -I"$root/src/kernel" -c "$src" -o "$o"
    objs="$objs $o"
done
ld -m elf_i386 -z max-page-size=4096 -T "$root/user/user.ld" -o "$out" "$tmp/crt0.o" $objs
echo "Kesz: $out ($(wc -c < "$out") bajt)"
