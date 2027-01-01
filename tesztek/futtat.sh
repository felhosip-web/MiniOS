#!/bin/bash
# MiniOS gazdagepes tesztek (QEMU nelkul): fajlrendszer + naplo, cimter, ELF-betolto,
# felhasznaloi hozzaferes, rendszerhivasok. Hasznalat: cd tesztek && bash futtat.sh
set -euo pipefail
D="-Dmemset=km_memset -Dmemcpy=km_memcpy -Dmemcmp=km_memcmp -Dmemmove=km_memmove"
S=../src
U=../user

# a felhasznaloi programok ELF-jei (ugyanazzal a forditasi modszerrel, mint a Makefile)
mkdir -p elfek
gcc -m32 -c $U/crt0.S -o elfek/crt0.o
for p in hello szamol fajl hiba; do
    gcc -m32 -ffreestanding -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables \
        -mgeneral-regs-only -O2 -Wall -I$S/kernel -c $U/$p.c -o elfek/$p.o
    ld -m elf_i386 -z max-page-size=4096 -T $U/user.ld -o elfek/$p.elf elfek/crt0.o elfek/$p.o
done

echo "== MonFS (fajlrendszer) =="
gcc -std=gnu11 -w -O1 $D -Istub -I$S t_monfs.c $S/kernel/monfs.c $S/lib/kstring.c $S/lib/kmem.c -o /tmp/minios_t_monfs
/tmp/minios_t_monfs | tail -1
echo "== MonFS naplo: osszeomlas-szimulacio =="
gcc -std=gnu11 -w -O1 $D -Istub -I$S t_crash.c $S/kernel/monfs.c $S/lib/kstring.c $S/lib/kmem.c -o /tmp/minios_t_crash
/tmp/minios_t_crash | tail -2
echo "== folyamat-cimter, felhasznaloi hozzaferes, ELF-betolto (fuzz) =="
gcc -std=gnu11 -w -O1 -fsanitize=undefined -DMINIOS_HOST -I$S t_aspace.c $S/kernel/aspace.c $S/kernel/uaccess.c $S/kernel/elf.c -o /tmp/minios_t_aspace
/tmp/minios_t_aspace
echo "== rendszerhivasok (vedett utvonalak, pointer-ellenorzes, fd-tabla) =="
gcc -std=gnu11 -w -O1 -fsanitize=undefined -DMINIOS_HOST $D -Istub -I$S t_syscall.c $S/kernel/syscall.c $S/kernel/aspace.c $S/kernel/uaccess.c $S/kernel/monfs.c $S/lib/kstring.c $S/lib/kmem.c -o /tmp/minios_t_syscall
/tmp/minios_t_syscall
echo "== VGA 13h grafika (primitvek, levagas, fuzz, bootinfo ABI) =="
gcc -std=gnu11 -w -O1 -fsanitize=address,undefined -DMINIOS_HOST -I$S t_video.c $S/drivers/video.c -o /tmp/minios_t_video
/tmp/minios_t_video > /tmp/minios_t_video.out; r=$?; tail -1 /tmp/minios_t_video.out; [ $r -eq 0 ]
echo "== MonFS fsck: teljes konyvtarfa, hibabeinjektalas, fuzz, aramkimaradas a javitas kozben =="
gcc -std=gnu11 -w -O1 -fsanitize=address,undefined -DFSCK_PAGE_LINES=1000000 $D -Istub -I$S t_fsck.c $S/kernel/monfsck.c $S/kernel/monfs.c $S/lib/kstring.c $S/lib/kmem.c -o /tmp/minios_t_fsck
/tmp/minios_t_fsck
echo "== sajat program lemezrol: monfs_tool + keresesi ut + ELF-ellenorzes + autostart =="
T=/tmp/minios_tool; IMG=/tmp/minios_t.img; W=/tmp/minios_w
gcc -std=gnu11 -O1 -w -fsanitize=address,undefined -DFSCK_PAGE_LINES=1000000 $D -I../tools/stub -I$S -I.. ../tools/monfs_tool.c ../tools/hoststub.c $S/kernel/monfsck.c $S/kernel/monfs.c $S/lib/kstring.c $S/lib/kmem.c -o $T
rm -rf $W; mkdir -p $W; cp elfek/*.elf $W/
printf 'int main(void){return 0;}\n' > $W/small.c
gcc -O0 -o $W/x64 $W/small.c 2>/dev/null                                   # 64 bites ELF
printf 'void f(void){}\n' > $W/pie.c; gcc -m32 -ffreestanding -nostdlib -shared -fPIC -o $W/pie32 $W/pie.c   # ET_DYN
printf 'void _start(void){for(;;);}\n' > $W/low.c; gcc -m32 -ffreestanding -nostdlib -static -fno-pie -Wl,-Ttext=0x08048000 -Wl,-z,max-page-size=4096 -o $W/low $W/low.c
sh ../tools/mkapp.sh $W/szoszam.elf ../apps/szoszam.c >/dev/null; sh ../tools/mkapp.sh $W/koszon.elf ../apps/koszon.c >/dev/null
sh ../tools/mkapp.sh $W/rajz.elf ../apps/rajz.c >/dev/null
head -c 600 $W/szoszam.elf > $W/trunc
printf 'ez nem program\n' > $W/szoveg
printf '# indulaskor\nfuttat /app/koszon Anna\nhatter /app/szoszam /etc/autostart\n' > $W/autostart
$T $IMG mkfs 8 >/dev/null
$T $IMG put $W/szoszam.elf /app/szoszam >/dev/null;  $T $IMG put $W/koszon.elf /app/koszon >/dev/null
$T $IMG put $W/rajz.elf /app/rajz >/dev/null
$T $IMG put $W/hello.elf /bin/hello >/dev/null;      $T $IMG put $W/hiba.elf /app/hello >/dev/null
$T $IMG put $W/koszon.elf /root.elf >/dev/null;      $T $IMG put $W/szoveg /bin/notelf >/dev/null
$T $IMG mkdir /app/hello_dir >/dev/null
$T $IMG put $W/szoveg /bad/szoveg >/dev/null;        $T $IMG put $W/x64 /bad/x64 >/dev/null
$T $IMG put $W/pie32 /bad/pie32 >/dev/null;          $T $IMG put $W/low /bad/low >/dev/null
$T $IMG put $W/trunc /bad/trunc >/dev/null;          $T $IMG put $W/autostart /etc/autostart >/dev/null
$T $IMG get /app/szoszam $W/back.elf && cmp $W/back.elf $W/szoszam.elf && echo "monfs_tool put/get: bajtra azonos"
$T $IMG fsck | tail -2
# tobbszintes + felulirds + particio-eltolas
$T $IMG put $W/koszon.elf /a/b/c/d/mely >/dev/null && $T $IMG put $W/szoszam.elf /a/b/c/d/mely >/dev/null && $T $IMG get /a/b/c/d/mely $W/mely.elf && cmp $W/mely.elf $W/szoszam.elf && echo "5 szintu utvonal + felulirds: rendben"
$T -o 1048576 /tmp/minios_off.img mkfs 4 >/dev/null && $T -o 1048576 /tmp/minios_off.img put $W/koszon.elf /app/k >/dev/null && $T -o 1048576 /tmp/minios_off.img get /app/k $W/off.elf && cmp $W/off.elf $W/koszon.elf && echo "particio-eltolas (-o): rendben"
gcc -std=gnu11 -w -O1 -fsanitize=undefined -DMINIOS_HOST $D -I../tools/stub -I$S -I.. t_loader.c ../tools/hoststub.c $S/kernel/loader.c $S/kernel/elf.c $S/kernel/aspace.c $S/kernel/monfs.c $S/lib/kstring.c $S/lib/kmem.c -o /tmp/minios_t_loader
/tmp/minios_t_loader $IMG
echo "== stage1 boot szektor: a tenyleges gepi kod futtatasa szigoru BIOS-modellen (DMA-hatar, savhatar, 127-es korlat, EDD/CHS, ujraprobalkozas) =="
python3 boot_emu.py ../src/boot/stage1.S /tmp/minios_boot
python3 t_stage2.py ../src/boot/stage2.asm
