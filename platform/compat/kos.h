/* Minimal KallistiOS umbrella compatibility header for PC/Android port. */
#ifndef SRPC_COMPAT_KOS_H
#define SRPC_COMPAT_KOS_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <kos/fs.h>
#include <dc/pvr.h>
#include <arch/timer.h>

static inline float fsin(float x) { return sinf(x); }
static inline float fcos(float x) { return cosf(x); }

typedef struct {
    int width;
    int height;
} vid_mode_t;

extern const vid_mode_t *vid_mode;

#endif /* SRPC_COMPAT_KOS_H */
