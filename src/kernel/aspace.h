#ifndef ASPACE_H
#define ASPACE_H
#include "kernel/types.h"
#include "kernel/abi.h"

/* Folyamatonkenti virtualis cimter.
   - minden folyamatnak sajat lapkonyvtara (page directory) van
   - a kernel identitas-terkepe (PDE 0..255, csak supervisor) minden cimterben kozos
   - a felhasznaloi tartomany (PDE 256..511 = 0x40000000..0x7FFFFFFF) folyamatonkent sajat */
#define USER_PD_FIRST  (USER_BASE >> 22)
#define USER_PD_LAST   (USER_TOP  >> 22)       /* kizarolag */
#define MAX_USER_PAGES 256                      /* folyamatonkent legfeljebb 1 MB adat */

struct aspace {
    u32 pd;        /* a lapkonyvtar fizikai (= kernel) cime, 0 = nincs */
    u32 pages;     /* a folyamat altal birtokolt felhasznaloi lapkeretek */
};

int  as_create(struct aspace *as);
void as_destroy(struct aspace *as);
int  as_map_new(struct aspace *as, u32 va, int writable);   /* uj, nullazott lap; 0 vagy -hiba */
int  as_unmap_free(struct aspace *as, u32 va);
int  as_user_phys(const struct aspace *as, u32 va, int write, u32 *pa); /* jogosultsagot is ellenoriz */
int  as_phys_any(const struct aspace *as, u32 va, u32 *pa);             /* csak a jelenletet */
void as_switch(const struct aspace *as);
void as_switch_kernel(void);

#endif
