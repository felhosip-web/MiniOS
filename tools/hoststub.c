/* A kernel altal elvart szolgaltatasok gazdagepes megvalositasa (lemezkep, kiiras, memoria). */
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "tools/hoststub.h"
#include "kernel/types.h"

static int img_fd = -1;
static unsigned long long img_off;
static u32 img_blocks;

int hs_open_image(const char *path, unsigned long long offset, int create_mb) {
    if (create_mb > 0) {
        img_fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (img_fd < 0) return -1;
        if (ftruncate(img_fd, (off_t)(offset + (unsigned long long)create_mb * 1024 * 1024)) != 0) return -2;
    } else {
        img_fd = open(path, O_RDWR);
        if (img_fd < 0) return -1;
    }
    struct stat st;
    if (fstat(img_fd, &st) != 0) return -3;
    img_off = offset;
    if ((unsigned long long)st.st_size < offset) return -4;
    img_blocks = (u32)(((unsigned long long)st.st_size - offset) / 4096);
    return 0;
}

void hs_close_image(void) { if (img_fd >= 0) { fsync(img_fd); close(img_fd); img_fd = -1; } }

u32 bdev_block_count(void) { return img_blocks; }
int bdev_read(u32 b, void *buf) {
    if (b >= img_blocks) return -1;
    return pread(img_fd, buf, 4096, (off_t)(img_off + (unsigned long long)b * 4096)) == 4096 ? 0 : -1;
}
int bdev_write(u32 b, const void *buf) {
    if (b >= img_blocks) return -1;
    return pwrite(img_fd, buf, 4096, (off_t)(img_off + (unsigned long long)b * 4096)) == 4096 ? 0 : -1;
}
int bdev_release_block(u32 b) { (void)b; return 0; }
int bdev_init_ramdisk(u32 n) { (void)n; return 0; }
u32 bdev_allocated_blocks(void) { return 0; }

void kprintf(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); fflush(stdout); }
void bootlog_ok(const char *a, const char *f, ...)   { (void)a; (void)f; }
void bootlog_warn(const char *a, const char *f, ...) { (void)a; (void)f; }
void bootlog_step(const char *a, const char *f, ...) { (void)a; (void)f; }
void bootlog_fail(const char *a, const char *f, ...) { (void)a; (void)f; }
int diskmgr_load_config(void) { return 0; }
void *kmalloc(u32 n) { return malloc(n ? n : 1); }
int kfree(void *p) { free(p); return 0; }
char keyboard_getchar(void) { int c = getchar(); return c == EOF ? 'q' : (char)c; }
