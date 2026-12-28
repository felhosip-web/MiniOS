#include "kernel/kit.h"
#include "kernel/monfs.h"
#include "kernel/monfsck.h"
#include "lib/kerrno.h"
#include "lib/kprintf.h"
#include "lib/kstring.h"

static void cmd_fsinfo(const char *arg) {
    (void)arg;
    monfs_info();
}
COMMAND("fsinfo", "", "MO_NFS allapot es elrendezes", cmd_fsinfo);

static void cmd_mkfs(const char *arg) {
    (void)arg;
    if (monfs_format(32, 8) == 0) kprintf("MO_NFS formazva es csatolva.\n");
    else kprintf("Hiba a formazasnal.\n");
}
COMMAND("formaz|mkfs", "", "MO_NFS blokktar formazasa", cmd_mkfs);

static void cmd_mkdir(const char *arg) {
    if (!*arg) { kprintf("Hasznalat: mkdir <utvonal>\n"); return; }
    int r = monfs_mkdir(arg);
    if (r >= 0) kprintf("Konyvtar letrehozva: %s\n", arg);
    else kprintf("Nem hozhato letre a konyvtar: %s (%s)\n", arg, errno_text(r));
}
COMMAND("konyvtar|mkdir", "<utvonal>", "Uj konyvtar letrehozasa", cmd_mkdir);

static void cmd_ls(const char *arg) {
    const char *path = (*arg) ? arg : "/";
    int fd = monfs_open(path);
    if (fd < 0) { kprintf("Nem olvashato: %s (%s)\n", path, errno_text(fd)); return; }

    struct monfs_dirent e;
    char name[MONFS_NAME_MAX + 1];
    int n;
    while ((n = monfs_readdir(fd, &e)) > 0) {
        u32 len = e.name_len < MONFS_NAME_MAX ? e.name_len : MONFS_NAME_MAX;
        for (u32 i = 0; i < len; i++) name[i] = e.name[i];
        name[len] = 0;
        kprintf("  %-30s  [%s, inode %u]\n",
                name, e.type == MONFS_TYPE_DIR ? "DIR " : "FILE", e.inode);
    }
    if (n < 0) kprintf("Hiba a konyvtar bejarasakor.\n");
    monfs_close(fd);
}
COMMAND("ls", "[utvonal]", "Konyvtar tartalma", cmd_ls);

static void cmd_ir(const char *arg) {
    char path[128];
    int i = 0;
    while (*arg && *arg != ' ' && i < (int)sizeof(path) - 1) path[i++] = *arg++;
    path[i] = 0;
    while (*arg == ' ') arg++;
    if (!path[0]) { kprintf("Hasznalat: ir <utvonal> <szoveg>\n"); return; }

    /* Feluliras: a regi, hosszabb tartalom ne maradjon a fajl vegen. */
    int old = monfs_open(path);
    if (old >= 0) monfs_close(old);
    if (old >= 0) {
        int ur = monfs_unlink(path);
        if (ur < 0) { kprintf("Nem irhato felul: %s (%s)\n", path, errno_text(ur)); return; }
    }
    int cr = monfs_create(path, MONFS_TYPE_FILE);
    if (cr < 0) { kprintf("Nem hozhato letre: %s (%s)\n", path, errno_text(cr)); return; }
    int fd = monfs_open(path);
    if (fd < 0) { kprintf("Megnyitasi hiba: %s (%s)\n", path, errno_text(fd)); return; }

    u32 len = 0;
    while (arg[len]) len++;
    int w = monfs_write(fd, arg, len);
    monfs_close(fd);
    if (w < 0) kprintf("Iras hiba: %s (%s)\n", path, errno_text(w));
    else kprintf("Kiirva: %d bajt (%s)\n", w, path);
}
COMMAND("ir|write", "<utvonal> <szoveg>", "Fajl letrehozasa es irasa", cmd_ir);

static void cmd_olvas(const char *arg) {
    if (!*arg) { kprintf("Hasznalat: olvas <utvonal>\n"); return; }
    int fd = monfs_open(arg);
    if (fd < 0) { kprintf("Nem olvashato: %s (%s)\n", arg, errno_text(fd)); return; }

    char buf[256];
    int r = monfs_read(fd, buf, sizeof(buf) - 1);
    monfs_close(fd);
    if (r < 0) { kprintf("Olvasasi hiba: %s (%s)\n", arg, errno_text(r)); return; }
    buf[r] = 0;
    kprintf("%s\n", buf);
}
COMMAND("olvas|cat", "<utvonal>", "Fajl tartalmanak kiirasa", cmd_olvas);

static void cmd_rm(const char *arg) {
    if (!*arg) { kprintf("Hasznalat: rm <utvonal>\n"); return; }
    int r = monfs_unlink(arg);
    if (r == 0) kprintf("Torolve: %s\n", arg);
    else kprintf("Nem sikerult torolni: %s (%s)\n", arg, errno_text(r));
}
COMMAND("torles|rm", "<utvonal>", "Fajl vagy ures konyvtar torlese", cmd_rm);

static void cmd_jreplay(const char *arg) {
    (void)arg;
    int r = monfs_journal_replay();
    if (r < 0) kprintf("Journal replay hiba.\n");
    else kprintf("Journal replay kesz: %d rekord visszajatszva.\n", r);
}
COMMAND("naplo_visszajatszas|jreplay", "", "Journal rekordok visszajatszasa", cmd_jreplay);

static void cmd_fsck(const char *arg) {
    int mode = FSCK_CHECK, journal = 0, selftest = 0;
    char w1[16] = "", w2[16] = "";
    u32 i = 0, j = 0;
    while (arg[i] == ' ') i++;
    while (arg[i] && arg[i] != ' ' && j < 15) w1[j++] = arg[i++];
    w1[j] = 0; j = 0;
    while (arg[i] == ' ') i++;
    while (arg[i] && arg[i] != ' ' && j < 15) w2[j++] = arg[i++];
    w2[j] = 0;

    const char *m = w1;
    if (streq(w1, "naplo")) { journal = 1; m = w2; if (streq(w2, "teszt")) { selftest = 1; m = ""; } }
    if (streq(m, "javit") || streq(m, "interaktiv") || streq(m, "-i"))      mode = FSCK_ASK;
    else if (streq(m, "auto") || streq(m, "-y"))                            mode = FSCK_AUTO;
    else if (*m && !streq(m, "ellenorzes") && !streq(m, "-n")) {
        kprintf("Hasznalat: fsck [naplo] [javit | auto | teszt]\n");
        kprintf("  (nincs arg)    teljes ellenorzes (fa, inode-ok, bitterkep, naplo): hibak + javitasi lehetosegek\n");
        kprintf("  javit          interaktiv: hibankent te valasztod ki a javitast\n");
        kprintf("  auto           az ajanlott javitasok automatikus elvegzese\n");
        kprintf("  naplo          csak a naplo (journal) ellenorzese; 'naplo javit' / 'naplo auto' javit\n");
        kprintf("  naplo teszt    eles proba-tranzakcio: vegigjatssza a write-ahead naplozast a lemezen\n");
        return;
    }
    if (selftest) { monfsck_journal_selftest(); return; }
    monfsck_run(mode | (journal ? FSCK_JOURNAL_ONLY : 0), 0);
}
COMMAND("ellenorzes|fsck", "[naplo] [javit|auto]", "MO_NFS ellenorzes (fa + naplo), hibak jelzese es javitasa", cmd_fsck);
