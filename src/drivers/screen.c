#include "drivers/screen.h"
#include "drivers/serial.h"
#include "kernel/irq.h"
#include "lib/kprintf.h"

#define VGA_MEM ((volatile u16 *)0xB8000)
#define ATTR_STACK_MAX 8

static u8  cur_attr = 0x0F;
static u8  attr_stack[ATTR_STACK_MAX];
static int attr_sp = 0;

static int cur_row = 0;
static int cur_col = 0;
static enum vga_cursor_shape cur_shape = VGA_CURSOR_UNDERLINE;

static int scroll_top = 0;
static int scroll_bottom = SCR_ROWS - 1;

/* Kurzor szinkronizalsa: akkor is frissitjuk a vga.c szoftveres kurzorat, ha a
   kurzor rejtett, igy `kprintf` es `scr_*` soha nem kerulnek szinkronbol. */
static void sync_cursor_locked(void) {
    vga_hw_set_cursor_pos((u16)(cur_row * SCR_COLS + cur_col));
}

void scr_set_attr(u8 attr) {
    u32 f = vga_begin();
    cur_attr = attr;
    vga_set_color(attr);
    vga_end(f);
}

u8 scr_get_attr(void) {
    return cur_attr;
}

void scr_push_attr(u8 attr) {
    u32 f = vga_begin();
    if (attr_sp < ATTR_STACK_MAX) attr_stack[attr_sp++] = cur_attr;
    cur_attr = attr;
    vga_set_color(attr);
    vga_end(f);
}

void scr_pop_attr(void) {
    u32 f = vga_begin();
    if (attr_sp > 0) {
        cur_attr = attr_stack[--attr_sp];
        vga_set_color(cur_attr);
    }
    vga_end(f);
}

void scr_set_cursor_shape(enum vga_cursor_shape shape) {
    u32 f = vga_begin();
    cur_shape = shape;
    vga_hw_set_cursor_shape(shape);
    sync_cursor_locked();
    vga_end(f);
}

void scr_set_scroll_region(int top_row, int bottom_row) {
    u32 f = vga_begin();
    if (top_row < 0) top_row = 0;
    if (bottom_row >= SCR_ROWS) bottom_row = SCR_ROWS - 1;
    if (top_row <= bottom_row) {
        scroll_top = top_row;
        scroll_bottom = bottom_row;
        if (cur_row < scroll_top) cur_row = scroll_top;
        if (cur_row > scroll_bottom) cur_row = scroll_bottom;
        sync_cursor_locked();
    }
    vga_end(f);
}

void scr_reset_scroll_region(void) {
    scr_set_scroll_region(0, SCR_ROWS - 1);
}

/* A hivas feltetelezi, hogy vga_begin() (IRQ + preemptcio tilt) aktiv. */
static void scr_scroll_locked(int lines) {
    int span = scroll_bottom - scroll_top + 1;
    u16 blank = vga_cell(' ', cur_attr);

    if (lines >= span) {
        for (int r = scroll_top; r <= scroll_bottom; r++) {
            for (int c = 0; c < SCR_COLS; c++) {
                VGA_MEM[r * SCR_COLS + c] = blank;
            }
        }
    } else {
        for (int r = scroll_top; r <= scroll_bottom - lines; r++) {
            for (int c = 0; c < SCR_COLS; c++) {
                VGA_MEM[r * SCR_COLS + c] = VGA_MEM[(r + lines) * SCR_COLS + c];
            }
        }
        for (int r = scroll_bottom - lines + 1; r <= scroll_bottom; r++) {
            for (int c = 0; c < SCR_COLS; c++) {
                VGA_MEM[r * SCR_COLS + c] = blank;
            }
        }
    }
    sync_cursor_locked();
}

void scr_scroll(int lines) {
    if (lines <= 0) return;
    u32 f = vga_begin();
    scr_scroll_locked(lines);
    vga_end(f);
}

void scr_save_state(struct scr_state *st) {
    if (!st) return;
    u32 f = vga_begin();
    st->attr = cur_attr;
    st->row = cur_row;
    st->col = cur_col;
    st->shape = cur_shape;
    st->scroll_top = scroll_top;
    st->scroll_bottom = scroll_bottom;
    st->attr_sp = attr_sp;
    for (int i = 0; i < ATTR_STACK_MAX; i++) st->attr_stack[i] = attr_stack[i];
    vga_end(f);
}

void scr_restore_state(const struct scr_state *st) {
    if (!st) return;
    u32 f = vga_begin();
    cur_attr = st->attr;
    /* A vga.c szoftveres kurzora az iranyado (kprintf/vga_putc/scr_* is mozgatja). */
    u16 pos = vga_cursor_pos();
    if (pos >= VGA_CELLS) pos = VGA_CELLS - 1;
    cur_row = pos / SCR_COLS;
    cur_col = pos % SCR_COLS;
    cur_shape = st->shape;
    scroll_top = st->scroll_top;
    scroll_bottom = st->scroll_bottom;
    attr_sp = st->attr_sp;
    if (attr_sp > ATTR_STACK_MAX) attr_sp = ATTR_STACK_MAX;
    if (attr_sp < 0) attr_sp = 0;
    for (int i = 0; i < ATTR_STACK_MAX; i++) attr_stack[i] = st->attr_stack[i];
    vga_set_color(cur_attr);
    vga_hw_set_cursor_shape(cur_shape);
    sync_cursor_locked();
    vga_end(f);
}

void scr_clear(u8 attr) {
    u32 f = vga_begin();
    cur_attr = attr;
    vga_set_color(attr);
    u16 blank = vga_cell(' ', cur_attr);
    for (int i = 0; i < SCR_ROWS * SCR_COLS; i++) {
        VGA_MEM[i] = blank;
    }
    cur_row = scroll_top;
    cur_col = 0;
    sync_cursor_locked();
    vga_end(f);
}

void scr_set_cursor(int row, int col) {
    u32 f = vga_begin();
    if (row < 0) row = 0;
    if (row >= SCR_ROWS) row = SCR_ROWS - 1;
    if (col < 0) col = 0;
    if (col >= SCR_COLS) col = SCR_COLS - 1;
    cur_row = row;
    cur_col = col;
    sync_cursor_locked();
    vga_end(f);
}

void scr_get_cursor(int *row, int *col) {
    u32 f = vga_begin();
    if (row) *row = cur_row;
    if (col) *col = cur_col;
    vga_end(f);
}

void scr_putc_at(int row, int col, char c, u8 attr) {
    if (row < 0 || row >= SCR_ROWS || col < 0 || col >= SCR_COLS) return;
    u32 f = vga_begin();
    VGA_MEM[row * SCR_COLS + col] = vga_cell(c, attr);
    vga_end(f);
}

void scr_puts_at(int row, int col, const char *s, u8 attr) {
    if (!s || row < 0 || row >= SCR_ROWS) return;
    u32 f = vga_begin();
    int c = col;
    while (*s && c < SCR_COLS) {
        if (c >= 0) VGA_MEM[row * SCR_COLS + c] = vga_cell(*s, attr);
        s++;
        c++;
    }
    vga_end(f);
}

void scr_printf_at(int row, int col, u8 attr, const char *fmt, ...) {
    if (!fmt || row < 0 || row >= SCR_ROWS) return;
    int save_r, save_c;
    scr_get_cursor(&save_r, &save_c);
    scr_push_attr(attr);
    scr_set_cursor(row, col);

    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);

    scr_pop_attr();
    scr_set_cursor(save_r, save_c);
}

void scr_putc(char c) {
    u32 f = vga_begin();
    serial_putc(c);                                       /* soros konzolra is tukrozzuk */
    if (cur_row < scroll_top) cur_row = scroll_top;
    if (c == '\n') {
        cur_col = 0;
        cur_row++;
    } else if (c == '\r') {
        cur_col = 0;
    } else if (c == '\t') {
        cur_col = (cur_col + 4) & ~3;
        if (cur_col >= SCR_COLS) {
            cur_col = 0;
            cur_row++;
        }
    } else if (c == '\b') {
        if (cur_col > 0) {
            cur_col--;
        } else if (cur_row > scroll_top) {
            cur_row--;
            cur_col = SCR_COLS - 1;
        }
        VGA_MEM[cur_row * SCR_COLS + cur_col] = vga_cell(' ', cur_attr);
    } else {
        VGA_MEM[cur_row * SCR_COLS + cur_col] = vga_cell(c, cur_attr);
        cur_col++;
        if (cur_col >= SCR_COLS) {
            cur_col = 0;
            cur_row++;
        }
    }

    if (cur_row > scroll_bottom) {
        int diff = cur_row - scroll_bottom;
        scr_scroll_locked(diff);       /* a zarolast vegig tartjuk: nem csuszhat be masik task */
        cur_row = scroll_bottom;
    }

    sync_cursor_locked();
    vga_end(f);
}

void scr_puts(const char *s) {
    if (!s) return;
    while (*s) scr_putc(*s++);
}

void scr_vprintf(const char *fmt, va_list ap) {
    kvprintf(fmt, ap);
}

void scr_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
}

void scr_fill_rect(int row, int col, int height, int width, char ch, u8 attr) {
    if (height <= 0 || width <= 0) return;
    for (int r = row; r < row + height; r++) {
        for (int c = col; c < col + width; c++) {
            scr_putc_at(r, c, ch, attr);
        }
    }
}

void scr_draw_box(int row, int col, int height, int width, u8 attr, int dbl) {
    if (height < 2 || width < 2) return;
    char tl = dbl ? (char)0xC9 : (char)0xDA;
    char tr = dbl ? (char)0xBB : (char)0xBF;
    char bl = dbl ? (char)0xC8 : (char)0xC0;
    char br = dbl ? (char)0xBC : (char)0xD9;
    char h  = dbl ? (char)0xCD : (char)0xC4;
    char v  = dbl ? (char)0xBA : (char)0xB3;

    scr_putc_at(row, col, tl, attr);
    scr_putc_at(row, col + width - 1, tr, attr);
    scr_putc_at(row + height - 1, col, bl, attr);
    scr_putc_at(row + height - 1, col + width - 1, br, attr);

    for (int c = col + 1; c < col + width - 1; c++) {
        scr_putc_at(row, c, h, attr);
        scr_putc_at(row + height - 1, c, h, attr);
    }
    for (int r = row + 1; r < row + height - 1; r++) {
        scr_putc_at(r, col, v, attr);
        scr_putc_at(r, col + width - 1, v, attr);
    }
}

void scr_init(void) {
    vga_hw_init();
    cur_attr = vga_attr(VGA_WHITE, VGA_BLACK);
    vga_set_color(cur_attr);
    attr_sp = 0;
    scroll_top = 0;
    scroll_bottom = SCR_ROWS - 1;
    cur_shape = VGA_CURSOR_UNDERLINE;
    scr_clear(cur_attr);
}
