#ifndef VGA_H
#define VGA_H

#include "kernel/types.h"

#define VGA_COLS 80
#define VGA_ROWS 25
#define VGA_CELLS (VGA_COLS * VGA_ROWS)

enum vga_color {
    VGA_BLACK         = 0x0,
    VGA_BLUE          = 0x1,
    VGA_GREEN         = 0x2,
    VGA_CYAN          = 0x3,
    VGA_RED           = 0x4,
    VGA_MAGENTA       = 0x5,
    VGA_BROWN         = 0x6,
    VGA_LIGHT_GRAY    = 0x7,
    VGA_DARK_GRAY     = 0x8,
    VGA_LIGHT_BLUE    = 0x9,
    VGA_LIGHT_GREEN   = 0xA,
    VGA_LIGHT_CYAN    = 0xB,
    VGA_LIGHT_RED     = 0xC,
    VGA_LIGHT_MAGENTA = 0xD,
    VGA_YELLOW        = 0xE,
    VGA_WHITE         = 0xF,
};

enum vga_cursor_shape {
    VGA_CURSOR_HIDDEN    = 0,
    VGA_CURSOR_UNDERLINE = 1,
    VGA_CURSOR_BLOCK     = 2,
};

struct vga_cursor_state {
    u16 pos;                          /* szoftveres kurzorcella (rejtett allapotban is ervenyes) */
    enum vga_cursor_shape shape;
};

static inline u8 vga_attr(u8 fg, u8 bg) {
    return (u8)(((bg & 0x0F) << 4) | (fg & 0x0F));
}

static inline u16 vga_cell(char ch, u8 attr) {
    return ((u16)attr << 8) | (u8)ch;
}

void vga_hw_init(void);
void vga_hw_set_cursor_pos(u16 cell_idx);
u16  vga_hw_get_cursor_pos(void);
void vga_hw_set_cursor_shape(enum vga_cursor_shape shape);
void vga_hw_set_start_addr(u16 start_cell);
void vga_hw_enable_16_bg(int enable);

void vga_text_save(u16 *out);
void vga_text_restore(const u16 *in);
void vga_cursor_save(struct vga_cursor_state *st);
void vga_cursor_restore(const struct vga_cursor_state *st);
u16  vga_cursor_pos(void);

void vga_clear(void);
u32  vga_begin(void);                  /* konzol-kritikus szakasz kezdete (IRQ + preemptcio tilt) */
void vga_end(u32 flags);
void vga_putc(char c);
void vga_print(const char *s);
void vga_print_dec(u32 v);
void vga_print_hex(u32 v);
void vga_set_color(u8 c);
void vga_put_at(int col, int row, char c, u8 attr);

#endif
