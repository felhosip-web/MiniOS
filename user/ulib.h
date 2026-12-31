#ifndef ULIB_H
#define ULIB_H
/* Mini "libc" a felhasznaloi programoknak: rendszerhivasok + par segedfuggveny. */
#include "abi.h"

typedef unsigned char u8;
typedef unsigned int u32;

static inline int sys0(int nr) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr) : "memory"); return r;
}
static inline int sys1(int nr, int a) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr), "b"(a) : "memory"); return r;
}
static inline int sys2(int nr, int a, int b) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr), "b"(a), "c"(b) : "memory"); return r;
}
static inline int sys3(int nr, int a, int b, int c) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr), "b"(a), "c"(b), "d"(c) : "memory"); return r;
}
static inline int sys4(int nr, int a, int b, int c, int d) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr), "b"(a), "c"(b), "d"(c), "S"(d) : "memory"); return r;
}
static inline int sys5(int nr, int a, int b, int c, int d, int e) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e) : "memory"); return r;
}

static inline void u_exit(int code)             { sys1(SYS_EXIT, code); for (;;) {} }
static inline int  u_write(int fd, const void *b, u32 n) { return sys3(SYS_WRITE, fd, (int)b, (int)n); }
static inline int  u_read(int fd, void *b, u32 n)        { return sys3(SYS_READ, fd, (int)b, (int)n); }
static inline int  u_open(const char *p, int flags)      { return sys3(SYS_OPEN, (int)p, flags, 0); }
static inline int  u_close(int fd)              { return sys1(SYS_CLOSE, fd); }
static inline int  u_getpid(void)               { return sys0(SYS_GETPID); }
static inline int  u_sleep_ms(int ms)           { return sys1(SYS_SLEEP, ms); }
static inline int  u_brk(void *p)               { return sys1(SYS_BRK, (int)p); }
static inline void u_yield(void)                { sys0(SYS_YIELD); }
static inline int  u_uptime(void)               { return sys0(SYS_UPTIME); }

/* VGA 13h grafikus API (320x200, 256 szin; eloter folyamat foglalhatja el).
   A szinek: 0..15 az EGA-paletta, 16..231 a 6x6x6 szinkocka, 232..255 szurke. */
static inline int  u_video_info(void)           { return sys0(SYS_VIDEO_INFO); }
static inline int  u_video_enter(void)          { return sys0(SYS_VIDEO_ENTER); }
static inline int  u_video_exit(void)           { return sys0(SYS_VIDEO_EXIT); }
static inline int  u_video_clear(u8 c)          { return sys1(SYS_VIDEO_CLEAR, c); }
static inline int  u_video_pixel(int x, int y, u8 c) { return sys3(SYS_VIDEO_PIXEL, x, y, c); }
static inline int  u_video_line(int x1, int y1, int x2, int y2, u8 c) {
    return sys5(SYS_VIDEO_LINE, x1, y1, x2, y2, c);
}
static inline int  u_video_rect(int x, int y, int w, int h, u8 c) {
    return sys5(SYS_VIDEO_RECT, x, y, w, h, c);
}
static inline int  u_video_text(int x, int y, const char *s, u8 c) {
    return sys4(SYS_VIDEO_TEXT, x, y, (int)s, c);
}

static inline u32 u_strlen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static inline void u_puts(const char *s)  { u_write(1, s, u_strlen(s)); }
static inline void u_putdec(int v) {
    char b[12]; int i = 11; b[i] = 0;
    unsigned u = v < 0 ? 0u - (unsigned)v : (unsigned)v;
    do { b[--i] = '0' + u % 10; u /= 10; } while (u);
    if (v < 0) b[--i] = '-';
    u_puts(b + i);
}
static inline void u_puthex(u32 v) {
    const char *h = "0123456789ABCDEF";
    u_puts("0x");
    for (int i = 28; i >= 0; i -= 4) {
        u8 nib = (u8)((v >> i) & 0xF);
        u_write(1, &h[nib], 1);
    }
}
static inline int u_atoi(const char *s) {
    int v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return v;
}
static inline int u_streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
#endif
