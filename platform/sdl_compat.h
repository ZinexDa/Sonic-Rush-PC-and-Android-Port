/* Unified SDL2 include and logging macros for PC and Android. */
#ifndef SRPC_SDL_COMPAT_H
#define SRPC_SDL_COMPAT_H

#include <stdio.h>

#ifdef __ANDROID__
#include <SDL.h>
#include <android/log.h>
#else
#ifndef SDL_MAIN_HANDLED
#define SDL_MAIN_HANDLED
#endif
#include <SDL2/SDL.h>
#endif

void srpc_log(int error, const char *format, ...) __attribute__((format(printf, 2, 3)));
#define SRPC_LOGI(...) srpc_log(0, __VA_ARGS__)
#define SRPC_LOGE(...) srpc_log(1, __VA_ARGS__)

#endif /* SRPC_SDL_COMPAT_H */
