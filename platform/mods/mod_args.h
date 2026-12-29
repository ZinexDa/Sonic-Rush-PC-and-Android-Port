#ifndef SR_MOD_ARGS_H
#define SR_MOD_ARGS_H
#include "mod_io.h"

/* The Windows CRT's narrow argv can lose non-ANSI characters in paths. */
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
static inline const char *mod_path_arg(char **argv, int index, char buf[SR_MOD_PATH]) {
    (void)argv;
    int n = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &n);
    int ok = wide && index < n &&
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[index], -1, buf, SR_MOD_PATH, NULL, NULL);
    if (wide) LocalFree(wide);
    return ok ? buf : "";
}
#else
static inline const char *mod_path_arg(char **argv, int index, char buf[SR_MOD_PATH]) {
    (void)buf;
    return argv[index];
}
#endif
#endif
