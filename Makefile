CC       = gcc
CFLAGS   = -m32 -ffreestanding -fno-pie -fno-stack-protector \
           -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns \
           -mgeneral-regs-only -O2 -Wall -Isrc -MMD -MP

SECTORS   = 248
# GFXBOOT=1: stage2 beallitja a BOOTINFO_FLAG_GFXBOOT jelzetet, igy a kernel
# indulaskor egybol a 320x200/256 szines grafikus kepernyon indit (ESC: vissza).
GFXBOOT   ?= 0
NASMFLAGS = $(if $(filter 1,$(GFXBOOT)),-DGFXBOOT=1,)
MAXKERNEL = $(shell echo $$(( ($(SECTORS) - 2) * 512 )))

SRCS     := $(sort $(wildcard src/*/*.c))
SRC_OBJS := $(patsubst src/%.c,build/%.o,$(SRCS))
OBJS     := $(SRC_OBJS) build/version.o build/uprogs.o

# ---- felhasznaloi programok (user/*.c -> ELF, beagyazva a kernelbe) ----
UCFLAGS   = -m32 -ffreestanding -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables \
            -mgeneral-regs-only -O2 -Wall -Isrc/kernel
USERPROGS := $(patsubst user/%.c,%,$(sort $(wildcard user/*.c)))
USERELFS  := $(patsubst %,build/user/%.elf,$(USERPROGS))

all: build/disk.img

# A stage1 (boot szektor) GNU as-szal epul (binutils: az ld-vel egyutt mar kell); darabos, hatar-tudatos betoltes.
build/boot/stage1.bin: src/boot/stage1.S Makefile
	@mkdir -p $(dir $@)
	$(AS) --32 --defsym SECTORS=$(SECTORS) -o build/boot/stage1.o $<
	ld -m elf_i386 -Ttext=0x7C00 --oformat binary -o $@ build/boot/stage1.o
	@test $$(stat -c %s $@) -eq 512 || { echo "HIBA: a stage1 nem pontosan 512 bajt"; exit 1; }

# A stage2 NASM-mal epul. A GFXBOOT valtozasat kulon jelzofajl koveti,
# mert a make valtozo valtozasa onmagaban nem invalidalja a celpontot.
build/.gfxboot_$(GFXBOOT):
	@mkdir -p build
	@rm -f build/.gfxboot_0 build/.gfxboot_1
	@touch $@

build/boot/%.bin: src/boot/%.asm Makefile build/.gfxboot_$(GFXBOOT)
	@mkdir -p $(dir $@)
	nasm -f bin $(NASMFLAGS) -DSECTORS=$(SECTORS) $< -o $@

build/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/version.c: $(SRC_OBJS) VERSION
	@mkdir -p build
	@n=$$(cat .buildno 2>/dev/null || echo 0); n=$$((n+1)); echo $$n > .buildno; \
	printf 'const char kernel_version[] = "%s";\nconst char kernel_git[] = "%s";\nconst char kernel_build_date[] = "%s";\nconst char kernel_compiler[] = __VERSION__;\nconst unsigned kernel_build_no = %s;\n' \
	  "$$(cat VERSION)" "$$(git describe --always --dirty 2>/dev/null || echo nogit)" \
	  "$$(date '+%Y-%m-%d %H:%M')" "$$n" > $@

build/user/crt0.o: user/crt0.S
	@mkdir -p $(dir $@)
	$(CC) -m32 -c $< -o $@

build/user/%.o: user/%.c user/ulib.h src/kernel/abi.h
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -c $< -o $@

build/user/%.elf: build/user/crt0.o build/user/%.o user/user.ld
	ld -m elf_i386 -z max-page-size=4096 -T user/user.ld -o $@ build/user/crt0.o build/user/$*.o

build/uprogs.c: $(USERELFS) tools/mk_uprogs.sh
	@mkdir -p build
	sh tools/mk_uprogs.sh $@ $(USERPROGS)

build/uprogs.o: build/uprogs.c
	$(CC) $(CFLAGS) -Isrc -c $< -o $@

build/version.o: build/version.c
	$(CC) $(CFLAGS) -c $< -o $@

build/kernel.bin: $(OBJS) linker.ld
	ld -m elf_i386 -T linker.ld --oformat binary -o $@ $(OBJS)
	@test $(SECTORS) -le 900 || { echo "HIBA: a SECTORS tul nagy (max 900: a kernel a boot verem (0x90000) alatt kell maradjon)"; exit 1; }
	@size=$$(stat -c %s $@); echo "kernel: $$size bajt (max $(MAXKERNEL))"; \
	test $$size -le $(MAXKERNEL) || { echo "HIBA: a kernel nem fer be, emeld a SECTORS erteket a Makefile-ban"; exit 1; }

build/disk.img: build/boot/stage1.bin build/boot/stage2.bin build/kernel.bin
	dd if=/dev/zero of=$@ bs=512 count=384 status=none
	dd if=build/boot/stage1.bin of=$@ conv=notrunc status=none
	dd if=build/boot/stage2.bin of=$@ bs=512 seek=1 conv=notrunc status=none
	dd if=build/kernel.bin of=$@ bs=512 seek=3 conv=notrunc status=none

run: build/disk.img
	qemu-system-i386 -drive format=raw,file=build/disk.img

clean:
	rm -rf build .buildno

-include $(OBJS:.o=.d)
# ---- sajat, onallo programok es lemezkep-eszkoz (lasd PROGRAMOK.md) ----
HOSTCC    ?= cc
APPSRC    := $(sort $(wildcard apps/*.c))
APPELFS   := $(patsubst apps/%.c,build/apps/%.elf,$(APPSRC))
TOOLSRCS  := tools/monfs_tool.c tools/hoststub.c src/kernel/monfs.c src/kernel/monfsck.c src/lib/kstring.c src/lib/kmem.c

build/monfs_tool: $(TOOLSRCS) $(wildcard src/kernel/*.h tools/*.h)
	@mkdir -p build
	$(HOSTCC) -std=gnu11 -O1 -w -DFSCK_PAGE_LINES=1000000 -Dmemset=km_memset -Dmemcpy=km_memcpy \
	    -Dmemcmp=km_memcmp -Dmemmove=km_memmove -Itools/stub -Isrc -I. $(TOOLSRCS) -o $@

tool: build/monfs_tool

build/apps/%.elf: apps/%.c user/ulib.h src/kernel/abi.h user/user.ld user/crt0.S tools/mkapp.sh
	sh tools/mkapp.sh $@ $<

apps: $(APPELFS)

# make app SRC=valami.c  ->  build/apps/valami.elf
app:
	@test -n "$(SRC)" || { echo "hasznalat: make app SRC=utvonal/program.c"; exit 1; }
	sh tools/mkapp.sh build/apps/$(basename $(notdir $(SRC))).elf $(SRC)

# data.img: 16 MB-os MonFS lemezkep, benne az apps/ programjai /app/<nev> neven (letezo kepet nem torol)
data.img: build/monfs_tool $(APPELFS)
	@test -f $@ || build/monfs_tool $@ mkfs 16
	@for e in $(APPELFS); do build/monfs_tool $@ put $$e /app/$$(basename $$e .elf); done

# make put FILE=program.elf DEST=/app/program [IMG=data.img]
put: build/monfs_tool
	@test -n "$(FILE)" -a -n "$(DEST)" || { echo "hasznalat: make put FILE=program.elf DEST=/app/nev [IMG=data.img]"; exit 1; }
	build/monfs_tool $(or $(IMG),data.img) put $(FILE) $(DEST)

# MiniOS elinditasa a masodik (adat-) lemezzel: a MiniOS-ben: meghalytoinfo, csatol lemez1, futtat /app/koszon Anna
run-data: build/disk.img data.img
	qemu-system-i386 -drive format=raw,file=build/disk.img -drive format=raw,file=data.img

.PHONY: all run clean tool apps app put run-data data.img
