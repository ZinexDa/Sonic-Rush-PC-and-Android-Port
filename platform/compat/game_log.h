#ifndef SRPC_GAME_LOG_H
#define SRPC_GAME_LOG_H
#include <stdio.h>
int srpc_game_printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
#define printf(...) srpc_game_printf(__VA_ARGS__)
#endif
