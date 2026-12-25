#include "lib/kprintf.h"
#include "drivers/vga.h"
#include "kernel/irq.h"

static void emit(const char *s, int width, int left, char pad) {
    int len = 0;
    while (s[len]) len++;
    if (!left) for (int i = len; i < width; i++) vga_putc(pad);
    vga_print(s);
    if (left)  for (int i = len; i < width; i++) vga_putc(' ');
}

static void utoa(char *out, u32 v, u32 base, int upper) {
    const char *d = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char t[12];
    int i = 0, j = 0;
    do { t[i++] = d[v % base]; v /= base; } while (v);
    while (i) out[j++] = t[--i];
    out[j] = 0;
}

void kvprintf(const char *fmt, va_list ap) {
    u32 fl = irq_lock();
    for (; *fmt; fmt++) {
        if (*fmt != '%') { vga_putc(*fmt); continue; }
        fmt++;
        int left = 0, width = 0;
        char pad = ' ';
        for (;; fmt++) {
            if (*fmt == '-') left = 1;
            else if (*fmt == '0') pad = '0';
            else break;
        }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');

        char buf[16];
        switch (*fmt) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            emit(s ? s : "(null)", width, left, ' ');
            break;
        }
        case 'c':
            buf[0] = (char)va_arg(ap, int);
            buf[1] = 0;
            emit(buf, width, left, ' ');
            break;
        case 'd': {
            int v = va_arg(ap, int);
            if (v < 0) {
                u32 m = 0u - (u32)v;
                if (pad == '0' && !left) {
                    vga_putc('-');
                    utoa(buf, m, 10, 0);
                    emit(buf, width > 0 ? width - 1 : 0, 0, '0');
                } else {
                    buf[0] = '-';
                    utoa(buf + 1, m, 10, 0);
                    emit(buf, width, left, ' ');
                }
            } else {
                utoa(buf, (u32)v, 10, 0);
                emit(buf, width, left, pad);
            }
            break;
        }
        case 'u':
            utoa(buf, va_arg(ap, u32), 10, 0);
            emit(buf, width, left, pad);
            break;
        case 'x':
            utoa(buf, va_arg(ap, u32), 16, 0);
            emit(buf, width, left, pad);
            break;
        case 'X':
            utoa(buf, va_arg(ap, u32), 16, 1);
            emit(buf, width, left, pad);
            break;
        case '%':
            vga_putc('%');
            break;
        case 0:
            irq_unlock(fl);
            return;
        default:
            vga_putc('%');
            vga_putc(*fmt);
            break;
        }
    }
    irq_unlock(fl);
}

void kprintf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
}
