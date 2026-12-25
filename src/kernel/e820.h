#ifndef E820_H
#define E820_H
#include "kernel/types.h"
struct e820_entry { u32 base_lo, base_hi, len_lo, len_hi, type, attr; };
#define E820_COUNT (*(volatile u32 *)0x5000)
#define E820_TAB   ((struct e820_entry *)0x5004)
#endif
