#include "kernel/proc.h"
#include "kernel/elf.h"
#include "kernel/kit.h"
#include "kernel/irq.h"
#include "kernel/mem.h"
#include "kernel/monfs.h"
#include "kernel/progs.h"
#include "kernel/loader.h"
#include "kernel/gdt_tss.h"
#include "kernel/panic.h"
#include "drivers/video.h"
#include "lib/kprintf.h"
#include "lib/kstring.h"

extern void *memset(void *d, int c, u32 n);
extern void *memcpy(void *d, const void *s, u32 n);


static struct process procs[MAX_PROCS];
static u32 fg_pid;                                        /* az elopteri (konzolt olvaso) folyamat */

/* ---------- belepes ring 3-ba: iret-keret felepitese ----------
   A TSS.esp0 (a folyamat sajat kernel verme) mar be van allitva (switch hook). Visszater: nem. */
void enter_user(u32 entry, u32 user_esp) __attribute__((noreturn));
__asm__(
    ".pushsection .text\n"
    ".globl enter_user\n"
    "enter_user:\n"
    "    movl 4(%esp), %eax\n"       /* entry */
    "    movl 8(%esp), %ecx\n"       /* felhasznaloi esp */
    "    movw $0x23, %dx\n"
    "    movw %dx, %ds\n"
    "    movw %dx, %es\n"
    "    movw %dx, %fs\n"
    "    movw %dx, %gs\n"
    "    pushl $0x23\n"              /* SS */
    "    pushl %ecx\n"               /* ESP */
    "    pushl $0x202\n"             /* EFLAGS: IF=1, IOPL=0 (a program nem nyulhat I/O portokhoz) */
    "    pushl $0x1B\n"              /* CS */
    "    pushl %eax\n"               /* EIP */
    "    iret\n"
    ".popsection\n"
);

static inline void load_kernel_segments(void) {
    __asm__ volatile("movw $0x10, %%ax; movw %%ax, %%ds; movw %%ax, %%es;"
                     "movw %%ax, %%fs; movw %%ax, %%gs" ::: "ax", "memory");
}

/* ---------- utemezo-horog: cimter (CR3) es kernel verem (TSS.esp0) valtasa ---------- */
static void proc_switch_hook(void *owner, u32 kstack_top) {
    struct process *p = owner;
    /* A TSS.esp0-t MINDEN valtasnal be kell allitani: kernel szalra valtaskor is,
       kulonben a kovetkezo megszakitas az elozo folyamat (esetleg mar felszabaditott)
       kernelvermere tenne keretet. */
    tss_set_kernel_stack(kstack_top);
    if (p && p->state == P_RUNNING && p->as.pd)
        as_switch(&p->as);
    else
        as_switch_kernel();                               /* kernel szalak: a kernel lapkonyvtara */
}

static void proc_init(void) { task_set_switch_hook(proc_switch_hook); }
MODULE(4, "folyamatok", "folyamatkezelo, Ring 3", proc_init);

struct process *proc_current(void) { return (struct process *)task_current_owner(); }
int proc_is_foreground(const struct process *p) { return p && p->pid == fg_pid; }

/* ---------- fajlazonositok ---------- */
int proc_fd_alloc(struct process *p, u8 kind, u8 writable, int mfd) {
    for (int i = 3; i < PROC_FDS; i++) {
        if (p->fd[i].kind == FD_NONE) {
            p->fd[i].kind = kind; p->fd[i].writable = writable; p->fd[i].mfd = mfd;
            return i;
        }
    }
    return -E_MFILE;
}

struct proc_fd *proc_fd_get(struct process *p, int fd) {
    if (fd < 0 || fd >= PROC_FDS || p->fd[fd].kind == FD_NONE) return 0;
    return &p->fd[fd];
}

void proc_fd_close(struct process *p, int fd) {
    struct proc_fd *e = proc_fd_get(p, fd);
    if (!e) return;
    if (e->kind == FD_FILE) monfs_close(e->mfd);
    e->kind = FD_NONE;
}

/* ---------- halom (brk) ---------- */
int proc_brk(struct process *p, u32 want, u32 *out) {
    if (want == 0) { *out = p->brk; return 0; }
    if (want < p->brk_min || want > p->brk_max) return -E_NOMEM;

    u32 old_top = (p->brk + 0xFFFu) & ~0xFFFu;
    u32 new_top = (want + 0xFFFu) & ~0xFFFu;
    u32 top = old_top;
    while (top < new_top) {
        if (as_map_new(&p->as, top, 1) != 0) {            /* nincs eleg memoria: visszagorditas */
            while (top > old_top) { top -= 4096; as_unmap_free(&p->as, top); }
            return -E_NOMEM;
        }
        top += 4096;
    }
    while (top > new_top) { top -= 4096; as_unmap_free(&p->as, top); }
    p->brk = want;
    *out = want;
    return 0;
}

/* ---------- inditas ---------- */
static int build_stack(struct process *p, int argc, char **argv) {
    u32 page_va = USER_TOP - 4096, pa;
    if (as_phys_any(&p->as, page_va, &pa) != 0) return -E_FAULT;
    u8 *page = (u8 *)(unsigned long)(pa & ~0xFFFu);       /* a kernel az identitas-terkepen irja */

    u32 sp = USER_TOP, uptr[PROC_MAX_ARGS];
    for (int i = argc - 1; i >= 0; i--) {
        u32 len = kstrlen(argv[i]) + 1;
        sp -= len;
        memcpy(page + (sp - page_va), argv[i], len);
        uptr[i] = sp;
    }
    sp &= ~15u;
    sp -= 4; *(u32 *)(page + (sp - page_va)) = 0;                         /* argv[argc] = NULL */
    for (int i = argc - 1; i >= 0; i--) { sp -= 4; *(u32 *)(page + (sp - page_va)) = uptr[i]; }
    sp -= 4; *(u32 *)(page + (sp - page_va)) = (u32)argc;                  /* argc */
    p->user_esp = sp;
    return 0;
}

static void proc_task_entry(void *arg) {
    struct process *p = arg;
    enter_user(p->entry, p->user_esp);
}

static int alloc_slot(void) {                             /* irq_lock alatt hivando */
    for (int i = 0; i < MAX_PROCS; i++)
        if (procs[i].state == P_FREE) return i;
    /* P_ZOMBIE slotot NEM adunk ki ujra itt: a zombit a proc_wait() szabaditja fel,
       igy a kilepesi kod (p->ex) nem veszhet el, es nem irhatja fel egy uj folyamat. */
    return -1;
}

int proc_spawn_image(const char *name, const u8 *img, u32 size, int argc, char **argv, int fg) {
    if (argc < 0 || argc > PROC_MAX_ARGS) return -E_INVAL;
    u32 total = 0;
    for (int i = 0; i < argc; i++) total += kstrlen(argv[i]) + 1;
    if (total > PROC_ARGS_BYTES) return -E_INVAL;

    u32 fl = irq_lock();
    int slot = alloc_slot();
    if (slot < 0) { irq_unlock(fl); return -E_NOMEM; }
    struct process *p = &procs[slot];
    memset(p, 0, sizeof(*p));
    p->state = P_NEW;                                     /* lefoglalva, de meg nem utemezheto */
    irq_unlock(fl);

    int i = 0;
    for (; name[i] && i < 15; i++) p->name[i] = name[i];
    p->name[i] = 0;

    int rc = as_create(&p->as);
    if (rc) goto fail;

    u32 end = 0;
    rc = elf_load(&p->as, img, size, &p->entry, &end);
    if (rc) goto fail;

    u32 stack_bottom = USER_TOP - PROC_STACK_PAGES * 4096;
    for (u32 va = stack_bottom; va < USER_TOP; va += 4096) {
        rc = as_map_new(&p->as, va, 1);
        if (rc) goto fail;
    }
    p->brk_min = p->brk = end;
    p->brk_max = end + PROC_HEAP_PAGES * 4096;
    if (p->brk_max > stack_bottom - 4096) p->brk_max = stack_bottom - 4096;   /* vedolap a verem alatt */

    rc = build_stack(p, argc, argv);
    if (rc) goto fail;

    p->fd[0].kind = FD_CONSOLE_IN;
    p->fd[1].kind = FD_CONSOLE_OUT;
    p->fd[2].kind = FD_CONSOLE_OUT;
    p->exit_wq.nev = "kilepes";
    p->detached = fg ? 0 : 1;

    fl = irq_lock();
    p->state = P_RUNNING;
    int pid = task_create_owned(p->name, proc_task_entry, p, p);   /* a feladat a folyamat sajat kernel vermet kapja */
    if (pid < 0) { p->state = P_NEW; irq_unlock(fl); rc = -E_NOMEM; goto fail; }
    p->pid = (u32)pid;
    if (fg) fg_pid = (u32)pid;
    irq_unlock(fl);
    return pid;

fail:
    as_destroy(&p->as);
    p->state = P_FREE;
    return rc;
}

static const char *base_name(const char *path) {
    const char *b = path;
    for (const char *c = path; *c; c++) if (*c == '/') b = c + 1;
    return b;
}

int proc_spawn_path(const char *name, int argc, char **argv, int fg) {
    char path[64];
    int rc = loader_resolve(name, path, sizeof(path));
    if (rc == 0) {
        u8 *buf; u32 got;
        rc = loader_read_file(path, LOADER_MAX_FILE, &buf, &got);
        if (rc == 0) {
            rc = proc_spawn_image(base_name(path), buf, got, argc, argv, fg);
            kfree(buf);
            return rc;
        }
        if (rc != -E_NOENT) return rc;                     /* pl. tul nagy fajl */
    }
    const struct builtin_prog *b = progs_find(base_name(name));   /* beagyazott tartalek */
    if (b) return proc_spawn_image(b->name, b->start, (u32)(b->end - b->start), argc, argv, fg);
    return rc ? rc : -E_NOENT;
}

/* ---------- kilepes, hiba, leallitas ---------- */
void proc_exit_current(int code, int reason) {
    struct process *p = proc_current();
    if (!p) task_exit();
    video_release_current();                              /* ha ez a folyamat birtokolta a grafikat, allitsuk vissza */
    load_kernel_segments();                               /* ne maradjon felhasznaloi szegmens a kernel szalban */

    u32 fl = irq_lock();
    for (int i = 0; i < PROC_FDS; i++) proc_fd_close(p, i);
    p->ex.code = code;
    p->ex.reason = reason;
    as_destroy(&p->as);                                   /* a kernelre kapcsol, majd felszabadit mindent */
    if (fg_pid == p->pid) fg_pid = 0;
    if (p->detached) {
        p->pid = 0;
        p->state = P_FREE;                                /* hatterfolyamat: nincs, aki bevárja */
    } else {
        p->state = P_ZOMBIE;
        task_wake(&p->exit_wq);
    }
    task_mark_dead_current();                             /* mar nem utemezheto, owner = 0 */
    irq_unlock(fl);
    task_exit();                                          /* a kernel verem a reap()-nel szabadul fel */
}

void proc_fault(u32 vec, int has_err, u32 err, u32 eip, u32 cr2) {
    struct process *p = proc_current();
    if (!p) return;                                       /* kernel szal hibaja: marad a kernel panic */
    p->ex.vec = vec; p->ex.eip = eip; p->ex.addr = cr2;
    video_release_current();                              /* elobb vissza szoveges modba, hogy a hibaadatok latszodjanak */
    kprintf("\n");
    panic_print_fault(p->name, p->pid, vec, has_err, err, eip, cr2);
    proc_exit_current(128 + (int)vec, EXIT_FAULT);
}

void proc_tick(u32 cs) {                                  /* IRQ0-bol, IF = 0 */
    struct process *p = proc_current();
    if (p && (cs & 3) == 3 && p->killed) proc_exit_current(137, EXIT_KILLED);
}

int proc_kill(u32 pid) {
    u32 fl = irq_lock();
    int found = 0;
    for (int i = 0; i < MAX_PROCS; i++) {
        struct process *p = &procs[i];
        if (p->state == P_RUNNING && p->pid == pid) { p->killed = 1; found = 1; }
    }
    irq_unlock(fl);
    if (found) task_poke(pid);                            /* az alvo / billentyure varo folyamat is ebredjen */
    return found ? 0 : -1;
}

void proc_sigint(void) {
    u32 pid = fg_pid;
    if (pid) proc_kill(pid);
}

int proc_wait(u32 pid, struct proc_exit *out) {
    for (;;) {
        u32 fl = irq_lock();
        struct process *p = 0;
        for (int i = 0; i < MAX_PROCS; i++)
            if ((procs[i].state == P_RUNNING || procs[i].state == P_ZOMBIE) && procs[i].pid == pid)
                p = &procs[i];
        if (!p || (p->state == P_RUNNING && p->detached)) { irq_unlock(fl); return -E_INVAL; }
        if (p->state == P_ZOMBIE) {
            if (out) *out = p->ex;
            p->pid = 0;
            p->state = P_FREE;
            irq_unlock(fl);
            return 0;
        }
        task_wait(&p->exit_wq);                           /* ellenorzes + elalvas egyben */
        irq_unlock(fl);
    }
}

void proc_dump(void) {
    kprintf("  %-4s %-12s %-9s %-6s %s\n", "PID", "NEV", "ALLAPOT", "LAPOK", "KILEPES");
    int n = 0;
    for (int i = 0; i < MAX_PROCS; i++) {
        struct process *p = &procs[i];
        if (p->state != P_RUNNING && p->state != P_ZOMBIE) continue;
        n++;
        if (p->state == P_RUNNING) {
            kprintf("  %-4u %-12s %-9s %-6u%s\n", p->pid, p->name, "fut", p->as.pages,
                    p->pid == fg_pid ? "  (elopter)" : (p->detached ? "  (hatter)" : ""));
        } else {
            kprintf("  %-4u %-12s %-9s %-6u kod %d", p->pid, p->name, "zombi", p->as.pages, p->ex.code);
            if (p->ex.reason == EXIT_FAULT)
                kprintf(" (%s)", panic_fault_short(p->ex.vec, p->ex.addr));
            else if (p->ex.reason == EXIT_KILLED)
                kprintf(" (leallitva)");
            kprintf("\n");
        }
    }
    if (!n) kprintf("  (nincs futo folyamat)\n");
}
