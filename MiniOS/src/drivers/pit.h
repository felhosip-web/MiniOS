#ifndef PIT_H
#define PIT_H
#include "kernel/types.h"
void pit_init(u32 hz);
u32  pit_ticks(void);
u32  pit_uptime_ms(void);
void pit_sleep_ms(u32 ms);
#endif
