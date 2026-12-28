#ifndef KPRINTF_H
#define KPRINTF_H

#include <stdarg.h>
#include "kernel/types.h"

void kvprintf(const char *fmt, va_list ap);
void kprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
