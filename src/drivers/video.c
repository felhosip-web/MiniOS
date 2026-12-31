#include "drivers/video.h"
#include "drivers/vga.h"
#include "drivers/screen.h"
#include "drivers/keyboard.h"
#include "kernel/io.h"
#include "kernel/irq.h"
#include "kernel/bootinfo.h"
#include "kernel/proc.h"
#include "kernel/kit.h"
#include "lib/kprintf.h"
#include "lib/kstring.h"

#define MISC_W    0x3C2
#define MISC_R    0x3CC
#define SEQ_A     0x3C4
#define SEQ_D     0x3C5
#define CRTC_A    0x3D4
#define CRTC_D    0x3D5
#define GC_A      0x3CE
#define GC_D      0x3CF
#define AC_W      0x3C0
#define AC_R      0x3C1
#define DAC_R     0x3C7
#define DAC_W     0x3C8
#define DAC_D     0x3C9
#define INPUT_1   0x3DA

#ifdef MINIOS_HOST
/* A gazdagepes teszt a valodi framebuffer es szoveges memoria helyett sajat
   tomboket hasznal, igy a rajzolasi primitvek bajtra ellenorizhetok. */
static u8  host_fb[VIDEO_WIDTH * VIDEO_HEIGHT];
static u16 host_text[VGA_CELLS];
#define VIDEO_FB host_fb
#define TEXT_MEM host_text
#else
#define VIDEO_FB ((volatile u8 *)0xA0000u)
#define TEXT_MEM ((volatile u16 *)0xB8000u)
#endif

/* Mode 13h (320x200, 256 szin, chain-4) VGA-regiszterek, BIOS nelkul.
   Az ertekek az OSDev VGA Hardware / SeaBIOS stdvgamodes mode 13h tablajabol
   szarmaznak: SEQ4=0x0E (chain-4), CRTC1=0x4F (320 pixel), CRTC9=0x41
   (200 sor / scanline doubling), AC0x10=0x41 (grafika + 8 bites pixel). */
static const u8 mode13_misc = 0x63;
static const u8 mode13_seq[5]  = { 0x03, 0x01, 0x0F, 0x00, 0x0E };
static const u8 mode13_crtc[25] = {
    0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0x00, 0x41,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x9C, 0x0E, 0x8F, 0x28,
    0x40, 0x96, 0xB9, 0xA3, 0xFF
};
static const u8 mode13_gc[9] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x05, 0x0F, 0xFF };
static const u8 mode13_ac[20] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
    0x41, 0x00, 0x0F, 0x00
};

/* Klasszikus 16 szines EGA/VGA paletta (6 bites RGB). */
static const u8 ega_pal[16][3] = {
    { 0,  0,  0}, { 0,  0, 42}, { 0, 42,  0}, { 0, 42, 42},
    {42,  0,  0}, {42,  0, 42}, {42, 21,  0}, {42, 42, 42},
    {21, 21, 21}, {21, 21, 63}, {21, 63, 21}, {21, 63, 63},
    {63, 21, 21}, {63, 21, 63}, {63, 63, 21}, {63, 63, 63}
};

/* 5x7 bitmap betűkészlet, ASCII 32..126; minden sor 5 bit (4. bit = bal szél). */
static const u8 font5x7[95][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x04,0x04,0x04,0x04,0x04,0x00,0x04}, /* '!' */
    {0x0A,0x0A,0x0A,0x00,0x00,0x00,0x00}, /* '"' */
    {0x0A,0x0A,0x1F,0x0A,0x1F,0x0A,0x0A}, /* '#' */
    {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04}, /* '$' */
    {0x18,0x19,0x02,0x04,0x08,0x13,0x03}, /* '%' */
    {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}, /* '&' */
    {0x04,0x04,0x08,0x00,0x00,0x00,0x00}, /* ''' */
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, /* '(' */
    {0x08,0x04,0x02,0x02,0x02,0x04,0x08}, /* ')' */
    {0x00,0x04,0x15,0x0E,0x15,0x04,0x00}, /* '*' */
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}, /* '+' */
    {0x00,0x00,0x00,0x00,0x04,0x04,0x08}, /* ',' */
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, /* '-' */
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, /* '.' */
    {0x00,0x01,0x02,0x04,0x08,0x10,0x00}, /* '/' */
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* '0' */
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* '1' */
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, /* '2' */
    {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}, /* '3' */
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* '4' */
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* '5' */
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* '6' */
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* '7' */
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* '8' */
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* '9' */
    {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}, /* ':' */
    {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x08}, /* ';' */
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02}, /* '<' */
    {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}, /* '=' */
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08}, /* '>' */
    {0x0E,0x11,0x01,0x02,0x04,0x00,0x04}, /* '?' */
    {0x0E,0x11,0x17,0x15,0x17,0x10,0x0E}, /* '@' */
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* 'A' */
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* 'B' */
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* 'C' */
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, /* 'D' */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* 'E' */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* 'F' */
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, /* 'G' */
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* 'H' */
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* 'I' */
    {0x07,0x02,0x02,0x02,0x12,0x12,0x0C}, /* 'J' */
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* 'K' */
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* 'L' */
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, /* 'M' */
    {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, /* 'N' */
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* 'O' */
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* 'P' */
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* 'Q' */
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* 'R' */
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* 'S' */
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* 'T' */
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* 'U' */
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* 'V' */
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, /* 'W' */
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, /* 'X' */
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, /* 'Y' */
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* 'Z' */
    {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}, /* '[' */
    {0x00,0x10,0x08,0x04,0x02,0x01,0x00}, /* '\' */
    {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}, /* ']' */
    {0x04,0x0A,0x11,0x00,0x00,0x00,0x00}, /* '^' */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}, /* '_' */
    {0x08,0x04,0x02,0x00,0x00,0x00,0x00}, /* '`' */
    {0x00,0x00,0x0E,0x01,0x0F,0x11,0x0F}, /* 'a' */
    {0x10,0x10,0x16,0x1B,0x11,0x11,0x1E}, /* 'b' */
    {0x00,0x00,0x0E,0x10,0x10,0x10,0x0E}, /* 'c' */
    {0x01,0x01,0x0D,0x13,0x11,0x11,0x0F}, /* 'd' */
    {0x00,0x00,0x0E,0x11,0x1F,0x10,0x0E}, /* 'e' */
    {0x06,0x09,0x08,0x1C,0x08,0x08,0x08}, /* 'f' */
    {0x00,0x0F,0x11,0x11,0x0F,0x01,0x0E}, /* 'g' */
    {0x10,0x10,0x16,0x1B,0x11,0x11,0x11}, /* 'h' */
    {0x04,0x00,0x0C,0x04,0x04,0x04,0x0E}, /* 'i' */
    {0x02,0x00,0x06,0x02,0x02,0x12,0x0C}, /* 'j' */
    {0x10,0x10,0x12,0x14,0x18,0x14,0x12}, /* 'k' */
    {0x0C,0x04,0x04,0x04,0x04,0x04,0x0E}, /* 'l' */
    {0x00,0x00,0x1A,0x15,0x15,0x11,0x11}, /* 'm' */
    {0x00,0x00,0x16,0x1B,0x11,0x11,0x11}, /* 'n' */
    {0x00,0x00,0x0E,0x11,0x11,0x11,0x0E}, /* 'o' */
    {0x00,0x1E,0x11,0x11,0x1E,0x10,0x10}, /* 'p' */
    {0x00,0x0F,0x11,0x11,0x0F,0x01,0x01}, /* 'q' */
    {0x00,0x00,0x16,0x1B,0x10,0x10,0x10}, /* 'r' */
    {0x00,0x00,0x0F,0x10,0x0E,0x01,0x1E}, /* 's' */
    {0x08,0x08,0x1C,0x08,0x08,0x09,0x06}, /* 't' */
    {0x00,0x00,0x11,0x11,0x11,0x13,0x0D}, /* 'u' */
    {0x00,0x00,0x11,0x11,0x11,0x0A,0x04}, /* 'v' */
    {0x00,0x00,0x11,0x11,0x15,0x15,0x0A}, /* 'w' */
    {0x00,0x00,0x11,0x0A,0x04,0x0A,0x11}, /* 'x' */
    {0x00,0x11,0x11,0x11,0x0F,0x01,0x0E}, /* 'y' */
    {0x00,0x00,0x1F,0x02,0x04,0x08,0x1F}, /* 'z' */
    {0x06,0x08,0x08,0x10,0x08,0x08,0x06}, /* '{' */
    {0x04,0x04,0x04,0x04,0x04,0x04,0x04}, /* '|' */
    {0x0C,0x02,0x02,0x01,0x02,0x02,0x0C}, /* '}' */
    {0x00,0x00,0x08,0x15,0x02,0x00,0x00}  /* '~' */
};

/* A teljes VGA allapot mentese: szoveges memoria + 2. sikbeli betukeszlet +
   regiszterek + DAC paletta + kurzor. Grafikus modbol valo kilepeskor ezt
   visszatoltjuk, igy nincs szukseg BIOS-ra a szoveges mod visszaallitasahoz. */
#ifndef MINIOS_HOST
#define FONT_BYTES (8 * 1024)              /* 512 glifa * 16 bajt (8x16); alap BIOS-font 4 KB */
#define PLANE2_MEM ((volatile u8 *)0xA0000u)
static u16 saved_text[VGA_CELLS];
static u8  saved_font[FONT_BYTES];
static u8  saved_misc;
static u8  saved_seq[5];
static u8  saved_crtc[25];
static u8  saved_gc[9];
static u8  saved_ac[20];
static u8  saved_dac[256 * 3];
static struct scr_state saved_scr;
static struct vga_cursor_state saved_cursor;

static void crtc_unlock(void) {
    outb(CRTC_A, 0x11);
    u8 v = inb(CRTC_D);
    outb(CRTC_D, (u8)(v & 0x7Fu));         /* reg 0..7 irhato */
}

static void ac_reset(void) { (void)inb(INPUT_1); }

/* A 2. VRAM-sik (betukeszlet) elerese 0xA0000-n: odd/even es chain4 kikapcsolasa,
   csak a 2. sik engedelyezese, read mode 0, 64 KB-os ablak. */
static void plane2_font_select(u8 misc) {
    outb(MISC_W, (u8)((misc & ~0x0Cu) | 0x04u));
    outb(SEQ_A, 4); outb(SEQ_D, 0x06);
    outb(SEQ_A, 2); outb(SEQ_D, 0x04);
    outb(GC_A, 4);  outb(GC_D, 0x02);
    outb(GC_A, 5);  outb(GC_D, 0x00);
    outb(GC_A, 6);  outb(GC_D, 0x04);
}

static void plane2_font_save_restore(u8 *dst) {
    u32 f = irq_lock();
    u8 misc = inb(MISC_R);
    u8 seq2, seq4, gc4, gc5, gc6;
    outb(SEQ_A, 2); seq2 = inb(SEQ_D);
    outb(SEQ_A, 4); seq4 = inb(SEQ_D);
    outb(GC_A, 4);  gc4  = inb(GC_D);
    outb(GC_A, 5);  gc5  = inb(GC_D);
    outb(GC_A, 6);  gc6  = inb(GC_D);

    plane2_font_select(misc);
    for (int i = 0; i < FONT_BYTES; i++) {
        if (dst) saved_font[i] = PLANE2_MEM[i];
        else     PLANE2_MEM[i] = saved_font[i];
    }

    outb(SEQ_A, 2); outb(SEQ_D, seq2);
    outb(SEQ_A, 4); outb(SEQ_D, seq4);
    outb(GC_A, 4);  outb(GC_D, gc4);
    outb(GC_A, 5);  outb(GC_D, gc5);
    outb(GC_A, 6);  outb(GC_D, gc6);
    outb(MISC_W, misc);
    irq_unlock(f);
}
#endif

static int gfx_active = 0;
static u32 gfx_owner_pid = 0;              /* 0 = kernel / nincs tulajdonos */
static u16 boot_video_mode = VIDEO_MODE_TEXT;

static void vga_save_state(void) {
#ifndef MINIOS_HOST
    saved_misc = inb(MISC_R);
    for (int i = 0; i < 5; i++)  { outb(SEQ_A, (u8)i);  saved_seq[i]  = inb(SEQ_D); }
    for (int i = 0; i < 25; i++) { outb(CRTC_A, (u8)i); saved_crtc[i] = inb(CRTC_D); }
    for (int i = 0; i < 9; i++)  { outb(GC_A, (u8)i);   saved_gc[i]   = inb(GC_D); }
    /* Az AC olvasasa (0x3C1) nem billenti a flip-flopot, csak az indexiras:
       minden index elott resetelni kell, kulonben paratlan indexek adatnak
       ertelmezodnek es felulirjak az elo palettat. */
    for (int i = 0; i < 20; i++) {
        ac_reset();
        outb(AC_W, (u8)i);
        saved_ac[i] = inb(AC_R);
    }
    ac_reset();
    outb(AC_W, 0x20);
    outb(DAC_R, 0);
    for (int i = 0; i < 256 * 3; i++) saved_dac[i] = inb(DAC_D);
    vga_text_save(saved_text);
    plane2_font_save_restore(saved_font);   /* 2. sik: betukeszlet */
    vga_cursor_save(&saved_cursor);
    scr_save_state(&saved_scr);
#endif
}

static void vga_restore_state(void) {
#ifndef MINIOS_HOST
    outb(MISC_W, saved_misc);
    crtc_unlock();
    for (int i = 0; i < 25; i++) { outb(CRTC_A, (u8)i); outb(CRTC_D, saved_crtc[i]); }
    for (int i = 0; i < 5; i++)  { outb(SEQ_A, (u8)i);  outb(SEQ_D, saved_seq[i]); }
    for (int i = 0; i < 9; i++)  { outb(GC_A, (u8)i);   outb(GC_D, saved_gc[i]); }
    ac_reset();
    for (int i = 0; i < 20; i++) { outb(AC_W, (u8)i); outb(AC_W, saved_ac[i]); }
    ac_reset();
    outb(AC_W, 0x20);                       /* paletta es kijelzés engedelyezese */
    outb(DAC_W, 0);
    for (int i = 0; i < 256 * 3; i++) outb(DAC_D, saved_dac[i]);
    plane2_font_save_restore(0);            /* betukeszlet vissza, majd SEQ/GC visszaallitasa */
    vga_text_restore(saved_text);
    vga_cursor_restore(&saved_cursor);      /* szoftveres + HW kurzor, rejtett allapottal */
    scr_restore_state(&saved_scr);          /* cur_row/col a vga.c kurzorabol */
#endif
}

static void vga_load_mode13(void) {
#ifndef MINIOS_HOST
    u32 f = irq_lock();
    crtc_unlock();
    /* Szinkron sequencer reset a MISC/SEQ modvaltas alatt, nehogy a VRAM
       koztes allapotban iródjon. */
    outb(SEQ_A, 0x00); outb(SEQ_D, 0x01);
    outb(MISC_W, mode13_misc);
    for (int i = 1; i < 5; i++) { outb(SEQ_A, (u8)i); outb(SEQ_D, mode13_seq[i]); }
    for (int i = 0; i < 25; i++) { outb(CRTC_A, (u8)i); outb(CRTC_D, mode13_crtc[i]); }
    for (int i = 0; i < 9; i++)  { outb(GC_A, (u8)i);   outb(GC_D, mode13_gc[i]); }
    ac_reset();
    for (int i = 0; i < 20; i++) { outb(AC_W, (u8)i); outb(AC_W, mode13_ac[i]); }
    ac_reset();
    outb(AC_W, 0x20);
    outb(SEQ_A, 0x00); outb(SEQ_D, mode13_seq[0]);      /* 0x03: reset feloldasa */

    /* 0..15: EGA; 16..231: 6x6x6 szinkocka; 232..255: szurke skala */
    outb(DAC_W, 0);
    for (int i = 0; i < 16; i++)
        for (int j = 0; j < 3; j++) outb(DAC_D, ega_pal[i][j]);
    static const u8 lvl[6] = { 0, 12, 25, 38, 51, 63 };
    for (int r = 0; r < 6; r++)
        for (int g = 0; g < 6; g++)
            for (int b = 0; b < 6; b++) {
                outb(DAC_D, lvl[r]); outb(DAC_D, lvl[g]); outb(DAC_D, lvl[b]);
            }
    for (int i = 0; i < 24; i++) {
        u8 v = (u8)(((i + 1) * 63) / 24);
        outb(DAC_D, v); outb(DAC_D, v); outb(DAC_D, v);
    }
    irq_unlock(f);
#endif
}

int video_mode(void) { return gfx_active ? VIDEO_MODE_GFX : VIDEO_MODE_TEXT; }
u16 video_boot_mode(void) { return boot_video_mode; }
u32 video_owner(void) { return gfx_owner_pid; }
void video_set_owner(u32 pid) { gfx_owner_pid = pid; }

int video_enter(void) {
    u32 f = vga_begin();
    if (gfx_active) { vga_end(f); return 0; }
    vga_save_state();
    vga_load_mode13();
    gfx_active = 1;
    gfx_owner_pid = 0;
    vga_end(f);
    return 0;
}

int video_exit(void) {
    u32 f = vga_begin();
    if (!gfx_active) { vga_end(f); return 0; }
    vga_restore_state();
    gfx_active = 0;
    gfx_owner_pid = 0;
    vga_end(f);
    return 0;
}

void video_release_current(void) {
    struct process *p = proc_current();
    if (p && gfx_owner_pid && gfx_owner_pid == p->pid) video_exit();
}

void video_clear(u8 c) {
    if (!gfx_active) return;
    u32 f = vga_begin();
    for (int i = 0; i < VIDEO_WIDTH * VIDEO_HEIGHT; i++) VIDEO_FB[i] = c;
    vga_end(f);
}

void video_pixel(int x, int y, u8 c) {
    if (!gfx_active || x < 0 || x >= VIDEO_WIDTH || y < 0 || y >= VIDEO_HEIGHT) return;
    u32 f = vga_begin();
    VIDEO_FB[y * VIDEO_WIDTH + x] = c;
    vga_end(f);
}

u8 video_pixel_get(int x, int y) {
    if (!gfx_active || x < 0 || x >= VIDEO_WIDTH || y < 0 || y >= VIDEO_HEIGHT) return 0;
    return VIDEO_FB[y * VIDEO_WIDTH + x];
}

void video_rect(int x, int y, int w, int h, u8 c) {
    if (!gfx_active || w <= 0 || h <= 0) return;
    /* 64 bites vegpontok: a felhasznaloi parameterzek nem csordulhatnak tul. */
    long long x0 = x, y0 = y, x1 = (long long)x + w, y1 = (long long)y + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > VIDEO_WIDTH) x1 = VIDEO_WIDTH;
    if (y1 > VIDEO_HEIGHT) y1 = VIDEO_HEIGHT;
    if (x0 >= x1 || y0 >= y1) return;
    u32 f = vga_begin();
    for (int yy = (int)y0; yy < (int)y1; yy++)
        for (int xx = (int)x0; xx < (int)x1; xx++)
            VIDEO_FB[yy * VIDEO_WIDTH + xx] = c;
    vga_end(f);
}

/* x + h - 1 32 bites tulcsordulas nelkul (a rajzolo primitivek visszazarasahoz). */
static int video_end_coord(int start, int len) {
    long long e = (long long)start + len - 1;
    if (e < -2147483648LL) return -2147483647 - 1;
    if (e >  2147483647LL) return  2147483647;
    return (int)e;
}

void video_frame(int x, int y, int w, int h, u8 c) {
    if (!gfx_active || w <= 0 || h <= 0) return;
    video_rect(x, y, w, 1, c);
    video_rect(x, video_end_coord(y, h), w, 1, c);
    video_rect(x, y, 1, h, c);
    video_rect(video_end_coord(x, w), y, 1, h, c);
}

#define V_OUT_LEFT   1
#define V_OUT_RIGHT  2
#define V_OUT_BOTTOM 4
#define V_OUT_TOP    8

static int video_outcode(long long x, long long y, long long xmin, long long ymin,
                         long long xmax, long long ymax) {
    int code = 0;
    if (x < xmin) code |= V_OUT_LEFT;
    else if (x > xmax) code |= V_OUT_RIGHT;
    if (y < ymin) code |= V_OUT_BOTTOM;
    else if (y > ymax) code |= V_OUT_TOP;
    return code;
}

/* A b = (bx,by) pont felol az x = edge / y = edge metszespontra mozgatja a veget.
   A durva kozelites utan minden ertek |ve| < 2400, igy az egesz szamu osztas
   32 bitben biztonsagos (nincs 64 bites osztó a freestanding kernelben). */
static void video_clip_x(int *xx, int *yy, int bx, int by, int edge) {
    int dx = bx - *xx, dy = by - *yy, t = edge - *xx;
    *yy = *yy + (dy * t) / dx;
    *xx = edge;
}
static void video_clip_y(int *xx, int *yy, int bx, int by, int edge) {
    int dx = bx - *xx, dy = by - *yy, t = edge - *yy;
    *xx = *xx + (dx * t) / dy;
    *yy = edge;
}

void video_line(int x1, int y1, int x2, int y2, u8 c) {
    if (!gfx_active) return;
    /* 1. durva kozelites: a 32 bites vegerteket felezessel a kepernyo kornyezetere
       hozzuk, igy a pontos metszespoint-szamitas sem csordulhat tul. */
    long long ax = x1, ay = y1, bx = x2, by = y2;
    const int padx = VIDEO_WIDTH + 1024, pady = VIDEO_HEIGHT + 1024;
    for (int guard = 0; guard < 64; guard++) {
        int ca = video_outcode(ax, ay, -1024, -1024, padx, pady);
        int cb = video_outcode(bx, by, -1024, -1024, padx, pady);
        if (!(ca | cb)) break;
        /* ax + (bx-ax)/2: 64 bites kulonbség + bitseltetés, osztó helper nelkul. */
        long long mx = ax + ((bx - ax) >> 1), my = ay + ((by - ay) >> 1);
        if (ca) { ax = mx; ay = my; } else { bx = mx; by = my; }
    }
    int x0 = (int)ax, y0 = (int)ay, x3 = (int)bx, y3 = (int)by;

    /* 2. pontos Cohen-Sutherland vágás a [0..319] x [0..199] ablakra. */
    for (;;) {
        int c0 = video_outcode(x0, y0, 0, 0, VIDEO_WIDTH - 1, VIDEO_HEIGHT - 1);
        int c3 = video_outcode(x3, y3, 0, 0, VIDEO_WIDTH - 1, VIDEO_HEIGHT - 1);
        if (!(c0 | c3)) break;
        if (c0 & c3) return;                   /* teljesen a kepernyon kivul */
        if (c3) {                              /* a kivul eso veg legyen mindig az 1. */
            int t = x0; x0 = x3; x3 = t;
            t = y0; y0 = y3; y3 = t;
            c0 = c3;
        }
        if (c0 & V_OUT_TOP)         video_clip_y(&x0, &y0, x3, y3, VIDEO_HEIGHT - 1);
        else if (c0 & V_OUT_BOTTOM) video_clip_y(&x0, &y0, x3, y3, 0);
        else if (c0 & V_OUT_RIGHT)  video_clip_x(&x0, &y0, x3, y3, VIDEO_WIDTH - 1);
        else                        video_clip_x(&x0, &y0, x3, y3, 0);
    }
    u32 f = vga_begin();
    int dx = x3 > x0 ? x3 - x0 : x0 - x3;
    int dy = y3 > y0 ? y3 - y0 : y0 - y3;
    int sx = x0 < x3 ? 1 : -1, sy = y0 < y3 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        VIDEO_FB[y0 * VIDEO_WIDTH + x0] = c;
        if (x0 == x3 && y0 == y3) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
    vga_end(f);
}

void video_text(int x, int y, const char *s, u8 c) {
    if (!gfx_active || !s) return;
    u32 f = vga_begin();
    for (; *s && x < VIDEO_WIDTH; s++, x += 6) {
        u8 ch = (u8)*s;
        if (ch < 0x20 || ch > 0x7E) ch = '?';
        const u8 *g = font5x7[ch - 0x20];
        for (int row = 0; row < 7; row++) {
            long long py = (long long)y + row;
            if (py < 0 || py >= VIDEO_HEIGHT) continue;
            for (int col = 0; col < 5; col++) {
                long long px = (long long)x + col;
                if (px < 0 || px >= VIDEO_WIDTH) continue;
                if (g[row] & (1u << (4 - col))) VIDEO_FB[(int)py * VIDEO_WIDTH + (int)px] = c;
            }
        }
    }
    vga_end(f);
}

/* Minimalis grafikus belépő képernyő: a primitívek bemutatása és a kilépési útmutató. */
void video_demo(void) {
    if (!gfx_active) return;
    video_rect(0, 0, VIDEO_WIDTH, VIDEO_HEIGHT, V_BLUE);
    video_frame(4, 4, VIDEO_WIDTH - 8, VIDEO_HEIGHT - 8, V_LCYAN);
    video_rect(6, 6, VIDEO_WIDTH - 12, 24, V_LBLUE);
    video_text(14, 13, "MINIOS GRAFIKA - VGA 13h (320x200 / 256 SZIN)", V_WHITE);

    video_text(14, 42, "A GRAFIKUS API ELERHETO A SHELLBOL ES A PROGRAMOKBOL:", V_YELLOW);
    video_text(14, 56, "pixel / vonal / teglalap / keret / 5x7 szoveg", V_LGRAY);
    video_line(14, 72, 300, 72, V_LCYAN);
    video_line(14, 76, 300, 96, V_LGREEN);
    video_line(300, 76, 14, 96, V_LRED);

    /* 6x6x6 szinkocka + szurke skala a paletta ellenorzeséhez */
    for (int r = 0; r < 6; r++)
        for (int g = 0; g < 6; g++)
            for (int b = 0; b < 6; b++)
                video_rect(14 + b * 8 + r * 48, 108 + g * 8, 7, 7, video_rgb((u8)r, (u8)g, (u8)b));
    for (int i = 0; i < 24; i++) video_rect(14 + i * 11, 160, 10, 8, (u8)(232 + i));
    video_text(14, 176, "ESC / Q: VISSZA A SZOVEGES SHELLBE", V_WHITE);
}

/* Minimalis grafikus belépés: demo-kepernyő, majd ESC/q billentyűre a teljes
   szoveges konzolallapot visszaallitasa. A shell-parancs es a GFXBOOT is ezt hasznalja. */
void video_show_and_wait(void) {
    if (video_enter() != 0) {
        kprintf("Nem allithato be a grafikus videomod\n");
        return;
    }
    video_demo();
#ifndef MINIOS_HOST
    for (;;) {
        int c = keyboard_getchar();
        if (c == 0x1B || c == 'q' || c == 'Q') break;
    }
#endif
    video_exit();
}

void video_init(void) {
#ifndef MINIOS_HOST
    struct bootinfo *bi = bootinfo_get();
    /* Regi v1 bootinfo nelkul nem olvassuk a 0x5320-as mezot. */
    if (bootinfo_valid(bi) && bi->version >= 2u && (bi->flags & BOOTINFO_FLAG_VIDEO))
        boot_video_mode = bootinfo_video()->mode;
#endif
}

MODULE(2, "video", "VGA 13h grafikus vezerlo (320x200/256 szin)", video_init);
