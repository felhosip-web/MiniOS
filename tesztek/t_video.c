/* Gazdagepes teszt: VGA 13h grafikus primitvek, vago/visszazaras, bootinfo ABI. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "drivers/video.h"
#include "kernel/bootinfo.h"

/* A driver fuggosegeinek minimalis host-helyettesitoi. */
void task_preempt_disable(void) {}
void task_preempt_enable(void) {}
u32 vga_begin(void) { return 0; }
void vga_end(u32 f) { (void)f; }
struct process;
struct process *proc_current(void) { return 0; }
void kprintf(const char *fmt, ...) { (void)fmt; }
static int checks = 0, fails = 0;
#define CHECK(cond, msg) do { checks++; if (!(cond)) { printf("HIBA: %s (%s:%d)\n", msg, __FILE__, __LINE__); fails++; } } while (0)

/* A framebuffer tartalma csak a video_pixel_get-tel erheto el. */
static u8 at(int x, int y) { return video_pixel_get(x, y); }

int main(void) {
    /* bootinfo ABI: a video mezok a 0x320 offseten, a regi 0..0x31F resz valtozatlan */
    CHECK(sizeof(struct bootinfo) == 0x20, "bootinfo fejlec merete 0x20");
    CHECK(sizeof(struct e820_entry) == 24, "e820 bejegyzes 24 bajt");
    CHECK(BOOTINFO_VIDEO_OFF == 0x320, "video adatok 0x320-nál");
    CHECK(BOOTINFO_MAX_E820 * 24 + 0x20 == 0x320, "E820 tabla es video mezok nem fedik egymast");
    CHECK(BOOTINFO_FLAG_VIDEO == 0x04 && BOOTINFO_FLAG_GFXBOOT == 0x08, "video flagok");
    CHECK(BOOTINFO_VER == 2, "bootinfo verzio 2");
    CHECK(sizeof(struct bootinfo_video) == 8, "bootinfo_video merete");

    CHECK(video_mode() == VIDEO_MODE_TEXT, "kezdove szoveges mod");
    CHECK(video_boot_mode() == VIDEO_MODE_TEXT, "alapertelmezett boot modus");
    CHECK(video_owner() == 0, "nincs grafika tulajdonos");
    CHECK(at(0, 0) == 0 && at(319, 199) == 0, "szoveges modban nincs framebuffer");

    CHECK(video_enter() == 0, "video_enter");
    CHECK(video_mode() == VIDEO_MODE_GFX, "grafikus mod aktív");
    CHECK(video_enter() == 0, "ismetelt video_enter idempotens");

    video_clear(V_BLUE);
    CHECK(at(0, 0) == V_BLUE && at(319, 199) == V_BLUE, "video_clear teljes kepernyo");
    video_pixel(10, 20, V_RED);
    CHECK(at(10, 20) == V_RED && at(10, 21) == V_BLUE, "video_pixel");
    video_pixel(-1, 20, V_WHITE);
    video_pixel(320, 20, V_WHITE);
    video_pixel(10, -1, V_WHITE);
    video_pixel(10, 200, V_WHITE);
    CHECK(at(10, 20) == V_RED, "video_pixel hatar-ellenorzes");

    video_rect(5, 5, 10, 4, V_GREEN);
    CHECK(at(5, 5) == V_GREEN && at(14, 8) == V_GREEN, "video_rect bal felső + jobb also");
    CHECK(at(15, 8) == V_BLUE && at(5, 9) == V_BLUE, "video_rect nem ir tul");
    video_rect(-10, -5, 15, 8, V_YELLOW);
    CHECK(at(0, 0) == V_YELLOW && at(4, 2) == V_YELLOW && at(5, 2) == V_BLUE,
          "video_rect negativ koordinata vágása");
    video_rect(315, 195, 100, 100, V_CYAN);
    CHECK(at(319, 199) == V_CYAN && at(315, 195) == V_CYAN, "video_rect jobb also vagasa");
    video_rect(100, 100, 0, 10, V_RED);
    video_rect(100, 100, 10, 0, V_RED);
    CHECK(at(100, 100) == V_BLUE, "video_rect 0 meret nem rajzol");
    video_rect(0x7FFFFFFF, 0, 100, 10, V_RED);
    video_rect(-100, -100, 0x7FFFFFFF, 0x7FFFFFFF, V_LGRAY);
    CHECK(at(0, 0) == V_LGRAY && at(319, 199) == V_LGRAY, "video_rect 32 bites tulcsordulas ellen védett");

    video_clear(V_BLACK);
    video_frame(10, 10, 20, 15, V_LCYAN);
    CHECK(at(10, 10) == V_LCYAN && at(29, 24) == V_LCYAN, "video_frame sarokpixelek");
    CHECK(at(11, 11) == V_BLACK && at(28, 23) == V_BLACK, "video_frame belseje ures");
    video_frame(0x7FFFFFFF, 0x7FFFFFF0, 10, 10, V_RED);
    video_frame(-0x7FFFFFFF - 1, -0x7FFFFFFF - 1, 0x7FFFFFFF, 0x7FFFFFFF, V_WHITE);
    CHECK(at(10, 10) == V_LCYAN && at(100, 100) == V_BLACK, "video_frame tulcsordulas nem rajzol");
    video_frame(0, 0, VIDEO_WIDTH, VIDEO_HEIGHT, V_WHITE);
    CHECK(at(0, 0) == V_WHITE && at(319, 199) == V_WHITE, "video_frame teljes kepernyo");

    video_clear(V_BLACK);
    video_line(0, 0, 10, 10, V_WHITE);
    CHECK(at(0, 0) == V_WHITE && at(5, 5) == V_WHITE && at(10, 10) == V_WHITE,
          "video_line atlo (Bresenham)");
    CHECK(at(0, 1) == V_BLACK && at(10, 9) == V_BLACK, "video_line nem szor szet");

    video_line(50, 100, 250, 100, V_LRED);
    CHECK(at(50, 100) == V_LRED && at(150, 100) == V_LRED && at(250, 100) == V_LRED,
          "video_line vizszintes");

    /* Tababol kivulo, de a kepernyot atszelo szakasz: levasas után is rajzol. */
    video_clear(V_BLACK);
    video_line(-5000, 100, 5000, 100, V_LGREEN);
    CHECK(at(0, 100) == V_LGREEN && at(160, 100) == V_LGREEN && at(319, 100) == V_LGREEN,
          "video_line negativ es tul nagy vegertek levagasa");
    video_line(-100000, -100000, 100000, 100000, V_YELLOW);
    CHECK(at(0, 0) == V_YELLOW && at(100, 100) == V_YELLOW && at(199, 199) == V_YELLOW,
          "video_line atlo levagasa");
    video_line(-100, -100, -10, -10, V_RED);
    video_line(400, 400, 500, 500, V_RED);
    int red = 0;
    for (int y = 0; y < VIDEO_HEIGHT; y++)
        for (int x = 0; x < VIDEO_WIDTH; x++)
            if (at(x, y) == V_RED) red++;
    CHECK(red == 0 && at(0, 0) == V_YELLOW && at(199, 199) == V_YELLOW,
          "video_line teljesen kivul nem rajzol");
    video_line(77, 88, 77, 88, V_CYAN);
    CHECK(at(77, 88) == V_CYAN, "video_line pont");

    /* 5x7 font: 'A' (0x41 -> index 0x21) első sora 0x0E = 01110, azaz x+1..x+3. */
    video_clear(V_BLACK);
    video_text(20, 30, "A", V_WHITE);
    CHECK(at(20, 30) == V_BLACK && at(21, 30) == V_WHITE && at(22, 30) == V_WHITE &&
          at(23, 30) == V_WHITE && at(24, 30) == V_BLACK, "video_text 'A' első sor");
    CHECK(at(20, 36) == V_WHITE && at(24, 36) == V_WHITE &&
          at(21, 36) == V_BLACK && at(23, 36) == V_BLACK, "video_text 'A' utolso sor");
    video_text(318, 30, "ABC", V_RED);
    CHECK(at(319, 30) == V_RED, "video_text jobb szel vágása");
    video_text(0, 195, "\x80", V_LBLUE);
    CHECK(at(1, 195) == V_LBLUE, "video_text nem ASCII -> '?'");
    video_clear(V_BLACK);
    video_text(0, 2147483647, "A", V_WHITE);
    video_text(0, (-2147483647 - 1), "A", V_WHITE);
    video_text(2147483647, 10, "A", V_WHITE);
    CHECK(at(0, 0) == V_BLACK && at(10, 10) == V_BLACK,
          "video_text szelsoseges y/x nem rajzol es nem csordul tul");

    /* Determinista fuzz: szeles/szello koordinatak, ASan/UBSan alatt a tombhatar
       tulirasa azonnal kiderulne. */
    unsigned seed = 0x12345678u;
    for (int i = 0; i < 400; i++) {
        seed = seed * 1664525u + 1013904223u; int x1 = (int)seed;
        seed = seed * 1664525u + 1013904223u; int y1 = (int)seed;
        seed = seed * 1664525u + 1013904223u; int x2 = (int)seed;
        seed = seed * 1664525u + 1013904223u; int y2 = (int)seed;
        seed = seed * 1664525u + 1013904223u; int w  = (int)(seed % 700u) - 100;
        seed = seed * 1664525u + 1013904223u; int h  = (int)(seed % 500u) - 100;
        video_line(x1, y1, x2, y2, (u8)(i & 0xFF));
        video_rect(x1, y1, w, h, (u8)(i & 0xFF));
        video_frame(x1, y1, w, h, (u8)(i & 0xFF));
        video_text(x1, y1, "MINIOS", (u8)(i & 0xFF));
    }
    CHECK(at(0, 0) <= 255, "fuzz utan a framebuffer olvashato");

    CHECK(video_rgb(0, 0, 0) == 16 && video_rgb(5, 5, 5) == 231, "6x6x6 szinkocka palatta");
    video_demo();
    CHECK(at(0, 0) == V_BLUE && at(4, 4) == V_LCYAN, "video_demo hatter es keret");
    CHECK(at(14 + 240 + 40 + 6, 108) != V_BLUE, "video_demo szinkocka");

    video_set_owner(42);
    CHECK(video_owner() == 42, "tulajdonos beallitasa");
    CHECK(video_exit() == 0, "video_exit");
    CHECK(video_mode() == VIDEO_MODE_TEXT && video_owner() == 0, "szoveges mod visszaallt");
    CHECK(video_exit() == 0, "ismetelt video_exit idempotens");
    CHECK(video_enter() == 0 && video_mode() == VIDEO_MODE_GFX, "ujra belépés");
    video_exit();

    printf("video (VGA 13h) teszt: %d ellenorzes, %d hiba\n", checks, fails);
    return fails ? 1 : 0;
}
