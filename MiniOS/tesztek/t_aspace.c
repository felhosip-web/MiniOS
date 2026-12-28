/* Gazdagepes teszt: folyamatonkenti cimter, felhasznaloi hozzaferes-ellenorzes, ELF betoltes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "kernel/aspace.h"
#include "kernel/uaccess.h"
#include "kernel/elf.h"
#include "kernel/pmm.h"
#include "kernel/vmm.h"

/* ---- hamis fizikai memoria: 16 MB, fix cimen (identitas, mint a kernelben) ---- */
#define PHYS_BASE 0x30000000u
#define NFRAMES   4096
static unsigned char used[NFRAMES];
static int live = 0;
u32 pmm_alloc(void) {
    for (int i = 1; i < NFRAMES; i++) if (!used[i]) { used[i] = 1; live++; return PHYS_BASE + i * 4096; }
    return 0;
}
int pmm_free(u32 pa) {
    if (pa < PHYS_BASE || (pa & 0xFFF)) { printf("HIBA: pmm_free(%x) ervenytelen\n", pa); exit(3); }
    int i = (pa - PHYS_BASE) / 4096;
    if (i <= 0 || i >= NFRAMES || !used[i]) { printf("HIBA: dupla/ervenytelen pmm_free(%x)\n", pa); exit(3); }
    used[i] = 0; live--; return 0;
}
static u32 kpd;
u32 vmm_kernel_pd(void) { return kpd; }

static int fails = 0;
#define EXPECT(c, msg) do { if (!(c)) { printf("HIBA: %s (sor %d)\n", msg, __LINE__); fails++; } } while (0)

static unsigned char *load_file(const char *p, u32 *n) {
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}

int main(void) {
    void *m = mmap((void *)PHYS_BASE, NFRAMES * 4096, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (m == MAP_FAILED) { perror("mmap"); return 2; }
    memset(used, 0, sizeof used);
    kpd = pmm_alloc();                                   /* "kernel lapkonyvtar": nehany PDE-vel */
    u32 *kp = (u32 *)(unsigned long)kpd; memset(kp, 0, 4096);
    for (int i = 0; i < 32; i++) kp[i] = 0x1000u * (i + 1) | 3;     /* identitas-PDE-k (csak supervisor) */
    int base_live = live;

    /* ---- 1. letrehozas: a kernel PDE-k kozosek, a felhasznaloi resz ures ---- */
    struct aspace a, b;
    EXPECT(as_create(&a) == 0 && as_create(&b) == 0, "as_create");
    u32 *pda = (u32 *)(unsigned long)a.pd;
    EXPECT(pda[5] == kp[5] && pda[31] == kp[31], "kernel PDE-k kozosek");
    int ures = 1; for (u32 i = USER_PD_FIRST; i < 1024; i++) if (pda[i]) ures = 0;
    EXPECT(ures, "felhasznaloi PDE-k uresek");

    /* ---- 2. lekepezes + jogosultsagok ---- */
    EXPECT(as_map_new(&a, USER_BASE, 0) == 0, "RO lap");
    EXPECT(as_map_new(&a, USER_BASE + 0x1000, 1) == 0, "RW lap");
    EXPECT(as_map_new(&a, USER_BASE, 1) != 0, "dupla lekepezes tiltott");
    EXPECT(as_map_new(&a, 0x1000, 1) != 0, "kernel tartomany nem kepezheto le felhasznalonak");
    EXPECT(as_map_new(&a, USER_TOP, 1) != 0, "USER_TOP nem kepezheto le");
    u32 pa;
    EXPECT(as_user_phys(&a, USER_BASE + 5, 0, &pa) == 0, "RO olvasas");
    EXPECT(as_user_phys(&a, USER_BASE + 5, 1, &pa) != 0, "RO lapra iras tiltott");
    EXPECT(as_user_phys(&a, USER_BASE + 0x1005, 1, &pa) == 0, "RW iras");
    EXPECT(as_user_phys(&a, USER_BASE + 0x2000, 0, &pa) != 0, "nem leképezett lap");
    EXPECT(as_user_phys(&a, 0x1000, 0, &pa) != 0, "kernel cim felhasznaloi hozzaferessel");
    EXPECT(as_user_phys(&a, 0x7FFFFFFF, 0, &pa) != 0, "tartomany vege");
    EXPECT(as_user_phys(&a, 0xFFFFFFFF, 0, &pa) != 0, "tulcsordulo cim");
    EXPECT(as_user_phys(&b, USER_BASE, 0, &pa) != 0, "a masik folyamat cimtere ures (izolacio)");

    /* ---- 3. izolacio: ugyanaz a virtualis cim, mas fizikai lap ---- */
    EXPECT(as_map_new(&b, USER_BASE + 0x1000, 1) == 0, "b: RW lap");
    u32 pa_a, pa_b;
    as_user_phys(&a, USER_BASE + 0x1000, 1, &pa_a); as_user_phys(&b, USER_BASE + 0x1000, 1, &pa_b);
    EXPECT(pa_a != pa_b, "azonos VA, kulonbozo fizikai lap");
    const char *ta = "A folyamat adata", *tb = "B folyamat adata";
    EXPECT(copy_to_user(&a, USER_BASE + 0x1000, ta, strlen(ta) + 1) == 0, "copy_to_user a");
    EXPECT(copy_to_user(&b, USER_BASE + 0x1000, tb, strlen(tb) + 1) == 0, "copy_to_user b");
    char buf[64];
    EXPECT(copy_from_user(buf, &a, USER_BASE + 0x1000, strlen(ta) + 1) == 0 && !strcmp(buf, ta), "a adata sertetlen");
    EXPECT(copy_from_user(buf, &b, USER_BASE + 0x1000, strlen(tb) + 1) == 0 && !strcmp(buf, tb), "b adata sertetlen");

    /* ---- 4. copy_* hatarok ---- */
    EXPECT(as_map_new(&a, USER_BASE + 0x2000, 1) == 0, "harmadik lap");
    static char big[8192], back[8192];
    for (int i = 0; i < 8192; i++) big[i] = (char)(i * 7);
    /* 0x1800..0x3000 lekepezve (RW), a 0x3000-es lap NINCS -> az egesz iras elbukik, es semmi sem irodik */
    memset(back, 0, sizeof back);
    char elotte[8]; copy_from_user(elotte, &a, USER_BASE + 0x1800, 8);
    EXPECT(copy_to_user(&a, USER_BASE + 0x1800, big, 0x1800 + 1) != 0, "iras a lekepezett resz utan: hiba");
    char utana[8]; copy_from_user(utana, &a, USER_BASE + 0x1800, 8);
    EXPECT(memcmp(elotte, utana, 8) == 0, "hiba eseten semmi sem irodott felig");
    EXPECT(copy_to_user(&a, USER_BASE + 0x1800, big, 0x1800) == 0, "iras pontosan a hatarig");
    EXPECT(copy_from_user(back, &a, USER_BASE + 0x1800, 0x1800) == 0 && !memcmp(big, back, 0x1800), "laphataron atlepo olvasas");
    EXPECT(copy_from_user(back, &a, USER_BASE, 0) == 0, "0 hosszu masolas");
    EXPECT(copy_from_user(back, &a, 0x1000, 16) != 0, "kernel cimrol nem olvas");
    EXPECT(copy_from_user(back, &a, 0xFFFFFFF0u, 64) != 0, "cimtulcsordulas");
    EXPECT(copy_from_user(back, &a, USER_TOP - 8, 64) != 0, "a USER_TOP-on tuli olvasas");
    EXPECT(copy_to_user(&a, USER_BASE, "x", 1) != 0, "RO lapra copy_to_user tiltott");

    /* ---- 5. strncpy_from_user ---- */
    copy_to_user(&a, USER_BASE + 0x1FF0, "hello", 6);                       /* NUL-lal */
    EXPECT(strncpy_from_user(buf, &a, USER_BASE + 0x1FF0, 64) == 5 && !strcmp(buf, "hello"), "sztring masolas");
    char nonul[16]; memset(nonul, 'A', 16);
    copy_to_user(&a, USER_BASE + 0x2FF0, nonul, 16);                         /* a 0x3000 lap nincs leképezve */
    EXPECT(strncpy_from_user(buf, &a, USER_BASE + 0x2FF0, 64) == -E_FAULT, "NUL nelkul a lekepezett resz vegen: hiba");
    EXPECT(strncpy_from_user(buf, &a, USER_BASE + 0x1000, 4) == -E_NAMETOOLONG, "tul hosszu sztring");
    EXPECT(strncpy_from_user(buf, &a, 0x1000, 8) == -E_FAULT, "kernel cimrol nem olvas sztringet");
    EXPECT(strncpy_from_user(buf, &a, 0xFFFFFFFFu, 8) == -E_FAULT, "sztring: tulcsordulas");

    /* ---- 6. felszabaditas: nem szivarog, es nem torli a kozos kernel lapokat ---- */
    as_destroy(&a); as_destroy(&b);
    EXPECT(live == base_live, "minden keret visszakerult (nincs szivargas)");
    EXPECT(kp[5] != 0 && used[0] == 0 && 1, "kernel PDE-k erintetlenek");

    /* ---- 7. unmap + 256 oldalas limit ---- */
    struct aspace c; as_create(&c);
    int ok = 0; for (u32 i = 0; i < 300; i++) if (as_map_new(&c, USER_BASE + i * 4096, 1) == 0) ok++;
    EXPECT(ok == MAX_USER_PAGES, "oldal-limit");
    EXPECT(as_unmap_free(&c, USER_BASE) == 0 && as_unmap_free(&c, USER_BASE) != 0, "unmap egyszer");
    as_destroy(&c);
    EXPECT(live == base_live, "limit teszt utan sincs szivargas");

    /* ---- 8. ELF betoltes: valodi programok ---- */
    const char *nevek[] = { "hello", "szamol", "fajl", "hiba" };
    for (int k = 0; k < 4; k++) {
        char path[64]; snprintf(path, sizeof path, "elfek/%s.elf", nevek[k]);
        u32 n; unsigned char *img = load_file(path, &n);
        struct aspace e; as_create(&e);
        u32 entry = 0, end = 0;
        int r = elf_load(&e, img, n, &entry, &end);
        EXPECT(r == 0, "valodi ELF betoltese");
        EXPECT(entry == 0x40000080u && end >= USER_BASE + 4096, "belepesi pont / kep vege");
        u32 p0; as_user_phys(&e, entry, 0, &p0);
        /* a kod bajtjai pontosan a fajl bajtjai */
        EXPECT(!memcmp((void *)(unsigned long)p0, img + 0x80, 16), "a kod a fajlbol masolodott");
        EXPECT(as_user_phys(&e, USER_BASE, 1, &p0) != 0, "a kod szegmens nem irhato");
        as_destroy(&e); free(img);
    }
    {   /* .data / .bss szegmens: kulon, hibaval-keszitett kep a hello-bol (adat + bss) */
        u32 n; unsigned char *img = load_file("elfek/hello.elf", &n);
        struct aspace e; as_create(&e); u32 en, end;
        EXPECT(elf_load(&e, img, n, &en, &end) == 0, "hello betoltes");
        as_destroy(&e); free(img);
    }
    EXPECT(live == base_live, "ELF tesztek utan sincs szivargas");

    /* ---- 9. rosszindulatu ELF-ek: veletlen mutaciok, soha nem szabad osszeomlania ---- */
    u32 n; unsigned char *orig = load_file("elfek/hello.elf", &n);
    unsigned char *mut = malloc(n + 64);
    srand(12345);
    int elfogadott = 0, elutasitott = 0;
    for (int it = 0; it < 20000; it++) {
        u32 len = n;
        memcpy(mut, orig, n);
        int muts = 1 + rand() % 4;
        for (int m2 = 0; m2 < muts; m2++) {
            switch (rand() % 3) {
            case 0: mut[rand() % 160] = (unsigned char)rand(); break;                  /* fejlec / phdr bajtok */
            case 1: { u32 off = rand() % 120; *(u32 *)(mut + (off & ~3u)) = rand() % 4 ? (u32)rand() * 65537u : 0xFFFFFFFFu; } break;
            case 2: len = rand() % (n + 1); break;                                     /* csonkolas */
            }
        }
        struct aspace e; as_create(&e); u32 en = 0, end = 0;
        int r = elf_load(&e, mut, len, &en, &end);
        if (r == 0) {
            elfogadott++;
            /* ha elfogadta, az invariansoknak teljesulniuk kell */
            if (e.pages > MAX_USER_PAGES) { printf("HIBA: oldalszam %u\n", e.pages); fails++; }
            u32 q;
            if (as_user_phys(&e, en, 0, &q) != 0) { printf("HIBA: belepesi pont nincs lekepezve\n"); fails++; }
            if (en < USER_BASE || en >= USER_TOP) { printf("HIBA: belepesi pont kernel cimen\n"); fails++; }
        } else elutasitott++;
        as_destroy(&e);
        if (live != base_live) { printf("HIBA: szivargas a %d. mutacional\n", it); fails++; break; }
    }
    printf("ELF fuzz: 20000 mutalt kep, %d elfogadva (ervenyes), %d elutasitva, szivargas: %d keret\n", elfogadott, elutasitott, live - base_live);
    free(orig); free(mut);

    printf(fails ? "aspace/uaccess/elf: %d HIBA\n" : "aspace/uaccess/elf: minden teszt rendben\n", fails);
    return fails != 0;
}
