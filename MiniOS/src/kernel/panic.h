#ifndef PANIC_H
#define PANIC_H
#include "kernel/types.h"

/* Kozerheto, baratsagos hiba- es panik-kepernyo (csak ASCII, VGA betutipus).
   A panik nem all vissza: explicit [R] ujrainditas / [S] leallitas billentyut var. */
void kernel_panic(const char *cim, const char *mi_tortent, const char *teendo)
     __attribute__((noreturn));
void exception_panic(u32 vec, int has_err, u32 err,
                     u32 eip, u32 cs, u32 eflags, u32 cr2) __attribute__((noreturn));

/* Ring 3 programhiba: nem allitja le a kernelt, baratsagos WARN kimenetet ad. */
void panic_print_fault(const char *prog_nev, u32 pid,
                       u32 vec, int has_err, u32 err, u32 eip, u32 cr2);
/* Rovid, emberi nyelvu ok a parancsokhoz / folyamatlistahoz. */
const char *panic_fault_short(u32 vec, u32 cr2);
#endif
