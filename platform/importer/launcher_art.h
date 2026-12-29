#ifndef SRDC_LAUNCHER_ART_H
#define SRDC_LAUNCHER_ART_H

#include <stdint.h>
/* RGBA8 back, focus, menu, blank title, normal and selected plates, then
 * 96 8x8 glyphs indexed from U+0020, one byte per pixel. */
#define SRDC_ART_BYTES (4 * (32*32 + 140*36 + 2*144*24 + 2*128*24) + 96*64)
int srdc_launcher_art(const char *root, uint8_t *out);
#endif
