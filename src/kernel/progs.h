#ifndef PROGS_H
#define PROGS_H
#include "kernel/types.h"

/* A kernelbe beagyazott felhasznaloi programok (a build/uprogs.c-t a Makefile generalja a user mappabol). */
struct builtin_prog { const char *name; const u8 *start; const u8 *end; };
extern const struct builtin_prog builtin_progs[];
extern const unsigned builtin_prog_count;

const struct builtin_prog *progs_find(const char *name);
#endif
