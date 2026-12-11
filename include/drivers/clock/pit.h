#pragma once

#include <sys/types.h>

#define PITHZ 1000

void start_pit_timer(u32 frequency);
void pit_timer_wait_ms(u32 ms);
unsigned read_pit_count(void);

extern volatile u64 pit_timer;