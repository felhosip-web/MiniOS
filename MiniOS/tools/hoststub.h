#ifndef HOSTSTUB_H
#define HOSTSTUB_H
#include "kernel/types.h"
/* Gazdagepes futtatas: a MonFS kodnak fajl-alapu blokkeszkozt (lemezkep) ad.
   offset: a MonFS kezdete a kepen belul (bajt), pl. egy particio kezdete.
   create_mb > 0: uj kep letrehozasa (offset + create_mb MB meretben). 0 vagy -hiba. */
int hs_open_image(const char *path, unsigned long long offset, int create_mb);
void hs_close_image(void);
#endif
