/* Gazdagepes teszt: sajat program betoltese a lemezkepbol (keresesi ut, beolvasas, ELF-ellenorzes, autostart). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "tools/hoststub.h"
#include "kernel/monfs.h"
#include "kernel/loader.h"
#include "kernel/elf.h"
#include "kernel/aspace.h"
#include "kernel/pmm.h"
#include "kernel/vmm.h"

#define PHYS_BASE 0x30000000u
#define NFRAMES   2048
static unsigned char used[NFRAMES];
static int live = 0;
u32 pmm_alloc(void) { for (int i = 1; i < NFRAMES; i++) if (!used[i]) { used[i] = 1; live++; return PHYS_BASE + i * 4096; } return 0; }
int pmm_free(u32 pa) { used[(pa - PHYS_BASE) / 4096] = 0; live--; return 0; }
static u32 kpd; u32 vmm_kernel_pd(void) { return kpd; }

static int fails = 0;
#define EXPECT(c, ...) do { if (!(c)) { printf("HIBA (sor %d): ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static char captured[16][100]; static int ncap = 0;
static void collect(char *line) { if (ncap < 16) strcpy(captured[ncap++], line); }

static int try_load(const char *path, const char **why) {
    u8 *buf; u32 n;
    int rc = loader_read_file(path, LOADER_MAX_FILE, &buf, &n);
    if (rc) { *why = "olvasasi hiba"; return rc; }
    struct aspace as; as_create(&as);
    u32 entry, end;
    rc = elf_load(&as, buf, n, &entry, &end);
    *why = elf_error();
    as_destroy(&as); free(buf);
    return rc;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "hasznalat: t_loader <kep>\n"); return 2; }
    void *m = mmap((void *)PHYS_BASE, NFRAMES * 4096, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (m == MAP_FAILED) { perror("mmap"); return 2; }
    kpd = pmm_alloc(); memset((void *)(unsigned long)kpd, 0, 4096);
    if (hs_open_image(argv[1], 0, 0) != 0 || monfs_mount() != 0) { printf("a kep nem nyithato\n"); return 2; }
    int base_live = live;
    char path[64];

    /* ---- keresesi ut ---- */
    EXPECT(loader_resolve("koszon", path, sizeof path) == 0 && !strcmp(path, "/app/koszon"), "/app/koszon, kaptam: %s", path);
    EXPECT(loader_resolve("hello", path, sizeof path) == 0 && !strcmp(path, "/bin/hello"), "a /bin elsobbseget elvez (hello): %s", path);
    EXPECT(loader_resolve("/app/hello", path, sizeof path) == 0 && !strcmp(path, "/app/hello"), "kifejezett utvonal valtozatlan");
    EXPECT(loader_resolve("root.elf", path, sizeof path) == 0 && !strcmp(path, "/root.elf"), "a gyokerben is keres: %s", path);
    EXPECT(loader_resolve("notelf", path, sizeof path) == -E_NOENT, "nem ELF fajlt kihagy (keresesi uton)");
    EXPECT(loader_resolve("app", path, sizeof path) == -E_NOENT, "konyvtarat nem futtat");
    EXPECT(loader_resolve("nincsilyen", path, sizeof path) == -E_NOENT, "nem letezo program");
    EXPECT(loader_resolve("", path, sizeof path) == -E_INVAL, "ures nev");
    EXPECT(loader_resolve("a-nagyon-hosszu-programnev-a-nagyon-hosszu-programnev", path, 20) != 0, "tul hosszu utvonal nem csordul tul");

    /* ---- egesz fajl beolvasasa, meretkorlat ---- */
    u8 *buf; u32 n;
    EXPECT(loader_read_file("/app/szoszam", LOADER_MAX_FILE, &buf, &n) == 0 && n > 100 && buf[0] == 0x7F, "beolvasas");
    free(buf);
    EXPECT(loader_read_file("/app/szoszam", 200, &buf, &n) == -E_NOMEM, "a korlatnal nagyobb fajl elutasitva");
    EXPECT(loader_read_file("/nincs/fajl", 1000, &buf, &n) == -E_NOENT, "hianyzo fajl");

    /* ---- a lemezrol betoltott program tenyleg betoltheto ---- */
    const char *why;
    EXPECT(try_load("/app/szoszam", &why) == 0, "szoszam ELF betoltese: %s", why);
    EXPECT(try_load("/app/koszon", &why) == 0, "koszon ELF betoltese: %s", why);

    /* ---- hibas / nem megfelelo programok: pontos ok ---- */
    struct { const char *path, *kulcs; } bad[] = {
        { "/bad/szoveg",  "nem ELF" },
        { "/bad/x64",     "32 bites" },
        { "/bad/pie32",   "statikus" },
        { "/bad/low",     "fenntartott" },
        { "/bad/trunc",   "csonka" },
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int rc = try_load(bad[i].path, &why);
        EXPECT(rc != 0, "%s: hibas program nem toltheto be", bad[i].path);
        EXPECT(strstr(why, bad[i].kulcs) != 0, "%s: az ok szovege nem tartalmazza '%s'-t: \"%s\"", bad[i].path, bad[i].kulcs, why);
    }
    EXPECT(live == base_live, "betoltesi hibak utan nincs szivargo lapkeret (%d)", live - base_live);

    /* ---- autostart szkript ---- */
    const char *scr = "# megjegyzes\n\n  futtat /app/koszon Anna  \r\nhatter /app/szoszam /x.txt\n   \n#masik\nsugo\nugyanez_egy_nagyon_hosszu_sor_ugyanez_egy_nagyon_hosszu_sor_ugyanez_egy_nagyon_hosszu_sor_ugyanez_egy_nagyon_hosszu_sor_vege";
    int cnt = script_run((const u8 *)scr, strlen(scr), collect);
    EXPECT(cnt == 4 && ncap == 4, "szkript: 4 vegrehajtott sor, kaptam %d", cnt);
    EXPECT(!strcmp(captured[0], "futtat /app/koszon Anna"), "szkript 1. sor tisztitva: [%s]", captured[0]);
    EXPECT(!strcmp(captured[1], "hatter /app/szoszam /x.txt") && !strcmp(captured[2], "sugo"), "szkript tovabbi sorai");
    EXPECT(strlen(captured[3]) == 95, "a hosszu sor levagva a puffer meretere (%zu)", strlen(captured[3]));
    ncap = 0; EXPECT(script_run((const u8 *)"", 0, collect) == 0 && script_run((const u8 *)"\n\n#x\n", 5, collect) == 0, "ures / csak megjegyzes szkript");
    u8 *as_buf; u32 as_n;
    EXPECT(loader_read_file("/etc/autostart", 4096, &as_buf, &as_n) == 0, "az /etc/autostart beolvashato a lemezrol");
    ncap = 0; script_run(as_buf, as_n, collect); free(as_buf);
    EXPECT(ncap == 2 && !strncmp(captured[0], "futtat /app/koszon", 18), "az /etc/autostart tartalma: %d sor", ncap);

    printf(fails ? "program-betoltes lemezrol: %d HIBA\n" : "program-betoltes lemezrol: minden teszt rendben\n", fails);
    return fails != 0;
}
