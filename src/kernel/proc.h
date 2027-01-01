#ifndef PROC_H
#define PROC_H
#include "kernel/types.h"
#include "kernel/aspace.h"
#include "kernel/task.h"

#define MAX_PROCS        8
#define PROC_STACK_PAGES 4                 /* felhasznaloi verem: 16 KB, alatta vedolap (nincs lekepezve) */
#define PROC_HEAP_PAGES  64                /* brk-val novelheto halom: legfeljebb 256 KB */
#define PROC_FDS         8
#define PROC_MAX_ARGS    8
#define PROC_ARGS_BYTES  512

enum { P_FREE = 0, P_NEW, P_RUNNING, P_ZOMBIE };
enum { EXIT_NORMAL = 0, EXIT_FAULT, EXIT_KILLED };
enum { FD_NONE = 0, FD_CONSOLE_IN, FD_CONSOLE_OUT, FD_FILE };

struct proc_fd   { u8 kind; u8 writable; int mfd; };      /* mfd: a MonFS fajlazonosito (csak a kernel latja) */
struct proc_exit { int code; int reason; u32 vec, eip, addr; };

struct process {
    u8   state;
    u8   detached;                         /* 1 = senki nem varja be (hatter): kilepeskor automatikusan felszabadul */
    u32  pid;                              /* = a feladat (task) PID-je */
    char name[16];
    struct aspace as;                      /* sajat virtualis cimter */
    u32  entry, user_esp;
    u32  brk, brk_min, brk_max;
    volatile int killed;                   /* leallitasi keres (Ctrl+C, kill) */
    struct proc_exit ex;
    struct waitq exit_wq;
    struct proc_fd fd[PROC_FDS];
};

int  proc_spawn_image(const char *name, const u8 *img, u32 size, int argc, char **argv, int foreground);
int  proc_spawn_path(const char *name, int argc, char **argv, int foreground);   /* PID vagy -hibakod */
int  proc_wait(u32 pid, struct proc_exit *out);          /* 0, vagy -E_INVAL, ha nincs ilyen */
int  proc_kill(u32 pid);                                  /* 0, ha folyamat volt */
void proc_sigint(void);                                   /* Ctrl+C: az elopteri folyamat leallitasa */
struct process *proc_current(void);
int  proc_is_foreground(const struct process *p);
void proc_tick(u32 cs);                                   /* az IRQ0-bol: a leallitando folyamat kilovese */
void proc_fault(u32 vec, int has_err, u32 err, u32 eip, u32 cr2); /* kivetelkezelobol; ha van folyamat, nem ter vissza */
void proc_exit_current(int code, int reason) __attribute__((noreturn));
int  proc_brk(struct process *p, u32 want, u32 *out);
int  proc_fd_alloc(struct process *p, u8 kind, u8 writable, int mfd);   /* fd >= 3 vagy -E_MFILE */
struct proc_fd *proc_fd_get(struct process *p, int fd);
void proc_fd_close(struct process *p, int fd);
void proc_dump(void);
#endif
