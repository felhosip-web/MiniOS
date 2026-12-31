#ifndef BOOTINFO_H
#define BOOTINFO_H
#include "kernel/types.h"

/* A stage2 (valos mod) es a kernel (protected mode) kozotti kezdeti atadasi blokk.
   Fix cim: 0x5000. A stage2 tolti ki; a kernel csak olvassa.
   Az elrendezes stabil ABI: kesobbi EFI/64 bites boot ut is kitoltheti ugyanezt. */

#define BOOTINFO_ADDR  0x5000u
#define BOOTINFO_MAGIC 0x544F424Du  /* 'MBOT' */
#define BOOTINFO_VER   2u

#define BOOTINFO_FLAG_E820    0x01u  /* e820_tab/e820_count ervenyes */
#define BOOTINFO_FLAG_MEMFALLBACK 0x02u /* mem_low_kb/mem_high_kb fallbackbol */
#define BOOTINFO_FLAG_VIDEO   0x04u  /* video mezok ervenyesek (version >= 2) */
#define BOOTINFO_FLAG_GFXBOOT 0x08u  /* indulaskor grafikus modba lepjen a kernel */

struct bootinfo {
    u32 magic;
    u32 version;
    u32 flags;
    u32 boot_drive;     /* BIOS DL */
    u32 mem_low_kb;     /* 0..640 tipikusan (INT 12h) */
    u32 mem_high_kb;    /* 1MB feletti KB (E801/88h) */
    u32 e820_count;
    u32 reserved0;
    /* 0x20: E820 tabla (max 32 bejegyzes, 24 bajt/db), 0x20+0x300 = 0x320 */
} __attribute__((packed));

struct e820_entry { u32 base_lo, base_hi, len_lo, len_hi, type, attr; } __attribute__((packed));

/* A video adatok a tabla UTAN, rogzitett offseten csatlakoznak: a regi 0..0x31F
   elrendezes valtozatlan, igy a v1 bootinfo-t ado regi stage2-vel is kompatibilis. */
#define BOOTINFO_VIDEO_OFF 0x320u
struct bootinfo_video {
    u16 mode;           /* BIOS aktualis videomodus (INT 10h/AH=0Fh, AL) */
    u16 cols;           /* szoveges oszlopok (AH) */
    u16 rows;           /* szoveges sorok (BDA 0x484, rows-1) */
    u8  has_vga;        /* VGA BIOS jelen (INT 10h/AX=1A00h) */
    u8  pad;
} __attribute__((packed));

static inline struct bootinfo *bootinfo_get(void) { return (struct bootinfo *)BOOTINFO_ADDR; }
static inline int bootinfo_valid(const struct bootinfo *bi) {
    return bi && bi->magic == BOOTINFO_MAGIC &&
           bi->version >= 1u && bi->version <= BOOTINFO_VER;
}

#define BOOTINFO_MAX_E820 32
static inline struct e820_entry *bootinfo_e820(void) { return (struct e820_entry *)(BOOTINFO_ADDR + 0x20); }
static inline struct bootinfo_video *bootinfo_video(void) {
    return (struct bootinfo_video *)(BOOTINFO_ADDR + BOOTINFO_VIDEO_OFF);
}

#endif
