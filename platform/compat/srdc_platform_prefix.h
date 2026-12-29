/* Force-included (-include) when compiling dreamcast/dreamcast/game sources on PC/Android.
 * Intercepts fopen("/cd/...") and memalign() without editing upstream Dreamcast game logic. */
#ifndef SRDC_PLATFORM_PREFIX_H
#define SRDC_PLATFORM_PREFIX_H

#include <stddef.h>
#include <stdio.h>
#if defined(__ANDROID__) || defined(__linux__)
#include <malloc.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

FILE *srdc_fopen(const char *path, const char *mode);
void *srdc_memalign(size_t align, size_t size);

#ifdef __cplusplus
}
#endif

#ifndef SRDC_NO_FOPEN_WRAP
#define fopen(path, mode) srdc_fopen((path), (mode))
#endif

#ifndef SRDC_NO_MEMALIGN_WRAP
#define memalign(align, size) srdc_memalign((align), (size))
#endif

#endif /* SRDC_PLATFORM_PREFIX_H */
