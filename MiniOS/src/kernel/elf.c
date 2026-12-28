#include "kernel/elf.h"

extern void *memcpy(void *d, const void *s, u32 n);
#define P2V(pa) ((void *)(unsigned long)(pa))

struct elf32_ehdr {
    u8  ident[16];
    u16 type, machine;
    u32 version, entry, phoff, shoff, flags;
    u16 ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};
struct elf32_phdr {
    u32 type, offset, vaddr, paddr, filesz, memsz, flags, align;
};

#define PT_LOAD    1
#define PT_DYNAMIC 2
#define PT_INTERP  3
#define PF_X 1
#define PF_W 2
#define ELF_MAX_PHDRS 8

static const char *last_err = "";
const char *elf_error(void) { return last_err; }
#define FAIL(code, text) do { last_err = (text); return (code); } while (0)

int elf_load(struct aspace *as, const u8 *img, u32 size, u32 *entry, u32 *image_end) {
    struct elf32_ehdr eh;
    last_err = "";
    if (size < 4 || img[0] != 0x7F || img[1] != 'E' || img[2] != 'L' || img[3] != 'F')
        FAIL(-E_INVAL, "nem ELF fajl (hianyzik az ELF fejlec)");
    if (size < sizeof(eh)) FAIL(-E_INVAL, "csonka ELF fajl: a fejlec nem fer a fajlba");
    memcpy(&eh, img, sizeof(eh));                 /* nem castolunk: nincs igazitasi felteves */

    if (eh.ident[4] != 1 || eh.ident[5] != 1)     /* 32 bit, little endian */
        FAIL(-E_INVAL, "nem 32 bites ELF (forditsd gcc -m32 kapcsoloval)");
    if (eh.machine != 3)
        FAIL(-E_INVAL, "nem i386 program");
    if (eh.type != 2)
        FAIL(-E_INVAL, "nem statikus futtathato (PIE vagy megosztott konyvtar): hasznalj -fno-pie es a user/user.ld linker scriptet");
    if (eh.version != 1)
        FAIL(-E_INVAL, "ismeretlen ELF verzio");
    if (eh.phentsize != sizeof(struct elf32_phdr) || eh.phnum == 0 || eh.phnum > ELF_MAX_PHDRS)
        FAIL(-E_INVAL, "serult programfejlec-tabla (tul sok / nulla szegmens)");
    if ((u64)eh.phoff + (u64)eh.phnum * sizeof(struct elf32_phdr) > size)
        FAIL(-E_INVAL, "a programfejlec-tabla a fajlon kivulre mutat (csonka fajl?)");

    u32 total_pages = 0, end_max = 0;
    int entry_ok = 0;

    for (u32 i = 0; i < eh.phnum; i++) {
        struct elf32_phdr ph;
        memcpy(&ph, img + eh.phoff + i * sizeof(ph), sizeof(ph));

        if (ph.type == PT_DYNAMIC || ph.type == PT_INTERP)
            FAIL(-E_INVAL, "dinamikusan linkelt program (nincs dinamikus linker): linkelj statikusan");
        if (ph.type != PT_LOAD || ph.memsz == 0) continue;

        if (ph.filesz > ph.memsz) FAIL(-E_INVAL, "serult szegmens (filesz > memsz)");
        if ((u64)ph.offset + ph.filesz > size) FAIL(-E_INVAL, "a szegmens adata a fajl vegen tul van (csonka fajl?)");
        if (ph.vaddr < USER_BASE)
            FAIL(-E_INVAL, "a szegmens cime a kernelnek fenntartott tartomanyban van: a programnak 0x40000000-tol kell kezdodnie (user/user.ld)");
        u64 vend = (u64)ph.vaddr + ph.memsz;
        if (vend > ELF_IMAGE_LIMIT) FAIL(-E_INVAL, "a szegmens tulnyul a program cimtartomanyan (max 0x70000000)");

        u32 first = ph.vaddr & ~0xFFFu;
        u32 last  = (u32)((vend + 0xFFF) & ~(u64)0xFFF);
        u32 npages = (last - first) >> 12;
        total_pages += npages;
        if (total_pages > ELF_MAX_IMAGE_PAGES) FAIL(-E_NOMEM, "a program tul nagy (legfeljebb 512 KB kod+adat)");

        for (u32 va = first; va < last; va += 4096) {
            u32 dummy;
            if (as_phys_any(as, va, &dummy) == 0) FAIL(-E_INVAL, "atfedo szegmensek ugyanazon a lapon");
            int rc = as_map_new(as, va, (ph.flags & PF_W) != 0);
            if (rc) FAIL(rc, "nincs eleg memoria a program betoltesehez");
        }
        for (u32 off = 0; off < ph.filesz; ) {                       /* fajltartalom masolasa */
            u32 va = ph.vaddr + off, pa;
            u32 n = 4096 - (va & 0xFFFu);
            if (n > ph.filesz - off) n = ph.filesz - off;
            if (as_phys_any(as, va, &pa) != 0) FAIL(-E_INVAL, "belso hiba a szegmens masolasakor");
            memcpy(P2V(pa), img + ph.offset + off, n);
            off += n;
        }
        if ((ph.flags & PF_X) && eh.entry >= ph.vaddr && eh.entry < vend) entry_ok = 1;
        if (last > end_max) end_max = last;
    }
    if (!entry_ok) FAIL(-E_INVAL, "a belepesi pont nem futtathato szegmensben van");
    *entry = eh.entry;
    *image_end = end_max;
    return 0;
}
