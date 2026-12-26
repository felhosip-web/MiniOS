#ifndef E820_H
#define E820_H
/* Visszafele kompatibilis wrapper: a bootinfo a kanonikus (lasd bootinfo.h). */
#include "kernel/bootinfo.h"
#define E820_COUNT (bootinfo_get()->e820_count)
#define E820_TAB   (bootinfo_e820())
#endif
