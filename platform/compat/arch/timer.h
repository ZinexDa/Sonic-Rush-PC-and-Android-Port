#ifndef SRPC_COMPAT_ARCH_TIMER_H
#define SRPC_COMPAT_ARCH_TIMER_H

#include <stdint.h>

uint64_t timer_ms_gettime64(void);
uint64_t timer_us_gettime64(void);

#endif /* SRPC_COMPAT_ARCH_TIMER_H */
