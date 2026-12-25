#include "kernel/kit.h"
#include "kernel/task.h"
#include "kernel/irq.h"
#include "drivers/pit.h"
#include "drivers/screen.h"
#include "lib/kprintf.h"

static void put_text_at(int col, int row, const char *s, u8 attr) {
    scr_puts_at(row, col, s, attr);
}

static void put_dec_at(int col, int row, u32 v, u8 attr) {
    for (int i = 5; i >= 0; i--) {
        char c = (v || i == 5) ? '0' + v % 10 : ' ';
        scr_putc_at(row, col + i, c, attr);
        v /= 10;
    }
}

static void feladat_ora(void *arg) {
    (void)arg;
    u8 attr = vga_attr(VGA_WHITE, VGA_BLUE);
    for (;;) {
        put_text_at(58, 0, "ido:", attr);
        put_dec_at(63, 0, pit_uptime_ms() / 1000, attr);
        put_text_at(69, 0, " mp", attr);
        task_sleep_ms(1000);
    }
}
TASK("ora", "Futo ora a jobb felso sarokban", feladat_ora);

static void feladat_pergo(void *arg) {
    static const char kar[] = "|/-\\";
    (void)arg;
    u8 attr = vga_attr(VGA_YELLOW, VGA_BLUE);
    for (int i = 0;; i++) {
        scr_putc_at(0, 76, kar[i & 3], attr);
        task_sleep_ms(120);
    }
}
TASK("pergo", "Forgo jelzo a sarokban", feladat_pergo);

static void feladat_szamlalo(void *arg) {
    u32 n = 0;
    (void)arg;
    u8 attr = vga_attr(VGA_WHITE, VGA_GREEN);
    for (;;) {
        put_text_at(58, 1, "szaml:", attr);
        put_dec_at(64, 1, n++, attr);
        task_yield();
    }
}
TASK("szamlalo", "Szamlalo, folyamatosan yield-el", feladat_szamlalo);

static void feladat_pocsek(void *arg) {
    u32 n = 0;
    (void)arg;
    u8 attr = vga_attr(VGA_WHITE, VGA_RED);
    for (;;) {
        put_text_at(58, 2, "pocsek:", attr);
        put_dec_at(65, 2, n++ >> 8, attr);
    }
}
TASK("pocsek", "Sosem lemondo feladat (kenyszeritett valtas teszt)", feladat_pocsek);

static struct waitq csengo = { "csengo" };

static void feladat_figyelo(void *arg) {
    u32 n = 0;
    (void)arg;
    u8 attr = vga_attr(VGA_WHITE, VGA_MAGENTA);
    for (;;) {
        u32 f = irq_lock();
        task_wait(&csengo);
        irq_unlock(f);
        put_text_at(58, 3, "csengo:", attr);
        put_dec_at(65, 3, ++n, attr);
    }
}
TASK("figyelo", "Alszik, amig a csenget parancs fel nem ebreszti", feladat_figyelo);

static void cmd_csenget(const char *arg) {
    (void)arg;
    kprintf("Felkeltve: %d feladat\n", task_wake(&csengo));
}
COMMAND("csenget|ring", "", "Felkelti a 'csengo'-re varakozo feladatot", cmd_csenget);
