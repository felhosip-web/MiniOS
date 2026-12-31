#ifndef SCREEN_H
#define SCREEN_H

#include <stdarg.h>
#include "kernel/types.h"
#include "drivers/vga.h"

#define SCR_COLS VGA_COLS
#define SCR_ROWS VGA_ROWS

struct scr_state {
    u8  attr;
    int row, col;
    enum vga_cursor_shape shape;
    int scroll_top, scroll_bottom;
    u8  attr_stack[8];
    int attr_sp;
};

void scr_init(void);
void scr_save_state(struct scr_state *st);
void scr_restore_state(const struct scr_state *st);
void scr_clear(u8 attr);

void scr_set_attr(u8 attr);
u8   scr_get_attr(void);
void scr_push_attr(u8 attr);
void scr_pop_attr(void);

void scr_set_cursor(int row, int col);
void scr_get_cursor(int *row, int *col);
void scr_set_cursor_shape(enum vga_cursor_shape shape);

void scr_set_scroll_region(int top_row, int bottom_row);
void scr_reset_scroll_region(void);
void scr_scroll(int lines);

void scr_putc(char c);
void scr_puts(const char *s);
void scr_vprintf(const char *fmt, va_list ap);
void scr_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

void scr_putc_at(int row, int col, char c, u8 attr);
void scr_puts_at(int row, int col, const char *s, u8 attr);
void scr_printf_at(int row, int col, u8 attr, const char *fmt, ...)
     __attribute__((format(printf, 4, 5)));

void scr_fill_rect(int row, int col, int height, int width, char ch, u8 attr);
void scr_draw_box(int row, int col, int height, int width, u8 attr, int dbl);

#endif
