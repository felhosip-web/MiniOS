#include "kernel/bootlog.h"
#include "drivers/pit.h"
#include "drivers/vga.h"
#include "lib/kprintf.h"
#include <stdarg.h>

static int bootlog_enabled = 1;

void bootlog_set_enabled(int enabled) {
    bootlog_enabled = enabled ? 1 : 0;
}

int bootlog_is_enabled(void) {
    return bootlog_enabled;
}

static void log_prefix(const char *status, u8 status_attr, const char *tag) {
    u32 ms = pit_uptime_ms();
    u32 sec = ms / 1000u;
    u32 hund = (ms % 1000u) / 10u;

    kprintf("[%3u.%02u] [", sec, hund);
    vga_set_color(status_attr);
    kprintf("%s", status);
    vga_set_color(vga_attr(VGA_WHITE, VGA_BLACK));
    kprintf("] ");
    if (tag && *tag) {
        kprintf("%s: ", tag);
    }
}

static void log_emit(const char *status, u8 attr, const char *tag, const char *fmt, va_list ap) {
    if (!bootlog_enabled) return;
    log_prefix(status, attr, tag);
    kvprintf(fmt, ap);
    kprintf("\n");
}

void bootlog_step(const char *tag, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_emit("....", vga_attr(VGA_LIGHT_GRAY, VGA_BLACK), tag, fmt, ap);
    va_end(ap);
}

void bootlog_ok(const char *tag, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_emit(" OK ", vga_attr(VGA_LIGHT_GREEN, VGA_BLACK), tag, fmt, ap);
    va_end(ap);
}

void bootlog_warn(const char *tag, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_emit("WARN", vga_attr(VGA_YELLOW, VGA_BLACK), tag, fmt, ap);
    va_end(ap);
}
