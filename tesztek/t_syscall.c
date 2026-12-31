/* Gazdagepes teszt: a rendszerhivasok vedelme valodi MonFS-sel es valodi cimter-kodddal. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <sys/mman.h>
#include "kernel/syscall.h"
#include "kernel/proc.h"
#include "kernel/uaccess.h"
#include "kernel/monfs.h"
#include "kernel/pmm.h"
#include "kernel/vmm.h"
#include "drivers/bdev.h"
#include "drivers/video.h"

/* ---- hamis fizikai memoria + lapkeret-kezelo ---- */
#define PHYS_BASE 0x30000000u
#define NFRAMES   2048
static unsigned char used[NFRAMES];
u32 pmm_alloc(void) { for (int i = 1; i < NFRAMES; i++) if (!used[i]) { used[i] = 1; return PHYS_BASE + i * 4096; } return 0; }
int pmm_free(u32 pa) { used[(pa - PHYS_BASE) / 4096] = 0; return 0; }
static u32 kpd; u32 vmm_kernel_pd(void) { return kpd; }

/* ---- hamis lemez a MonFS-hez ---- */
#define NBLK 1024
static unsigned char disk[NBLK][4096];
u32 bdev_block_count(void) { return NBLK; }
int bdev_read(u32 b, void *buf) { memcpy(buf, disk[b], 4096); return 0; }
int bdev_write(u32 b, const void *buf) { memcpy(disk[b], buf, 4096); return 0; }
int bdev_release_block(u32 b) { (void)b; return 0; }
int bdev_init_ramdisk(u32 n) { (void)n; return 0; }
u32 bdev_allocated_blocks(void) { return 0; }
void bootlog_ok(const char *a, const char *f, ...)   { (void)a; (void)f; }
void bootlog_warn(const char *a, const char *f, ...) { (void)a; (void)f; }
void bootlog_step(const char *a, const char *f, ...) { (void)a; (void)f; }
void bootlog_fail(const char *a, const char *f, ...) { (void)a; (void)f; }
int diskmgr_load_config(void) { return 0; }
void kprintf(const char *f, ...) { (void)f; }

/* ---- a folyamat es a kornyezete ---- */
static struct process P, Q;
static struct process *cur = &P;
struct process *proc_current(void) { return cur; }
int proc_is_foreground(const struct process *p) { return p == &P; }
int proc_fd_alloc(struct process *p, u8 kind, u8 w, int mfd) {
    for (int i = 3; i < PROC_FDS; i++) if (p->fd[i].kind == FD_NONE) { p->fd[i].kind = kind; p->fd[i].writable = w; p->fd[i].mfd = mfd; return i; }
    return -E_MFILE;
}
struct proc_fd *proc_fd_get(struct process *p, int fd) { if (fd < 0 || fd >= PROC_FDS || p->fd[fd].kind == FD_NONE) return 0; return &p->fd[fd]; }
void proc_fd_close(struct process *p, int fd) { struct proc_fd *e = proc_fd_get(p, fd); if (!e) return; if (e->kind == FD_FILE) monfs_close(e->mfd); e->kind = FD_NONE; }
int proc_brk(struct process *p, u32 want, u32 *out) { (void)p; if (want == 0) { *out = 0x40002000; return 0; } if (want > 0x40010000) return -E_NOMEM; *out = want; return 0; }
static jmp_buf exit_jb; static int exit_code, exit_reason;
void proc_exit_current(int code, int reason) { exit_code = code; exit_reason = reason; longjmp(exit_jb, 1); }
void task_sleep_ms(u32 ms) { (void)ms; }
int task_yield(void) { return 0; }
u32 pit_uptime_ms(void) { return 1234; }
void idt_set_gate(int v, void *h, unsigned char f) { (void)v; (void)h; (void)f; }

/* ---- konzol ---- */
static char con[4096]; static int conn;
void vga_putc(char c) { if (conn < 4095) con[conn++] = c; con[conn] = 0; }
u32 vga_begin(void) { return 0; }
void vga_end(u32 f) { (void)f; }
static const char *kbd_script; static int kbd_pos;
int keyboard_getchar_abortable(volatile int *abort) { if (abort && *abort) return -1; return kbd_script[kbd_pos] ? (unsigned char)kbd_script[kbd_pos++] : -1; }

/* ---- grafikus driver helyettesito a rendszerhivas-utvonal tesztelesehez ---- */
static int  v_mode = VIDEO_MODE_TEXT;
static u32  v_owner = 0;
static u16  v_boot_mode = 0x03;
static int  v_calls;
static char v_text[256];
static int  v_last[6];
int  video_mode(void) { return v_mode; }
u16  video_boot_mode(void) { return v_boot_mode; }
u32  video_owner(void) { return v_owner; }
void video_set_owner(u32 pid) { v_owner = pid; }
int  video_enter(void) { v_mode = VIDEO_MODE_GFX; return 0; }
int  video_exit(void) { v_mode = VIDEO_MODE_TEXT; v_owner = 0; return 0; }
void video_clear(u8 c) { v_calls++; v_last[0] = c; }
void video_pixel(int x, int y, u8 c) { v_calls++; v_last[0] = x; v_last[1] = y; v_last[2] = c; }
void video_line(int x1, int y1, int x2, int y2, u8 c) {
    v_calls++; v_last[0] = x1; v_last[1] = y1; v_last[2] = x2; v_last[3] = y2; v_last[4] = c;
}
void video_rect(int x, int y, int w, int h, u8 c) {
    v_calls++; v_last[0] = x; v_last[1] = y; v_last[2] = w; v_last[3] = h; v_last[4] = c;
}
void video_text(int x, int y, const char *s, u8 c) {
    v_calls++; v_last[0] = x; v_last[1] = y; v_last[2] = c;
    strncpy(v_text, s, sizeof v_text - 1); v_text[sizeof v_text - 1] = 0;
}

static int fails = 0;
#define EXPECT(c, ...) do { if (!(c)) { printf("HIBA: "); printf(__VA_ARGS__); printf(" (sor %d)\n", __LINE__); fails++; } } while (0)
#define UB 0x40001000u          /* RW felhasznaloi puffer (2 lap: 0x40001000 es 0x40002000) */

static int sc(u32 nr, u32 a, u32 b, u32 c) {
    struct syscall_regs r; memset(&r, 0, sizeof r);
    r.eax = nr; r.ebx = a; r.ecx = b; r.edx = c;
    if (setjmp(exit_jb)) return 0x7FFF0000 + exit_code;           /* a folyamat kilepett */
    return (int)syscall_dispatch(&r);
}
static int sc4(u32 nr, u32 a, u32 b, u32 c, u32 d) {
    struct syscall_regs r; memset(&r, 0, sizeof r);
    r.eax = nr; r.ebx = a; r.ecx = b; r.edx = c; r.esi = d;
    if (setjmp(exit_jb)) return 0x7FFF0000 + exit_code;
    return (int)syscall_dispatch(&r);
}
static int sc5(u32 nr, u32 a, u32 b, u32 c, u32 d, u32 e) {
    struct syscall_regs r; memset(&r, 0, sizeof r);
    r.eax = nr; r.ebx = a; r.ecx = b; r.edx = c; r.esi = d; r.edi = e;
    if (setjmp(exit_jb)) return 0x7FFF0000 + exit_code;
    return (int)syscall_dispatch(&r);
}
static void uput(u32 va, const char *s, u32 n) { if (copy_to_user(&P.as, va, s, n) != 0) { printf("uput hiba\n"); exit(9); } }
static void ustr(u32 va, const char *s) { uput(va, s, strlen(s) + 1); }

int main(void) {
    void *m = mmap((void *)PHYS_BASE, NFRAMES * 4096, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (m == MAP_FAILED) { perror("mmap"); return 2; }
    kpd = pmm_alloc(); memset((void *)(unsigned long)kpd, 0, 4096);
    memset(&P, 0, sizeof P);
    as_create(&P.as);
    as_map_new(&P.as, USER_BASE, 0);                               /* kod: csak olvashato */
    as_map_new(&P.as, UB, 1); as_map_new(&P.as, UB + 0x1000, 1);   /* adat */
    P.state = P_RUNNING; P.pid = 7;
    P.fd[0].kind = FD_CONSOLE_IN; P.fd[1].kind = FD_CONSOLE_OUT; P.fd[2].kind = FD_CONSOLE_OUT;
    monfs_format(32, 4);

    /* ---- write ---- */
    ustr(UB, "Szia");
    EXPECT(sc(SYS_WRITE, 1, UB, 4) == 4 && !strcmp(con, "Szia"), "write konzolra");
    EXPECT(sc(SYS_WRITE, 1, 0x1000, 16) == -E_FAULT, "write kernel cimrol");
    EXPECT(sc(SYS_WRITE, 1, 0xFFFFFFF0u, 4096) == -E_FAULT, "write tulcsordulo cim");
    EXPECT(sc(SYS_WRITE, 1, 0, 8) == -E_FAULT, "write 0 pointer");
    EXPECT(sc(SYS_WRITE, 1, USER_BASE, 8) == 8, "write RO lapbol (olvasas)");
    EXPECT(sc(SYS_WRITE, 77, UB, 1) == -E_BADF && sc(SYS_WRITE, -1, UB, 1) == -E_BADF, "write ervenytelen fd");
    EXPECT(sc(SYS_WRITE, 0, UB, 1) == -E_BADF, "write stdin-re");
    EXPECT(sc(SYS_WRITE, 1, UB, 0) == 0, "0 hosszu write");
    int r = sc(SYS_WRITE, 1, UB + 0x1000 + 4000, 200);            /* a 2. lap vegen tullog */
    EXPECT(r == -E_FAULT || (r >= 0 && r <= 96), "write lap vegen tulnyulo puffer: nem kernel hiba");
    conn = 0; con[0] = 0;
    char *nagy = malloc(8192); memset(nagy, 'x', 8192); uput(UB, nagy, 8192 > 8192 ? 8192 : 4096); /* 4096 bajt */
    r = sc(SYS_WRITE, 1, UB, 100000);
    EXPECT(r >= 0 && r <= 4096, "hatalmas hossz levagva, nem kernel hiba");

    /* ---- open: utvonal-vedelem ---- */
    ustr(UB, "/bin/hello");           EXPECT(sc(SYS_OPEN, UB, O_WRITE, 0) == -E_PERM, "vedett /bin irasra");
    ustr(UB, "/bin/uj");              EXPECT(sc(SYS_OPEN, UB, O_CREAT, 0) == -E_PERM, "vedett /bin letrehozas");
    ustr(UB, "/tmp/../bin/x");        EXPECT(sc(SYS_OPEN, UB, O_CREAT, 0) == -E_PERM, "'..' megkerules");
    ustr(UB, "//boot///kernel.bin");  EXPECT(sc(SYS_OPEN, UB, O_WRITE, 0) == -E_PERM, "dupla perjel megkerules");
    ustr(UB, "/./etc/x");             EXPECT(sc(SYS_OPEN, UB, O_WRITE, 0) == -E_PERM, "'.' megkerules");
    ustr(UB, "/../../boot/x");        EXPECT(sc(SYS_OPEN, UB, O_WRITE, 0) == -E_PERM, "'..' a gyokeren tul");
    ustr(UB, "/etcinfo");             EXPECT(sc(SYS_OPEN, UB, O_CREAT | O_WRITE, 0) >= 3, "vedett elotag csak konyvtarhataron er");
    sc(SYS_CLOSE, 3, 0, 0);
    ustr(UB, "fajl.txt");             EXPECT(sc(SYS_OPEN, UB, 0, 0) == -E_INVAL, "relativ utvonal");
    ustr(UB, "");                     EXPECT(sc(SYS_OPEN, UB, 0, 0) == -E_INVAL, "ures utvonal");
    EXPECT(sc(SYS_OPEN, 0x1000, 0, 0) == -E_FAULT, "open kernel cimrol");
    EXPECT(sc(SYS_OPEN, 0xFFFFFFFFu, 0, 0) == -E_FAULT, "open tulcsordulo cim");
    memset(nagy, 'A', 200); uput(UB, nagy, 200);                   /* nincs lezaro NUL, es hosszabb mint 64 */
    EXPECT(sc(SYS_OPEN, UB, 0, 0) == -E_NAMETOOLONG, "NUL nelkuli, tul hosszu utvonal");
    ustr(UB, "/nincsilyen");          EXPECT(sc(SYS_OPEN, UB, 0, 0) == -E_NOENT, "nem letezo fajl");

    /* ---- fajl: letrehozas, iras, olvasas ---- */
    ustr(UB, "/adat.txt");
    int fd = sc(SYS_OPEN, UB, O_CREAT | O_WRITE, 0);
    EXPECT(fd >= 3, "letrehozas + megnyitas");
    ustr(UB + 0x100, "tartalom!");
    EXPECT(sc(SYS_WRITE, fd, UB + 0x100, 9) == 9, "iras fajlba");
    EXPECT(sc(SYS_CLOSE, fd, 0, 0) == 0 && sc(SYS_CLOSE, fd, 0, 0) == -E_BADF, "close es dupla close");
    fd = sc(SYS_OPEN, UB, 0, 0);
    EXPECT(sc(SYS_WRITE, fd, UB + 0x100, 1) == -E_BADF, "iras csak olvashato fd-re");
    memset(nagy, 0, 64); uput(UB + 0x200, nagy, 64);
    EXPECT(sc(SYS_READ, fd, UB + 0x200, 64) == 9, "olvasas fajlbol");
    char back[16]; copy_from_user(back, &P.as, UB + 0x200, 10);
    EXPECT(!strcmp(back, "tartalom!"), "a visszaolvasott tartalom");
    EXPECT(sc(SYS_READ, fd, 0x1000, 8) == -E_FAULT || sc(SYS_READ, fd, 0x1000, 8) == 0, "read kernel cimre nem ir (nincs mit olvasni / hiba)");
    EXPECT(sc(SYS_CLOSE, 1, 0, 0) == -E_BADF, "a konzol fd nem zarhato");
    sc(SYS_CLOSE, fd, 0, 0);
    /* az olvasas a kernel cimre: kuldjunk adatot egy ujra nyitott fajlbol */
    fd = sc(SYS_OPEN, UB, 0, 0);
    EXPECT(sc(SYS_READ, fd, 0x1000, 8) == -E_FAULT, "read: kernel cimre irni tilos");
    EXPECT(sc(SYS_READ, fd, USER_BASE, 8) == -E_FAULT, "read: RO lapra irni tilos");
    sc(SYS_CLOSE, fd, 0, 0);

    /* ---- fd-kimerites: nem szivarog MonFS azonosito ---- */
    int opened[16], n = 0, last;
    while ((last = sc(SYS_OPEN, UB, 0, 0)) >= 0) opened[n++] = last;
    EXPECT(last == -E_MFILE && n == PROC_FDS - 3, "fd-tabla kimerites");
    for (int i = 0; i < n; i++) sc(SYS_CLOSE, opened[i], 0, 0);
    EXPECT(sc(SYS_OPEN, UB, 0, 0) >= 3, "a MonFS azonositok visszakerultek (nincs szivargas)");

    /* ---- konzol bemenet: visszhang, backspace, hibas cel ---- */
    conn = 0; con[0] = 0; kbd_script = "ab\bc\n"; kbd_pos = 0;
    r = sc(SYS_READ, 0, UB + 0x300, 64);
    EXPECT(r == 3, "sorbemenet hossza");
    copy_from_user(back, &P.as, UB + 0x300, 3);
    EXPECT(!memcmp(back, "ac\n", 3), "sorbemenet tartalma (backspace-szel)");
    kbd_script = "x\n"; kbd_pos = 0;
    EXPECT(sc(SYS_READ, 0, 0x1000, 8) == -E_FAULT, "stdin -> kernel cim: hiba");
    kbd_script = ""; kbd_pos = 0; P.killed = 1;
    r = sc(SYS_READ, 0, UB, 8);
    EXPECT(r == 0x7FFF0000 + 137 && exit_reason == EXIT_KILLED, "kilovesi keres a hivas vegen");
    P.killed = 0;

    /* ---- a celterulet ellenorzese MINDEN mellekhatas elott (nem fogyhat el adat hibas pointernel) ---- */
    ustr(UB, "/olv.txt");
    fd = sc(SYS_OPEN, UB, O_CREAT | O_WRITE, 0);
    ustr(UB + 0x100, "0123456789");
    EXPECT(sc(SYS_WRITE, fd, UB + 0x100, 10) == 10, "elokeszites: 10 bajtos fajl");
    sc(SYS_CLOSE, fd, 0, 0);
    ustr(UB, "/olv.txt");
    fd = sc(SYS_OPEN, UB, 0, 0);
    EXPECT(sc(SYS_READ, fd, 0x1000, 4) == -E_FAULT, "read: kernel cel");
    EXPECT(sc(SYS_READ, fd, USER_BASE, 4) == -E_FAULT, "read: csak olvashato lap a cel");
    EXPECT(sc(SYS_READ, fd, UB + 0x1FFC, 10) == -E_FAULT, "read: a cel a lekepezett resz vegen tulnyul");
    EXPECT(sc(SYS_READ, fd, 0xFFFFFFF0u, 10) == -E_FAULT, "read: tulcsordulo cel");
    memset(nagy, 0, 64); uput(UB + 0x200, nagy, 64);
    EXPECT(sc(SYS_READ, fd, UB + 0x200, 5) == 5, "read: a hibas hivasok utan az adat MEGVAN (1)");
    copy_from_user(back, &P.as, UB + 0x200, 5); back[5] = 0;
    EXPECT(!strcmp(back, "01234"), "a hibas olvasasok nem fogyasztottak a fajlbol: [%s]", back);
    EXPECT(sc(SYS_READ, fd, UB + 0x1FFC, 5) == -E_FAULT, "read: hibas cel kozben (2. hivas)");
    EXPECT(sc(SYS_READ, fd, UB + 0x200, 64) == 5, "read: a maradek 5 bajt megvan");
    copy_from_user(back, &P.as, UB + 0x200, 5); back[5] = 0;
    EXPECT(!strcmp(back, "56789"), "a pozicio nem lepett elore a hibas hivasoknal: [%s]", back);
    sc(SYS_CLOSE, fd, 0, 0);

    conn = 0; con[0] = 0; kbd_script = "abc\n"; kbd_pos = 0;
    EXPECT(sc(SYS_READ, 0, 0x1000, 8) == -E_FAULT, "stdin: kernel cel");
    EXPECT(kbd_pos == 0 && conn == 0, "hibas celnal nem fogyott billentyu (pos=%d) es nem volt visszhang (%d)", kbd_pos, conn);
    EXPECT(sc(SYS_READ, 0, UB + 0x1FFC, 8) == -E_FAULT && kbd_pos == 0 && conn == 0, "stdin: a cel tulnyul a lekepezett reszen: nincs mellekhatas");
    EXPECT(sc(SYS_READ, 0, USER_BASE, 8) == -E_FAULT && kbd_pos == 0, "stdin: csak olvashato cel");
    r = sc(SYS_READ, 0, UB + 0x300, 64);
    copy_from_user(back, &P.as, UB + 0x300, 4); back[4] = 0;
    EXPECT(r == 4 && !strcmp(back, "abc\n"), "stdin: a billentyuk a hibas hivasok utan is megvannak (%d, [%s])", r, back);

    /* iras: hibas forrasnal sem a fajlba, sem a konyzolra nem kerul semmi (nincs reszleges mellekhatas) */
    ustr(UB, "/w.txt");
    fd = sc(SYS_OPEN, UB, O_CREAT | O_WRITE, 0);
    memset(nagy, 'q', 600); uput(UB + 0x1000 + 0xF00, nagy, 0x100);          /* csak az elso 256 bajt lekepezett */
    conn = 0; con[0] = 0;
    EXPECT(sc(SYS_WRITE, fd, UB + 0x1000 + 0xF00, 600) == -E_FAULT, "write: a forras tulnyul a lekepezett reszen");
    EXPECT(sc(SYS_WRITE, 1, UB + 0x1000 + 0xF00, 600) == -E_FAULT && conn == 0, "write konzolra: nincs reszleges kiiras (%d)", conn);
    sc(SYS_CLOSE, fd, 0, 0);
    ustr(UB, "/w.txt");
    fd = sc(SYS_OPEN, UB, 0, 0);
    EXPECT(sc(SYS_READ, fd, UB + 0x200, 64) == 0, "write: a fajlba semmi nem kerult a hibas hivasbol");
    sc(SYS_CLOSE, fd, 0, 0);

    /* open(O_CREAT): tele fd-tablanal nem johet letre fajl (nincs mellekhatas a hiba elott) */
    {
        int fds[16], nf = 0, lf; ustr(UB, "/olv.txt");
        while ((lf = sc(SYS_OPEN, UB, 0, 0)) >= 0) fds[nf++] = lf;
        ustr(UB, "/nem_jon_letre.txt");
        EXPECT(sc(SYS_OPEN, UB, O_CREAT | O_WRITE, 0) == -E_MFILE, "open(O_CREAT) tele fd-tablanal: -E_MFILE");
        for (int i = 0; i < nf; i++) sc(SYS_CLOSE, fds[i], 0, 0);
        EXPECT(sc(SYS_OPEN, UB, 0, 0) == -E_NOENT, "a sikertelen open(O_CREAT) nem hozott letre fajlt");
    }

    /* ---- VGA 13h grafikus rendszerhivasok: tulajdonos es eloter ellenorzes ---- */
    Q.pid = 9; Q.state = P_RUNNING;
    v_mode = VIDEO_MODE_TEXT; v_owner = 0; v_boot_mode = 0x03; v_calls = 0;
    EXPECT(sc(SYS_VIDEO_INFO, 0, 0, 0) == ((0x03 << 16) | VIDEO_MODE_TEXT), "video_info szoveges modban");
    EXPECT(sc(SYS_VIDEO_CLEAR, 1, 0, 0) == -E_INVAL, "rajzolas szoveges modban tilos");
    EXPECT(sc(SYS_VIDEO_ENTER, 0, 0, 0) == 0 && v_mode == VIDEO_MODE_GFX && v_owner == P.pid,
           "eloter folyamat belép a grafikus modba");
    EXPECT(sc(SYS_VIDEO_INFO, 0, 0, 0) == ((0x03 << 16) | VIDEO_MODE_GFX), "video_info grafikus modban");
    EXPECT(sc(SYS_VIDEO_ENTER, 0, 0, 0) == 0 && v_calls == 0, "sajat mod ujrabelépese idempotens");
    EXPECT(sc(SYS_VIDEO_CLEAR, V_RED, 0, 0) == 0 && v_last[0] == V_RED, "video_clear parameter");
    EXPECT(sc(SYS_VIDEO_PIXEL, 12, 34, 5) == 0 && v_last[0] == 12 && v_last[1] == 34 && v_last[2] == 5,
           "video_pixel parameter");
    EXPECT(sc5(SYS_VIDEO_LINE, 1, 2, 3, 4, 6) == 0 &&
           v_last[0] == 1 && v_last[1] == 2 && v_last[2] == 3 && v_last[3] == 4 && v_last[4] == 6,
           "video_line parameter (ESI/EDI is atadodik)");
    EXPECT(sc5(SYS_VIDEO_RECT, 7, 8, 9, 10, 11) == 0 &&
           v_last[0] == 7 && v_last[1] == 8 && v_last[2] == 9 && v_last[3] == 10 && v_last[4] == 11,
           "video_rect parameter");
    ustr(UB, "Grafika");
    EXPECT(sc4(SYS_VIDEO_TEXT, 20, 30, UB, 15) == 0 &&
           !strcmp(v_text, "Grafika") && v_last[0] == 20 && v_last[1] == 30 && v_last[2] == 15,
           "video_text szoveg+felesz");
    EXPECT(sc4(SYS_VIDEO_TEXT, 0, 0, 0x1000, 15) == -E_FAULT, "video_text kernel cimrol tilos");
    EXPECT(sc4(SYS_VIDEO_TEXT, 0, 0, 0xFFFFFFF0u, 15) == -E_FAULT, "video_text tulcsordulo cim");
    EXPECT(v_calls == 5, "a hibas video_text nem rajzolt");

    cur = &Q;                                                   /* hatterfolyamat */
    EXPECT(sc(SYS_VIDEO_ENTER, 0, 0, 0) == -E_PERM, "nem eloter folyamat nem foglalhatja el a grafikat");
    EXPECT(sc(SYS_VIDEO_CLEAR, 0, 0, 0) == -E_PERM, "nem tulajdonos nem rajzolhat");
    EXPECT(sc(SYS_VIDEO_EXIT, 0, 0, 0) == -E_PERM, "nem tulajdonos nem allithatja vissza a modot");
    EXPECT(v_mode == VIDEO_MODE_GFX && v_owner == P.pid && v_calls == 5, "hatterfolyamat nem valtoztatott allapotot");
    cur = &P;
    EXPECT(sc(SYS_VIDEO_EXIT, 0, 0, 0) == 0 && v_mode == VIDEO_MODE_TEXT && v_owner == 0,
           "tulajdonos visszaallitja a szoveges modot");
    EXPECT(sc(SYS_VIDEO_ENTER, 0, 0, 0) == 0 && sc(SYS_VIDEO_EXIT, 0, 0, 0) == 0, " ujrafoglalas es kilepes");

    /* ---- egyeb ---- */
    EXPECT(sc(9999, 0, 0, 0) == -E_NOSYS && sc(0, 0, 0, 0) == -E_NOSYS && sc(0xFFFFFFFFu, 0, 0, 0) == -E_NOSYS, "ismeretlen szam");
    EXPECT(sc(SYS_GETPID, 0, 0, 0) == 7, "getpid");
    EXPECT(sc(SYS_UPTIME, 0, 0, 0) == 1234, "uptime");
    EXPECT(sc(SYS_BRK, 0xFFFFFFFFu, 0, 0) == -E_NOMEM, "brk hatalmas ertek");
    EXPECT(sc(SYS_EXIT, 5, 0, 0) == 0x7FFF0000 + 5 && exit_reason == EXIT_NORMAL, "exit");
    cur = NULL; EXPECT(sc(SYS_WRITE, 1, UB, 1) == -E_NOSYS, "kernel szal nem hivhat rendszerhivast");
    cur = &P;

    printf(fails ? "rendszerhivasok: %d HIBA\n" : "rendszerhivasok: minden teszt rendben\n", fails);
    return fails != 0;
}
void syscall_entry_asm(void) {}
