#ifndef SRPC_GAME_LOG_H
#define SRPC_GAME_LOG_H
#include <stdio.h>
#include "rush_display.h"
/* PC and Android per-pass viewport. Zero selects the whole drawable. */
int srpc_dual_requested(void);
void srpc_screen(int slot);
void zonefx_pair_prepare(void);
void zonefx_pair_select(int index);
int srpc_game_printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
#define printf(...) srpc_game_printf(__VA_ARGS__)
#endif
