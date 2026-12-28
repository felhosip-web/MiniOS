#ifndef UACCESS_H
#define UACCESS_H
#include "kernel/aspace.h"

/* Biztonsagos hozzaferes a felhasznaloi memoriahoz.
   A kernel SOHA nem dereferal kozvetlenul felhasznaloi pointert: minden hivatkozast
   a folyamat lapkonyvtaran keresztul ellenorzunk (jelen van, USER bit, irashoz W bit,
   a [USER_BASE, USER_TOP) tartomanyon belul), es a fizikai lapkeretet hasznaljuk. */
/* A teljes [uva, uva+len) tartomany ellenorzese (jelen van, USER, irashoz W, a felhasznaloi tartomanyban).
   0 vagy -E_FAULT. A rendszerhivasoknak ezt KELL hivniuk MINDEN mellekhatas (fajl olvasas, billentyu
   fogyasztas, kiiras, iras) ELOTT, hogy hibas pointernel semmi se vesszen el vagy keruljon felig vegrehajtasra. */
int user_range_ok(const struct aspace *as, u32 uva, u32 len, int write);
int copy_from_user(void *dst, const struct aspace *as, u32 uva, u32 len);   /* 0 vagy -E_FAULT */
int copy_to_user(const struct aspace *as, u32 uva, const void *src, u32 len);
/* Lezaro nullaig masol (a NUL is beleferjen max bajtba). Hossz (NUL nelkul) vagy -hibakod. */
int strncpy_from_user(char *dst, const struct aspace *as, u32 uva, u32 max);
#endif
