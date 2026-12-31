#include "kernel/syscall.h"
#include "kernel/idt.h"
#include "kernel/kit.h"
#include "kernel/proc.h"
#include "kernel/uaccess.h"
#include "kernel/monfs.h"
#include "drivers/pit.h"
#include "drivers/vga.h"
#include "drivers/video.h"
#include "drivers/keyboard.h"
#include "lib/kstring.h"
#include "lib/kprintf.h"

void syscall_entry_asm(void);

#ifndef MINIOS_HOST
/* int 0x80 belepesi pont: a felhasznaloi regiszterek mentese, dispatch, az eredmeny EAX-be irasa.
   A CPU a gate-en at a TSS.esp0 (= a folyamat sajat kernel verme) vermere valt. */
__asm__(
    ".pushsection .text\n"
    ".globl syscall_entry_asm\n"
    "syscall_entry_asm:\n"
    "    pushl $0\n"                 /* err_code helye */
    "    pushl $0x80\n"              /* int_no */
    "    pushal\n"
    "    pushl %ds\n"
    "    pushl %es\n"
    "    pushl %fs\n"
    "    pushl %gs\n"
    "    cld\n"
    "    movw $0x10, %ax\n"          /* kernel adatszegmens */
    "    movw %ax, %ds\n"
    "    movw %ax, %es\n"
    "    movw %ax, %fs\n"
    "    movw %ax, %gs\n"
    "    pushl %esp\n"               /* arg: struct syscall_regs * */
    "    call syscall_dispatch\n"
    "    addl $4, %esp\n"
    "    movl %eax, 44(%esp)\n"      /* 16 (szegmensek) + 28 (eax a pushal-ban) */
    "    popl %gs\n"
    "    popl %fs\n"
    "    popl %es\n"
    "    popl %ds\n"
    "    popal\n"
    "    addl $8, %esp\n"
    "    iret\n"
    ".popsection\n"
);
#endif

#define SYS_IO_MAX    4096          /* egy hivasban legfeljebb ennyi bajt */
#define SYS_SLEEP_MAX 60000

/* ---------- utvonal: abszolut, '.', '..', '//' feloldasa a vedelem ELOTT ---------- */
static int canon_path(const char *in, char *out, u32 outsz) {
    if (in[0] != '/') return -E_INVAL;                    /* csak abszolut utvonal */
    u32 len = 0;
    out[0] = 0;
    while (*in) {
        while (*in == '/') in++;
        char comp[32]; u32 cl = 0;
        while (*in && *in != '/') {
            if (cl >= sizeof(comp) - 1) return -E_NAMETOOLONG;
            comp[cl++] = *in++;
        }
        comp[cl] = 0;
        if (cl == 0 || (cl == 1 && comp[0] == '.')) continue;
        if (cl == 2 && comp[0] == '.' && comp[1] == '.') {            /* egy szinttel feljebb */
            while (len && out[len - 1] != '/') len--;
            if (len) len--;
            out[len] = 0;
            continue;
        }
        if (len + 1 + cl + 1 > outsz) return -E_NAMETOOLONG;
        out[len++] = '/';
        for (u32 i = 0; i < cl; i++) out[len++] = comp[i];
        out[len] = 0;
    }
    if (len == 0) { out[0] = '/'; out[1] = 0; }
    return 0;
}

static int path_is(const char *c, const char *p) { return streq(c, p) || (startswith(c, p) && c[kstrlen(p)] == '/'); }

static int path_protected(const char *c) {               /* a rendszer fajljai csak olvashatok a programoknak */
    return path_is(c, "/boot") || path_is(c, "/bin") || path_is(c, "/etc");
}

/* ---------- rendszerhivasok ---------- */
static int sys_write(struct process *p, int fd, u32 buf, u32 len) {
    struct proc_fd *e = proc_fd_get(p, fd);
    if (!e || e->kind == FD_CONSOLE_IN) return -E_BADF;
    if (e->kind == FD_FILE && !e->writable) return -E_BADF;
    if (len > SYS_IO_MAX) len = SYS_IO_MAX;               /* reszleges iras, mint a POSIX-ban */
    /* A forrast MINDEN mellekhatas elott ellenorizzuk: hibas pointernel semmi nem kerul kiirasra / a fajlba. */
    if (len && user_range_ok(&p->as, buf, len, 0) != 0) return -E_FAULT;

    char kb[256];
    u32 total = 0;
    while (total < len) {
        u32 chunk = len - total;
        if (chunk > sizeof(kb)) chunk = sizeof(kb);
        if (copy_from_user(kb, &p->as, buf + total, chunk) != 0)
            return total ? (int)total : -E_FAULT;         /* a kernel sosem olvas kozvetlenul felhasznaloi cimet */
        if (e->kind == FD_CONSOLE_OUT) {
            u32 vf = vga_begin();                         /* sor/karakter-kozi taskvaltas ellen */
            for (u32 i = 0; i < chunk; i++) vga_putc(kb[i]);
            vga_end(vf);
            total += chunk;
        } else {
            int w = monfs_write(e->mfd, kb, chunk);
            if (w < 0) return total ? (int)total : w;
            total += (u32)w;
            if ((u32)w < chunk) break;
        }
    }
    return (int)total;
}

static int sys_read(struct process *p, int fd, u32 buf, u32 len) {
    struct proc_fd *e = proc_fd_get(p, fd);
    if (!e || e->kind == FD_CONSOLE_OUT) return -E_BADF;
    if (len > SYS_IO_MAX) len = SYS_IO_MAX;
    if (len == 0) return 0;
    if (e->kind == FD_CONSOLE_IN && len > 128) len = 128;     /* sorbufferelt bemenet: egy hivasban legfeljebb 128 bajt */

    /* A CELTERULETET MINDEN mellekhatas ELOTT ellenorizzuk (irhato-e a teljes [buf, buf+len)): hibas pointernel
       nem fogy el adat a fajlbol (a pozicio nem lep elore), es nem fogyasztunk billentyuket / nincs visszhang. */
    if (user_range_ok(&p->as, buf, len, 1) != 0) return -E_FAULT;

    char kb[256];
    if (e->kind == FD_CONSOLE_IN) {                       /* sorbufferelt bemenet visszhanggal */
        if (!proc_is_foreground(p)) return 0;             /* a hatterfolyamat nem lophatja el a billentyuket */
        u32 n = 0;
        while (n < len) {
            int c = keyboard_getchar_abortable(&p->killed);
            if (c < 0) return -E_INTR;                    /* leallitottak: a hivas vegen kilovodik */
            u32 vf = vga_begin();
            if (c == '\b') { if (n) { n--; vga_putc('\b'); } vga_end(vf); continue; }
            vga_putc((char)c);
            vga_end(vf);
            kb[n++] = (char)c;
            if (c == '\n') break;
        }
        if (copy_to_user(&p->as, buf, kb, n) != 0) return -E_FAULT;
        return (int)n;
    }

    u32 total = 0;
    while (total < len) {
        u32 chunk = len - total;
        if (chunk > sizeof(kb)) chunk = sizeof(kb);
        int r = monfs_read(e->mfd, kb, chunk);
        if (r < 0) return total ? (int)total : r;
        if (r == 0) break;
        if (copy_to_user(&p->as, buf + total, kb, (u32)r) != 0) return total ? (int)total : -E_FAULT;
        total += (u32)r;
        if ((u32)r < chunk) break;
    }
    return (int)total;
}

static int sys_open(struct process *p, u32 upath, u32 flags) {
    char raw[64], path[64];
    int n = strncpy_from_user(raw, &p->as, upath, sizeof(raw));
    if (n < 0) return n;
    if (n == 0) return -E_INVAL;
    int rc = canon_path(raw, path, sizeof(path));
    if (rc) return rc;

    int want_write = (flags & (O_WRITE | O_CREAT)) != 0;
    if (want_write && path_protected(path)) return -E_PERM;

    int has_free_fd = 0;                                  /* elobb a hely: ne hozzunk letre fajlt, ha az fd-tabla tele van */
    for (int i = 3; i < PROC_FDS; i++) if (!proc_fd_get(p, i)) { has_free_fd = 1; break; }
    if (!has_free_fd) return -E_MFILE;

    int mfd = monfs_open(path);
    if (mfd < 0 && (flags & O_CREAT)) {
        if (mfd != -E_NOENT) return mfd;                  /* pl. tul sok nyitott fajl */
        int cr = monfs_create(path, 0);
        if (cr < 0) return cr;
        mfd = monfs_open(path);
        if (mfd < 0) return mfd;
    }
    if (mfd < 0) return mfd;
    int fd = proc_fd_alloc(p, FD_FILE, (u8)want_write, mfd);
    if (fd < 0) { monfs_close(mfd); return fd; }
    return fd;
}

static int sys_close(struct process *p, int fd) {
    if (fd < 3 || !proc_fd_get(p, fd)) return -E_BADF;    /* a konzol fd-ket nem lehet bezarni */
    proc_fd_close(p, fd);
    return 0;
}

/* ---------- grafikus rendszerhivasok (320x200 / 256 szin) ----------
   A grafikus modot csak az eloter folyamat foglalhatja el; a rajzolasi hivasok
   a tulajdonoshoz kottak, igy egy hatterfolyamat nem ronthatja el a kepernyot.
   A tulajdonos kilepesekor a kernel visszaallitja a szoveges konzolt. */
static int video_owner_check(struct process *p) {
    if (video_mode() != VIDEO_MODE_GFX) return -E_INVAL;
    if (video_owner() != p->pid) return -E_PERM;
    return 0;
}

static int sys_video_enter(struct process *p) {
    if (!proc_is_foreground(p)) return -E_PERM;
    if (video_mode() == VIDEO_MODE_GFX)
        return video_owner() == p->pid ? 0 : -E_PERM;
    video_enter();
    video_set_owner(p->pid);
    return 0;
}

static int sys_video_exit(struct process *p) {
    if (video_owner_check(p) != 0) return -E_PERM;
    video_exit();
    return 0;
}

static int sys_video_text(struct process *p, int x, int y, u32 upath, u8 color) {
    char buf[256];
    int n = strncpy_from_user(buf, &p->as, upath, sizeof(buf));
    if (n < 0) return n;
    video_text(x, y, buf, color);
    return 0;
}

u32 syscall_dispatch(struct syscall_regs *r) {
#ifndef MINIOS_HOST
    __asm__ volatile("sti");                              /* a hivas kozben is lehet preempcio */
#endif
    struct process *p = proc_current();
    if (!p) return (u32)-E_NOSYS;                         /* kernel szal nem hivhat rendszerhivast */

    int ret;
    switch (r->eax) {
    case SYS_EXIT:   proc_exit_current((int)r->ebx, EXIT_NORMAL);
    case SYS_WRITE:  ret = sys_write(p, (int)r->ebx, r->ecx, r->edx); break;
    case SYS_READ:   ret = sys_read(p, (int)r->ebx, r->ecx, r->edx); break;
    case SYS_OPEN:   ret = sys_open(p, r->ebx, r->ecx); break;
    case SYS_CLOSE:  ret = sys_close(p, (int)r->ebx); break;
    case SYS_GETPID: ret = (int)p->pid; break;
    case SYS_SLEEP: {
        u32 ms = r->ebx;
        if (ms > SYS_SLEEP_MAX) ms = SYS_SLEEP_MAX;
        task_sleep_ms(ms);
        ret = 0;
        break;
    }
    case SYS_BRK: {
        u32 out = 0;
        int rc = proc_brk(p, r->ebx, &out);
        ret = rc ? rc : (int)out;                         /* a felhasznaloi cimek < 0x80000000: pozitivak */
        break;
    }
    case SYS_YIELD:  task_yield(); ret = 0; break;
    case SYS_UPTIME: ret = (int)pit_uptime_ms(); break;
    case SYS_VIDEO_INFO:  ret = (int)((video_boot_mode() << 16) | (u16)video_mode()); break;
    case SYS_VIDEO_ENTER: ret = sys_video_enter(p); break;
    case SYS_VIDEO_EXIT:  ret = sys_video_exit(p); break;
    case SYS_VIDEO_CLEAR: ret = video_owner_check(p);
                          if (ret == 0) { video_clear((u8)r->ebx); ret = 0; } break;
    case SYS_VIDEO_PIXEL: ret = video_owner_check(p);
                          if (ret == 0) { video_pixel((int)r->ebx, (int)r->ecx, (u8)r->edx); ret = 0; } break;
    case SYS_VIDEO_LINE:  ret = video_owner_check(p);
                          if (ret == 0) { video_line((int)r->ebx, (int)r->ecx,
                                                     (int)r->edx, (int)r->esi, (u8)r->edi); ret = 0; } break;
    case SYS_VIDEO_RECT:  ret = video_owner_check(p);
                          if (ret == 0) { video_rect((int)r->ebx, (int)r->ecx,
                                                     (int)r->edx, (int)r->esi, (u8)r->edi); ret = 0; } break;
    case SYS_VIDEO_TEXT:  ret = video_owner_check(p);
                          if (ret == 0) ret = sys_video_text(p, (int)r->ebx, (int)r->ecx,
                                                             r->edx, (u8)r->esi); break;
    default:         ret = -E_NOSYS; break;
    }

    if (p->killed) proc_exit_current(137, EXIT_KILLED);   /* kilovesi keres a hivas vegen */
    return (u32)ret;
}

void syscall_init(void) {
    idt_set_gate(0x80, syscall_entry_asm, 0xEE);          /* DPL 3: csak ez a kapu hivhato ring 3-bol */
}

MODULE(3, "syscall", "int 0x80 rendszerhivasok", syscall_init);
