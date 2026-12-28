#!/usr/bin/env python3
"""Valos modu x86 mini-emulator + szigoru BIOS-modell a MiniOS stage1 boot szektor teszteleshez.

A tenyleges, lefordított 512 bajtos boot szektort futtatja. A BIOS-modell minden olyan hivast hibaval utasit el,
amit egy valodi BIOS is elutasithat:
  - egy olvasas legfeljebb MAXCNT szektor (alapbol 127)
  - CHS: a hivas nem leptheti at a sav veget; a cilinder/fej/szektor ervenyes legyen
  - a cel-puffer nem leptheti at a 64 KiB-os fizikai hatart (ISA DMA)
  - EDD (int 13h/42h): ervenyes DAP, LBA a lemezen belul
Barmelyik szabalysertes AssertionError, es a teszt elbukik. A boot szektor KODJA nem irhato (az adatteruleti valtozoi igen).
"""
import struct, sys, subprocess, os, random

class Halt(Exception): pass
class Done(Exception): pass

class BiosCfg:
    def __init__(self, drive=0x80, edd=True, spt=63, heads=16, cyls=1024, maxcnt=127,
                 fail_per_chunk=0, dma=True, track=True):
        self.drive, self.edd, self.spt, self.heads, self.cyls = drive, edd, spt, heads, cyls
        self.maxcnt, self.fail_per_chunk, self.dma, self.track = maxcnt, fail_per_chunk, dma, track

class Machine:
    def __init__(self, boot, disk, cfg, code_len=0):
        self.code_len = code_len
        self.mem = bytearray(1 << 20)
        self.mem[0x7C00:0x7C00 + 512] = boot
        self.disk, self.cfg = disk, cfg
        self.r = dict(ax=0, bx=0, cx=0, dx=cfg.drive, si=0, di=0, bp=0, sp=0)
        self.seg = dict(cs=0, ds=0, es=0, ss=0)
        self.ip = 0x7C00
        self.cf = self.zf = self.sf = self.of = 0
        self.out = ""
        self.calls = []
        self.fail_state = {}
        self.read_log = []
        self.steps = 0
        self.jumped = None
        self.iflag = 1

    R16 = ['ax', 'cx', 'dx', 'bx', 'sp', 'bp', 'si', 'di']
    def reg16(self, i): return self.r[self.R16[i]]
    def setreg16(self, i, v): self.r[self.R16[i]] = v & 0xFFFF
    def reg8(self, i):
        r = self.r[['ax', 'cx', 'dx', 'bx'][i & 3]]
        return (r >> 8) & 0xFF if i >= 4 else r & 0xFF
    def setreg8(self, i, v):
        n = ['ax', 'cx', 'dx', 'bx'][i & 3]
        if i >= 4: self.r[n] = (self.r[n] & 0x00FF) | ((v & 0xFF) << 8)
        else: self.r[n] = (self.r[n] & 0xFF00) | (v & 0xFF)
    SREG = ['es', 'cs', 'ss', 'ds']

    def lin(self, seg, off): return ((seg << 4) + (off & 0xFFFF)) & 0xFFFFF
    def rb(self, seg, off): return self.mem[self.lin(seg, off)]
    def rw(self, seg, off): return self.rb(seg, off) | (self.rb(seg, off + 1) << 8)
    def wb(self, seg, off, v):
        a = self.lin(seg, off)
        assert not (0x7C00 <= a < 0x7C00 + self.code_len), f"a boot szektor KODJANAK felulirasa: {a:#x} (ip={self.ip:#x})"
        assert not (0x7C00 + 512 <= a < 0x7E00), f"a boot szektoron kivuli iras: {a:#x}"
        self.mem[a] = v & 0xFF
    def ww(self, seg, off, v): self.wb(seg, off, v); self.wb(seg, off + 1, v >> 8)
    def fetch8(self):
        v = self.rb(self.seg['cs'], self.ip); self.ip = (self.ip + 1) & 0xFFFF; return v
    def fetch16(self): lo = self.fetch8(); return lo | (self.fetch8() << 8)
    def push(self, v): self.r['sp'] = (self.r['sp'] - 2) & 0xFFFF; self.ww(self.seg['ss'], self.r['sp'], v)
    def pop(self): v = self.rw(self.seg['ss'], self.r['sp']); self.r['sp'] = (self.r['sp'] + 2) & 0xFFFF; return v

    def modrm(self):
        b = self.fetch8(); mod, reg, rm = b >> 6, (b >> 3) & 7, b & 7
        if mod == 3: return mod, reg, rm, None, None
        if mod == 0 and rm == 6: off = self.fetch16(); seg = self.seg['ds']
        else:
            base = [self.r['bx'] + self.r['si'], self.r['bx'] + self.r['di'], self.r['bp'] + self.r['si'],
                    self.r['bp'] + self.r['di'], self.r['si'], self.r['di'], self.r['bp'], self.r['bx']][rm]
            disp = 0
            if mod == 1: disp = self.fetch8(); disp = disp - 256 if disp > 127 else disp
            elif mod == 2: disp = self.fetch16()
            off = (base + disp) & 0xFFFF
            seg = self.seg['ss'] if rm in (2, 3, 6) else self.seg['ds']
        return mod, reg, rm, seg, off
    def getrm(self, m, wide):
        mod, reg, rm, seg, off = m
        if mod == 3: return self.reg16(rm) if wide else self.reg8(rm)
        return self.rw(seg, off) if wide else self.rb(seg, off)
    def setrm(self, m, wide, v):
        mod, reg, rm, seg, off = m
        if mod == 3: (self.setreg16(rm, v) if wide else self.setreg8(rm, v))
        else: (self.ww(seg, off, v) if wide else self.wb(seg, off, v))

    def alu(self, op, a, b, wide):
        mask = 0xFFFF if wide else 0xFF; sign = 0x8000 if wide else 0x80
        if op in ('add', 'sub', 'cmp'):
            r = (a + b) if op == 'add' else (a - b)
            self.cf = int(r > mask) if op == 'add' else int(r < 0)
            r &= mask
            if op == 'add': self.of = int(((a ^ r) & (b ^ r) & sign) != 0)
            else: self.of = int(((a ^ b) & (a ^ r) & sign) != 0)
        else:
            r = {'and': a & b, 'or': a | b, 'xor': a ^ b, 'test': a & b}[op]; self.cf = self.of = 0
        self.zf = int(r == 0); self.sf = int((r & sign) != 0)
        return r
    def cond(self, c):
        t = [self.of, self.cf, self.zf, self.cf | self.zf, self.sf, 0, self.sf != self.of, self.zf | (self.sf != self.of)][c >> 1]
        return (not t) if (c & 1) else bool(t)

    # ---- BIOS ----
    def ah(self): return (self.r['ax'] >> 8) & 0xFF
    def seterr(self, code): self.r['ax'] = (self.r['ax'] & 0x00FF) | (code << 8); self.cf = 1
    def setok(self): self.r['ax'] &= 0x00FF; self.cf = 0
    def check_dma(self, seg, off, count):
        phys = self.lin(seg, off); end = phys + count * 512
        if self.cfg.dma and (phys >> 16) != ((end - 1) >> 16):
            raise AssertionError(f"64 KiB DMA-hatar atlepese: {phys:#x}..{end:#x} ({count} szektor)")
        assert end <= 0x9FC00, f"a konvencionalis memorian kivul ir: {end:#x}"
    def copy_in(self, seg, off, lba, count):
        phys = self.lin(seg, off)
        for i in range(count):
            sec = self.disk[(lba + i) * 512:(lba + i + 1) * 512]
            assert len(sec) == 512, f"a lemezen kivuli szektor: {lba + i}"
            self.mem[phys + i * 512:phys + (i + 1) * 512] = sec
    def int13(self):
        ah = self.ah(); c = self.cfg
        dl = self.r['dx'] & 0xFF
        self.calls.append((ah, dict(self.r), dict(self.seg)))
        if ah == 0x00: self.setok(); return
        if ah == 0x08:
            assert dl == c.drive
            cyl = c.cyls - 1
            self.r['cx'] = ((cyl & 0xFF) << 8) | ((cyl >> 2) & 0xC0) | (c.spt & 0x3F)
            self.r['dx'] = ((c.heads - 1) << 8) | 1
            if c.drive < 0x80: self.seg['es'] = 0xF000; self.r['di'] = 0xEFC7      # floppy: ES:DI = parameter tabla
            self.setok(); return
        if ah == 0x41:
            if c.edd and dl >= 0x80: self.r['bx'] = 0xAA55; self.r['cx'] = 1; self.r['ax'] = 0x3000; self.cf = 0
            else: self.seterr(0x01)
            return
        if ah in (0x02, 0x42):
            if ah == 0x02:
                cnt = self.r['ax'] & 0xFF; cl = self.r['cx'] & 0xFF; chh = (self.r['cx'] >> 8) & 0xFF
                cyl = chh | ((cl & 0xC0) << 2); sec = cl & 0x3F; head = (self.r['dx'] >> 8) & 0xFF
                seg, off = self.seg['es'], self.r['bx']
                assert c.drive == dl, "rossz meghajto"
                assert 1 <= cnt <= c.maxcnt, f"CHS: a szektorszam ({cnt}) kivul esik a BIOS-korlaton (1..{c.maxcnt})"
                assert 1 <= sec <= c.spt, f"CHS: ervenytelen szektor {sec} (spt={c.spt})"
                assert head < c.heads and cyl < c.cyls, f"CHS: ervenytelen fej/cilinder {head}/{cyl}"
                if c.track: assert sec - 1 + cnt <= c.spt, f"CHS: a hivas atlepi a savhatart (szektor {sec}, db {cnt}, spt {c.spt})"
                lba = (cyl * c.heads + head) * c.spt + sec - 1
                sig = ('chs', lba, cnt)
            else:
                assert c.edd and dl >= 0x80
                dsr, si = self.seg['ds'], self.r['si']
                size = self.rb(dsr, si); assert size >= 0x10, "EDD: rossz DAP meret"
                cnt = self.rw(dsr, si + 2); off = self.rw(dsr, si + 4); seg = self.rw(dsr, si + 6)
                lba = struct.unpack('<Q', bytes(self.rb(dsr, si + 8 + i) for i in range(8)))[0]
                assert 1 <= cnt <= c.maxcnt, f"EDD: a szektorszam ({cnt}) kivul esik a BIOS-korlaton (1..{c.maxcnt})"
                assert lba + cnt <= len(self.disk) // 512, f"EDD: a lemezen kivuli olvasas (LBA {lba}+{cnt})"
                sig = ('edd', lba, cnt)
            self.check_dma(seg, off, cnt)
            n = self.fail_state.get(sig, 0)
            if n < c.fail_per_chunk:
                self.fail_state[sig] = n + 1
                self.seterr(0x80); return                       # idozites: a BIOS hibat jelez
            self.copy_in(seg, off, lba, cnt)
            self.setok(); self.read_log.append((lba, cnt, self.lin(seg, off)))
            return
        raise AssertionError(f"ismeretlen int 13h funkcio: AH={ah:#x}")
    def int10(self):
        if self.ah() == 0x0E: self.out += chr(self.r['ax'] & 0xFF)
        else: raise AssertionError("ismeretlen int 10h funkcio")

    def step(self):
        self.steps += 1
        assert self.steps < 2_000_000, "vegtelen ciklus"
        start_ip = self.ip
        op = self.fetch8()
        r16, r8 = self.reg16, self.reg8
        if op == 0xFA: self.iflag = 0
        elif op == 0xFB: self.iflag = 1
        elif op == 0xFC: pass  # cld
        elif op == 0xFD: pass  # std
        elif op == 0xF4:
            if not self.iflag: raise Halt()
            raise AssertionError("hlt megszakitas engedelyezve (a program nem all le)")
        elif op in (0x30, 0x31, 0x08, 0x01, 0x29, 0x39, 0x85, 0x84, 0x88, 0x89, 0x8A, 0x8B):
            wide = op & 1; m = self.modrm(); reg = m[1]
            if op in (0x88, 0x89): self.setrm(m, wide, r16(reg) if wide else r8(reg))
            elif op in (0x8A, 0x8B): (self.setreg16(reg, self.getrm(m, 1)) if wide else self.setreg8(reg, self.getrm(m, 0)))
            else:
                name = {0x30: 'xor', 0x31: 'xor', 0x08: 'or', 0x01: 'add', 0x29: 'sub', 0x39: 'cmp', 0x85: 'test', 0x84: 'test'}[op]
                a = self.getrm(m, wide); b = r16(reg) if wide else r8(reg)
                res = self.alu(name, a, b, wide)
                if name not in ('cmp', 'test'): self.setrm(m, wide, res)
        elif op == 0x8E:
            m = self.modrm(); self.seg[self.SREG[m[1]]] = self.getrm(m, 1)
        elif 0xB8 <= op <= 0xBF: self.setreg16(op - 0xB8, self.fetch16())
        elif 0xB0 <= op <= 0xB7: self.setreg8(op - 0xB0, self.fetch8())
        elif op == 0xA1: self.r['ax'] = self.rw(self.seg['ds'], self.fetch16())
        elif op == 0xA0: self.setreg8(0, self.rb(self.seg['ds'], self.fetch16()))
        elif op == 0xA3: self.ww(self.seg['ds'], self.fetch16(), self.r['ax'])
        elif op == 0xC7: m = self.modrm(); assert m[1] == 0; self.setrm(m, 1, self.fetch16())
        elif op == 0xC6: m = self.modrm(); assert m[1] == 0; self.setrm(m, 0, self.fetch8())
        elif op in (0x80, 0x81, 0x83):
            wide = op != 0x80; m = self.modrm()
            imm = self.fetch16() if op == 0x81 else self.fetch8()
            if op == 0x83 and imm > 127: imm = (imm - 256) & 0xFFFF
            name = ['add', 'or', None, None, 'and', 'sub', 'xor', 'cmp'][m[1]]
            assert name, f"nem tamogatott 80/81/83 /{m[1]}"
            res = self.alu(name, self.getrm(m, wide), imm, wide)
            if name != 'cmp': self.setrm(m, wide, res)
        elif op == 0xF6:
            m = self.modrm(); assert m[1] == 0; self.alu('test', self.getrm(m, 0), self.fetch8(), 0)
        elif op == 0xF7:
            m = self.modrm(); assert m[1] == 6, "csak div tamogatott"
            d = self.getrm(m, 1)
            if d == 0: raise AssertionError("osztas nullaval (#DE)")
            num = (self.r['dx'] << 16) | self.r['ax']
            q, rem = divmod(num, d); assert q <= 0xFFFF, "div tulcsordulas"
            self.r['ax'], self.r['dx'] = q, rem
        elif op in (0x25, 0x05, 0x3D, 0x2D, 0x0D, 0x35):
            imm = self.fetch16(); name = {0x25: 'and', 0x05: 'add', 0x3D: 'cmp', 0x2D: 'sub', 0x0D: 'or', 0x35: 'xor'}[op]
            res = self.alu(name, self.r['ax'], imm, 1)
            if name != 'cmp': self.r['ax'] = res
        elif op in (0x24, 0x04, 0x3C):
            imm = self.fetch8(); a = r8(0)
            name = {0x24: 'and', 0x04: 'add', 0x3C: 'cmp'}[op]
            res = self.alu(name, a, imm, 0)
            if name != 'cmp': self.setreg8(0, res)
        elif op == 0xFE:
            m = self.modrm(); assert m[1] == 1; cf = self.cf; v = self.alu('sub', self.getrm(m, 0), 1, 0); self.cf = cf; self.setrm(m, 0, v)
        elif 0x40 <= op <= 0x47: cf = self.cf; v = self.alu('add', r16(op - 0x40), 1, 1); self.cf = cf; self.setreg16(op - 0x40, v)
        elif op in (0xC0, 0xC1):
            wide = op & 1; m = self.modrm(); n = self.fetch8() & 31; v = self.getrm(m, wide)
            if m[1] == 4: v = (v << n)
            elif m[1] == 5: v = (v >> n)
            else: raise AssertionError("nem tamogatott shift")
            self.setrm(m, wide, v)
        elif 0x50 <= op <= 0x57: self.push(r16(op - 0x50))
        elif 0x58 <= op <= 0x5F: self.setreg16(op - 0x58, self.pop())
        elif op == 0xAC:
            self.setreg8(0, self.rb(self.seg['ds'], self.r['si'])); self.r['si'] = (self.r['si'] + 1) & 0xFFFF
        elif op == 0xE8: d = self.fetch16(); d = d - 65536 if d > 32767 else d; self.push(self.ip); self.ip = (self.ip + d) & 0xFFFF
        elif op == 0xC3: self.ip = self.pop()
        elif op == 0xEB: d = self.fetch8(); d = d - 256 if d > 127 else d; self.ip = (self.ip + d) & 0xFFFF
        elif op == 0xE9: d = self.fetch16(); d = d - 65536 if d > 32767 else d; self.ip = (self.ip + d) & 0xFFFF
        elif 0x70 <= op <= 0x7F:
            d = self.fetch8(); d = d - 256 if d > 127 else d
            if self.cond(op - 0x70): self.ip = (self.ip + d) & 0xFFFF
        elif op == 0x0F:
            op2 = self.fetch8(); assert 0x80 <= op2 <= 0x8F, f"nem tamogatott 0F {op2:#x}"
            d = self.fetch16(); d = d - 65536 if d > 32767 else d
            if self.cond(op2 - 0x80): self.ip = (self.ip + d) & 0xFFFF
        elif op == 0xEA:
            off = self.fetch16(); seg = self.fetch16(); self.seg['cs'] = seg; self.ip = off
            self.jumped = (seg, off)
            if (seg, off) == (0, 0x7E00): raise Done()
        elif op == 0xCD:
            n = self.fetch8()
            if n == 0x13: self.int13()
            elif n == 0x10: self.int10()
            else: raise AssertionError(f"ismeretlen megszakitas: {n:#x}")
        else:
            raise AssertionError(f"nem tamogatott opkod {op:#04x} a {self.seg['cs']:04x}:{start_ip:04x} cimen")

    def run(self):
        try:
            while True: self.step()
        except Done: return 'ok'
        except Halt: return 'halt'


def build_stage1(sectors, src, tmp):
    o = os.path.join(tmp, f"s1_{sectors}.o"); b = os.path.join(tmp, f"s1_{sectors}.bin")
    subprocess.check_call(['as', '--32', f'--defsym=SECTORS={sectors}', '-o', o, src])
    subprocess.check_call(['ld', '-m', 'elf_i386', '-Ttext=0x7C00', '--oformat', 'binary', '-o', b, o])
    data = open(b, 'rb').read()
    assert len(data) == 512 and data[510:] == b'\x55\xaa', "a boot szektor nem 512 bajt / hianyzik az alairas"
    nm = subprocess.check_output(['nm', o]).decode()
    code_len = next(int(l.split()[0], 16) for l in nm.splitlines() if l.endswith(' boot_drive'))
    return data, code_len


def scenario(bootinfo, sectors, cfg, seed=1):
    boot, code_len = bootinfo
    rnd = random.Random(seed)
    disk = bytearray(rnd.getrandbits(8) for _ in range((sectors + 40) * 512))
    # ervenyes stage2 magic az elso betoltott szektorban (ahogy a valodi stage2.bin is kezdodik)
    disk[512 + 0] = 0xEB   # jmp short
    disk[512 + 1] = 0x02
    disk[512 + 2] = ord('M')
    disk[512 + 3] = ord('2')
    disk = bytes(disk)
    m = Machine(boot, disk, cfg, code_len)
    res = m.run()
    return m, res, disk


def build_stage2(src, tmp):
    b = os.path.join(tmp, 'stage2.bin')
    subprocess.check_call(['nasm', '-f', 'bin', src, '-o', b])
    data = open(b, 'rb').read()
    assert len(data) == 1024, "a stage2 nem 1024 bajt"
    return data

def run_stage2(stage2, cfg, seed=7):
    rnd = random.Random(seed)
    mem = bytearray(1 << 20)
    mem[0x7E00:0x7E00+1024] = stage2
    out = ''
    # minimalis BIOS emulacio a stage2 valos modu reszehez
    # (a stage2 sajat valos modu kodja a mi emulatorunkon kivul is futhatna, de itt a fo ellenorzes a stage1)
    return mem

def main():
    src = sys.argv[1]; tmp = sys.argv[2]
    os.makedirs(tmp, exist_ok=True)
    fails = 0; total = 0
    def check(cond, msg):
        nonlocal fails, total
        total += 1
        if not cond: fails += 1; print("HIBA:", msg)
    # stage2 sanity: magic es meret (ha van nasm)
    stage2_src = os.path.join(os.path.dirname(src), 'stage2.asm')
    nasm = subprocess.call(['sh','-c','command -v nasm >/dev/null 2>&1']) == 0
    if os.path.exists(stage2_src) and nasm:
        s2 = build_stage2(stage2_src, tmp)
        check(s2[2:4] == b'M2', 'stage2 magic (M2) hianyzik a 2. offseten')
        check(len(s2) == 1024, 'stage2 meret nem 1024')
    elif os.path.exists(stage2_src):
        # nasm nelkul is ellenorizzuk a forrasban a magic-et
        src2 = open(stage2_src,'rb').read()
        check(b"M2" in src2, 'stage2 forrasban nincs M2 magic')


    sector_counts = [1, 2, 31, 32, 33, 56, 66, 67, 98, 127, 128, 129, 192, 240, 255, 300, 700]
    geoms = [(63, 16), (63, 255), (17, 4), (18, 2), (36, 2), (9, 2), (32, 64), (15, 1), (1, 1), (5, 3), (50, 7)]
    for n in sector_counts:
        bootinfo = build_stage1(n, src, tmp); boot, code_len = bootinfo
        runs = []
        for edd in (True, False):
            for (spt, heads) in geoms:
                runs.append(BiosCfg(drive=0x80, edd=edd, spt=spt, heads=heads, maxcnt=127))
        for (spt, heads) in [(18, 2), (36, 2), (9, 2), (15, 2)]:
            runs.append(BiosCfg(drive=0x00, edd=False, spt=spt, heads=heads, maxcnt=127))
        for mc in (63, 32):
            runs.append(BiosCfg(drive=0x80, edd=True, maxcnt=mc)); runs.append(BiosCfg(drive=0x80, edd=False, spt=63, heads=16, maxcnt=mc))
        for f in (1, 2):
            runs.append(BiosCfg(drive=0x80, edd=True, fail_per_chunk=f)); runs.append(BiosCfg(drive=0x80, edd=False, spt=63, heads=16, fail_per_chunk=f))
        for cfg in runs:
            label = f"N={n} drive={cfg.drive:#x} edd={cfg.edd} spt={cfg.spt} heads={cfg.heads} maxcnt={cfg.maxcnt} fail={cfg.fail_per_chunk}"
            try:
                m, res, disk = scenario(bootinfo, n, cfg)
            except AssertionError as e:
                check(False, f"[{label}] BIOS-szabalysertes: {e}"); continue
            check(res == 'ok', f"[{label}] nem jutott el a stage2-ig ({res}), kimenet: {m.out!r}")
            if res != 'ok': continue
            check(bytes(m.mem[0x7E00:0x7E00 + n * 512]) == disk[512:512 + n * 512], f"[{label}] a betoltott tartalom elter a lemeztol")
            check(bytes(m.mem[0x7C00:0x7C00 + code_len]) == boot[:code_len], f"[{label}] a boot szektor kodja megvaltozott")
            check(m.r['dx'] & 0xFF == cfg.drive, f"[{label}] DL nem a boot meghajto")
            check(m.mem[0x7E00 + n * 512:0x7E00 + n * 512 + 512] == bytearray(512), f"[{label}] a betoltes tullogott a kert szektorszamon")
            reads = m.read_log
            check(sum(c for _, c, _ in reads) == n, f"[{label}] az olvasott szektorok osszege {sum(c for _, c, _ in reads)} != {n}")
            check(all(c <= 32 for _, c, _ in reads), f"[{label}] 32-nel nagyobb darab")
            if n > 32: check(len(reads) > 1, f"[{label}] nagy betoltes egyetlen hivasban")

    # stage2 magic ellenorzes: ha a betoltott kep nem tartalmazza az 'M2' magic-et, a stage1-nak meg kell allnia
    bootinfo = build_stage1(10, src, tmp); b0, cl = bootinfo
    for edd in (True, False):
        cfg = BiosCfg(drive=0x80, edd=edd, spt=63, heads=16)
        m = Machine(b0, bytes(40*512), cfg, cl)  # csupa nulla lemez -> nincs 'M2'
        res = m.run()
        check(res == 'halt' and 'Hibas stage2' in m.out and m.jumped is None,
              f"rossz stage2 magic eseten nem allt meg (edd={edd}): {res} {m.out!r}")

    # particionalt lemez: a telepit az MBR 446..509. bajtjat (particiotabla) megorzi, a stage1-nek ettol fuggetlenul mukodnie kell
    rnd = random.Random(99)
    for n in (56, 240):
        bi = build_stage1(n, src, tmp); b0, cl = bi
        for edd in (True, False):
            pt = bytes(rnd.getrandbits(8) for _ in range(64))
            b1 = b0[:446] + pt + b0[510:]
            cfg = BiosCfg(drive=0x80, edd=edd, spt=63, heads=16)
            m, res, disk = scenario((b1, cl), n, cfg)
            check(res == 'ok' and bytes(m.mem[0x7E00:0x7E00 + n * 512]) == disk[512:512 + n * 512],
                  f"particiotablaval felulirt MBR (N={n}, edd={edd}) nem toltott be: {res}")

    # hiba-ut: tartos olvasasi hiba -> hibakod kiirasa es megallas (nem vegtelen ciklus, nem rossz ugras)
    bootinfo = build_stage1(56, src, tmp); boot, code_len = bootinfo
    for edd in (True, False):
        cfg = BiosCfg(drive=0x80, edd=edd, fail_per_chunk=99)
        m, res, _ = scenario(bootinfo, 56, cfg)
        check(res == 'halt' and '0x80' in m.out and m.jumped is None, f"tartos hiba (edd={edd}): {res}, kimenet {m.out!r}")
    # bizonyitek: a regi viselkedes (192 szektor egyetlen CHS-hivasban) a BIOS-modellben szabalysertes
    cfg = BiosCfg(drive=0x80, edd=False, spt=63, heads=16, maxcnt=127)
    mm = Machine(boot, bytes(300 * 512), cfg, code_len); mm.r['ax'] = 0x02C0; mm.r['cx'] = 0x0002; mm.r['dx'] = 0x0080; mm.seg['es'] = 0x07E0; mm.r['bx'] = 0
    try: mm.int13(); check(False, "a 192 szektoros egyetlen hivas a modellben nem bukott el")
    except AssertionError: check(True, "")
    print(f"stage1 boot-teszt: {total} ellenorzes, {fails} hiba")
    return 1 if fails else 0

if __name__ == '__main__':
    sys.exit(main())
