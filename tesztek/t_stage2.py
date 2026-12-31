#!/usr/bin/env python3
"""Stage2 bootinfo-video es GFXBOOT ABI ellenorzese (a tenyleges NASM-kodbol)."""
import os, subprocess, sys, tempfile

src = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else '../src/boot/stage2.asm'
checks = fails = 0

def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        print('HIBA:', msg)
        fails += 1

with tempfile.TemporaryDirectory() as d:
    bin0, bin1, lst = (os.path.join(d, x) for x in ('s0.bin', 's1.bin', 's1.lst'))
    for f, extra in ((bin0, []), (bin1, ['-DGFXBOOT=1'])):
        subprocess.check_call(['nasm', '-f', 'bin', '-DSECTORS=240', *extra, '-o', f, src])
    subprocess.check_call(['nasm', '-f', 'bin', '-DSECTORS=240', '-DGFXBOOT=1', '-l', lst, '-o', bin1, src])
    b0, b1 = open(bin0, 'rb').read(), open(bin1, 'rb').read()
    text = open(lst, encoding='utf-8', errors='replace').read()

    check(len(b0) == 1024 and len(b1) == 1024, 'a stage2 pontosan 1024 bajt')
    check(b0[2:4] == b'M2' and b1[2:4] == b'M2', 'M2 stage2 magic a 2-3. bajton')
    check(b0[0x3FF] == 0 and b1[0x3FF] == 0x47, 'GFXBOOT kapcsolo a stage2 utolso (0x3FF) bajtjan')
    check('BOOTINFO_ADDR + 4], 2' in text, 'bootinfo verzio = 2')
    check('BOOTINFO_ADDR + 0x320' in text and 'BOOTINFO_ADDR + 0x326' in text,
          'video adatok a 0x320..0x327 tartomanyba kerulnek')
    check('BOOTINFO_ADDR + 8], 4' in text and 'BOOTINFO_ADDR + 8], 8' in text,
          'VIDEO (0x04) es GFXBOOT (0x08) flagok beallitasa')
    check('int 0x10' in text and '[0x0484]' in text, 'BIOS videomodus-es BDA-lekerdezes')
    check('rep stosw' in text, 'a teljes 8 bajtos video blokk nullazasa')

print(f'stage2 video/GFXBOOT teszt: {checks} ellenorzes, {fails} hiba')
sys.exit(1 if fails else 0)
