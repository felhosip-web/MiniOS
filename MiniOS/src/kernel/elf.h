#ifndef ELF_H
#define ELF_H
#include "kernel/aspace.h"

#define ELF_MAX_IMAGE_PAGES 128           /* 512 KB */
#define ELF_IMAGE_LIMIT     0x70000000u   /* ennel feljebb a stack / kernel-fenntartott resz van */

/* Statikus 32 bites i386 ELF betoltese a folyamat cimterebe.
   0 vagy -hibakod. A hibas/rosszindulatu fajl soha nem okoz kernel hibat. */
int elf_load(struct aspace *as, const u8 *img, u32 size, u32 *entry, u32 *image_end);
/* Az utolso elf_load() elutasitasanak oka (ember altal olvashato). */
const char *elf_error(void);
#endif
