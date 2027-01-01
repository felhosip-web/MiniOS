#include "drivers/vga.h"
#include "drivers/serial.h"
#include "kernel/io.h"
#include "kernel/irq.h"
#include "kernel/kit.h"
#include "kernel/task.h"

#define VGA_MEM   ((volatile u16 *)0xB8000)
#define CRTC_ADDR 0x3D4
#define CRTC_DATA 0x3D5
#define ATTR_ADDR 0x3C0
#define INP_STAT1 0x3DA

static int cursor = 0;
static u8  color  = 0x0F;
static enum vga_cursor_shape cur_shape = VGA_CURSOR_UNDERLINE;

#define BLANK vga_cell(' ', color)

static void crtc_write(u8 reg, u8 val) {
    outb(CRTC_ADDR, reg);
    outb(CRTC_DATA, val);
}

static u8 crtc_read(u8 reg) {
    outb(CRTC_ADDR, reg);
    return inb(CRTC_DATA);
}

void vga_hw_set_cursor_pos(u16 cell_idx) {
    u32 f = irq_lock();
    if (cell_idx >= VGA_CELLS) cell_idx = VGA_CELLS - 1;
    cursor = cell_idx;
    if (cur_shape != VGA_CURSOR_HIDDEN) {
        crtc_write(14, (u8)((cell_idx >> 8) & 0xFF));
        crtc_write(15, (u8)(cell_idx & 0xFF));
    }
    irq_unlock(f);
}

u16 vga_hw_get_cursor_pos(void) {
    u32 f = irq_lock();
    u8 hi = crtc_read(14);
    u8 lo = crtc_read(15);
    irq_unlock(f);
    return (u16)(((u16)hi << 8) | lo);
}

void vga_hw_set_cursor_shape(enum vga_cursor_shape shape) {
    u32 f = irq_lock();
    cur_shape = shape;
    if (shape == VGA_CURSOR_HIDDEN) {
        u8 r10 = crtc_read(0x0A);
        crtc_write(0x0A, (u8)(r10 | 0x20));
        u16 off = VGA_CELLS;
        crtc_write(14, (u8)((off >> 8) & 0xFF));
        crtc_write(15, (u8)(off & 0xFF));
    } else if (shape == VGA_CURSOR_BLOCK) {
        crtc_write(0x0A, 0x00);
        crtc_write(0x0B, 0x0F);
        crtc_write(14, (u8)((cursor >> 8) & 0xFF));
        crtc_write(15, (u8)(cursor & 0xFF));
    } else {
        crtc_write(0x0A, 0x0D);
        crtc_write(0x0B, 0x0E);
        crtc_write(14, (u8)((cursor >> 8) & 0xFF));
        crtc_write(15, (u8)(cursor & 0xFF));
    }
    irq_unlock(f);
}

void vga_hw_set_start_addr(u16 start_cell) {
    u32 f = irq_lock();
    crtc_write(0x0C, (u8)((start_cell >> 8) & 0xFF));
    crtc_write(0x0D, (u8)(start_cell & 0xFF));
    irq_unlock(f);
}

void vga_hw_enable_16_bg(int enable) {
    u32 f = irq_lock();
    (void)inb(INP_STAT1);
    outb(ATTR_ADDR, 0x10);
    u8 mode = inb(ATTR_ADDR);
    if (enable) mode &= (u8)~0x08;
    else        mode |= 0x08;
    (void)inb(INP_STAT1);
    outb(ATTR_ADDR, 0x10);
    outb(ATTR_ADDR, mode);
    (void)inb(INP_STAT1);
    outb(ATTR_ADDR, 0x20);
    irq_unlock(f);
}

void vga_hw_init(void) {
    vga_hw_enable_16_bg(1);
    vga_hw_set_start_addr(0);
    vga_hw_set_cursor_shape(VGA_CURSOR_UNDERLINE);
    vga_hw_set_cursor_pos(0);
}

/* A szoveges kepernyo 4000 cellajanak mentese/visszaallitasa (grafikus mod elott/utana). */
void vga_text_save(u16 *out) {
    if (!out) return;
    u32 f = vga_begin();
    for (int i = 0; i < VGA_CELLS; i++) out[i] = VGA_MEM[i];
    vga_end(f);
}

void vga_text_restore(const u16 *in) {
    if (!in) return;
    u32 f = vga_begin();
    for (int i = 0; i < VGA_CELLS; i++) VGA_MEM[i] = in[i];
    vga_end(f);
}

/* A kurzor szoftveres allapatanak mentese/visszaallitasa: rejtett kurzornal a
   CRTC a VGA_CELLS jelzot tartja, ezert a poziciot nem a CRTC-bol olvassuk. */
void vga_cursor_save(struct vga_cursor_state *st) {
    if (!st) return;
    u32 f = vga_begin();
    st->pos = cursor;
    st->shape = cur_shape;
    vga_end(f);
}

void vga_cursor_restore(const struct vga_cursor_state *st) {
    if (!st) return;
    u32 f = vga_begin();
    cursor = st->pos;
    cur_shape = st->shape;
    vga_hw_set_cursor_shape(cur_shape);
    vga_end(f);
}

u16 vga_cursor_pos(void) {
    u32 f = vga_begin();
    u16 pos = cursor;
    vga_end(f);
    return pos;
}

/* A sima irq_lock nem ved a preemptiv taskvaltas ellen (task_switch masik task vermere valt,
   aflags visszaallitasakor a masik task EFLAGS-e kerul vissza), ezert a konzol kritikus
   szakaszban a preemptciot is tiltjuk. */
u32 vga_begin(void) {
    task_preempt_disable();
    return irq_lock();
}
void vga_end(u32 flags) {
    irq_unlock(flags);
    task_preempt_enable();
}

void vga_set_color(u8 c) { color = c; }

void vga_clear(void) {
    u32 f = vga_begin();
    for (int i = 0; i < VGA_CELLS; i++) VGA_MEM[i] = BLANK;
    cursor = 0;
    if (cur_shape != VGA_CURSOR_HIDDEN) {
        crtc_write(14, 0);
        crtc_write(15, 0);
    }
    vga_end(f);
}

void vga_putc(char c) {
    u32 f = vga_begin();
    serial_putc(c);                                       /* soros konzolra is tukrozzuk */
    if (c == '\n') {
        cursor = (cursor / VGA_COLS + 1) * VGA_COLS;
    } else if (c == '\r') {
        cursor = (cursor / VGA_COLS) * VGA_COLS;
    } else if (c == '\t') {
        cursor = ((cursor / VGA_COLS) * VGA_COLS) + (((cursor % VGA_COLS) + 4) & ~3);
        if (cursor >= (cursor / VGA_COLS + 1) * VGA_COLS)
            cursor = (cursor / VGA_COLS + 1) * VGA_COLS;
    } else if (c == '\b') {
        if (cursor > 0) { cursor--; VGA_MEM[cursor] = BLANK; }
    } else {
        VGA_MEM[cursor++] = vga_cell(c, color);
    }
    if (cursor >= VGA_CELLS) {
        for (int i = 0; i < VGA_COLS * (VGA_ROWS - 1); i++)
            VGA_MEM[i] = VGA_MEM[i + VGA_COLS];
        for (int i = VGA_COLS * (VGA_ROWS - 1); i < VGA_CELLS; i++)
            VGA_MEM[i] = BLANK;
        cursor = VGA_COLS * (VGA_ROWS - 1);
    }
    if (cur_shape != VGA_CURSOR_HIDDEN) {
        crtc_write(14, (u8)((cursor >> 8) & 0xFF));
        crtc_write(15, (u8)(cursor & 0xFF));
    }
    vga_end(f);
}

void vga_print(const char *s) { while (*s) vga_putc(*s++); }

void vga_print_dec(u32 v) {
    char buf[11]; int i = 10; buf[i] = 0;
    do { buf[--i] = '0' + v % 10; v /= 10; } while (v);
    vga_print(buf + i);
}

void vga_print_hex(u32 v) {
    for (int i = 28; i >= 0; i -= 4) vga_putc("0123456789ABCDEF"[(v >> i) & 0xF]);
}

void vga_put_at(int col, int row, char c, u8 attr) {
    if (col < 0 || col >= VGA_COLS || row < 0 || row >= VGA_ROWS) return;
    u32 f = vga_begin();
    VGA_MEM[row * VGA_COLS + col] = vga_cell(c, attr);
    vga_end(f);
}

MODULE(1, "vga", "VGA/CRTC hardveres szoveges vezerlo", vga_hw_init);
