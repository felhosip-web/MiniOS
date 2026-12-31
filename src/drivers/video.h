#ifndef VIDEO_H
#define VIDEO_H

#include "kernel/types.h"
#include "kernel/abi.h"

/* Minimalis VGA grafikus mod (mode 13h): 320 x 200 pixel, 256 szin,
   linearis framebuffer a 0xA0000 cimen. A szoveges konzol (0xB8000) allapota
   mentve marad, ESC-vel / video_exit()-tel visszaall. A geometria es a modszamok
   az ABI-ban (kernel/abi.h) vannak, hogy a felhasznaloi programok is lassak. */

/* Az elso 16 szin a klaszikus VGA-paletta; 16..231 a 6x6x6 szinkocka. */
#define V_BLACK   0u
#define V_BLUE    1u
#define V_GREEN   2u
#define V_CYAN    3u
#define V_RED     4u
#define V_MAGENTA 5u
#define V_BROWN   6u
#define V_LGRAY   7u
#define V_DGRAY   8u
#define V_LBLUE   9u
#define V_LGREEN  10u
#define V_LCYAN   11u
#define V_LRED    12u
#define V_LMAGENTA 13u
#define V_YELLOW  14u
#define V_WHITE   15u

static inline u8 video_rgb(u8 r, u8 g, u8 b) {
    return (u8)(16u + (r % 6u) * 36u + (g % 6u) * 6u + (b % 6u));
}

void video_init(void);
int  video_mode(void);                     /* VIDEO_MODE_TEXT vagy VIDEO_MODE_GFX */
u16  video_boot_mode(void);                /* BIOS indalasi videomodus */
u32  video_owner(void);                    /* grafika tulajdonos PID (0 = kernel) */
void video_set_owner(u32 pid);
int  video_enter(void);                    /* szoveges allapot mentese + 13h beallitasa */
int  video_exit(void);                     /* szoveges mod es konzol visszaallitasa */
void video_show_and_wait(void);            /* demo + ESC/q-re vissza */

void video_clear(u8 c);
void video_pixel(int x, int y, u8 c);
u8   video_pixel_get(int x, int y);
void video_rect(int x, int y, int w, int h, u8 c);
void video_frame(int x, int y, int w, int h, u8 c);
void video_line(int x1, int y1, int x2, int y2, u8 c);
void video_text(int x, int y, const char *s, u8 c);  /* 5x7 bitmap font, ASCII 32..126 */
void video_demo(void);                     /* minimalis grafikus belepő kepernyő */

void video_release_current(void);          /* folyamat kilepesekor: grafika visszaallitasa */

#endif
