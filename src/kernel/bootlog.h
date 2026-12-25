#ifndef BOOTLOG_H
#define BOOTLOG_H

#include "kernel/types.h"

void bootlog_set_enabled(int enabled);
int  bootlog_is_enabled(void);

void bootlog_step(const char *tag, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void bootlog_ok(const char *tag, const char *fmt, ...)   __attribute__((format(printf, 2, 3)));
void bootlog_warn(const char *tag, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#endif
