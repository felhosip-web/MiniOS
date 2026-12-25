#ifndef KSTRING_H
#define KSTRING_H
#include "kernel/types.h"
int streq(const char *a, const char *b);
int startswith(const char *s, const char *p);
u32 parse_uint(const char *s);
u32 kstrlen(const char *s);
#endif
