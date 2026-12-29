/* PC / Android entry point for Sonic Rush native port (wraps dreamcast/game/src/main.c). */
#include "sdl_compat.h"
#include "platform.h"
#include "mods/mod_args.h"
#include "../dreamcast/dreamcast/game/engine/pak.h"
#include <arch/timer.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>

/* Match the launcher's File::try_lock on <save>.lock. Lock a stable sidecar
 * because saving atomically replaces the data file itself. The CRT keeps
 * this stream open until exit, including the frame loop's exit(0) paths.
 * Windows releases the byte-range lock even if the process crashes. */
static int lock_game_save(const char *path) {
    char lock_path[SR_MOD_PATH];
    int n = snprintf(lock_path, sizeof(lock_path), "%s.lock", path);
    FILE *stream = n > 0 && (size_t)n < sizeof(lock_path) ? sr_mod_fopen(lock_path, "a+b") : NULL;
    if (!stream) {
        SRPC_LOGE("Cannot open the save lock. Check the save folder permissions.");
        return 74;
    }
    HANDLE handle = (HANDLE)_get_osfhandle(_fileno(stream));
    if (!LockFile(handle, 0, 0, 1, 0)) {
        DWORD error = GetLastError();
        fclose(stream);
        if (error == ERROR_LOCK_VIOLATION) {
            SRPC_LOGE("Save in use. Close the other game or finish the save transfer.");
            return 73;
        }
        SRPC_LOGE("Cannot lock the save file (Windows error %lu).", (unsigned long)error);
        return 74;
    }
    return 0;
}

static LONG WINAPI crash_handler(EXCEPTION_POINTERS *ep) {
    HMODULE mod = GetModuleHandleA(NULL);
    uintptr_t base = (uintptr_t)mod;
    void *frames[32];
    USHORT n, i;
    fprintf(stderr, "\n=== CRASH: code=0x%08lX addr=%p (base=%p, rva=0x%llX) ===\n",
            (unsigned long)ep->ExceptionRecord->ExceptionCode,
            ep->ExceptionRecord->ExceptionAddress,
            (void *)base,
            (unsigned long long)((uintptr_t)ep->ExceptionRecord->ExceptionAddress - base));
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
        ep->ExceptionRecord->NumberParameters >= 2) {
        fprintf(stderr, "  access violation: %s addr=%p\n",
                ep->ExceptionRecord->ExceptionInformation[0] ? "WRITE" : "READ",
                (void *)ep->ExceptionRecord->ExceptionInformation[1]);
    }
    n = CaptureStackBackTrace(0, 32, frames, NULL);
    for (i = 0; i < n; i++) {
        uintptr_t a = (uintptr_t)frames[i];
        HMODULE fm = NULL;
        char mname[260] = "?";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)frames[i], &fm) && fm) {
            GetModuleFileNameA(fm, mname, sizeof(mname));
            fprintf(stderr, "  #%02u %p (%s + 0x%llX)\n",
                    (unsigned)i, frames[i], mname, (unsigned long long)(a - (uintptr_t)fm));
        } else {
            fprintf(stderr, "  #%02u %p\n", (unsigned)i, frames[i]);
        }
    }
    fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

static int s_max_frames = 0;
static int s_frame_count = 0;
static int s_headless = 0;
static uint64_t s_last_frame_us = 0;
static const char *s_screenshot_path = NULL;

void platform_set_max_frames(int max_frames) {
    s_max_frames = max_frames;
}

void platform_set_screenshot_path(const char *path) {
    s_screenshot_path = path;
}

void platform_on_frame_end(void) {
    s_frame_count++;

    if (s_max_frames > 0 && s_frame_count >= s_max_frames) {
        uint32_t files = 0, bytes = 0, reads = 0;
        if (s_screenshot_path && s_screenshot_path[0]) {
            if (platform_gl_save_screenshot(s_screenshot_path) == 0)
                printf("platform: saved screenshot to %s\n", s_screenshot_path);
            else
                fprintf(stderr, "platform: failed to save screenshot to %s\n", s_screenshot_path);
        }
        diagnostics_flush_frames(); /* Exclude screenshot readback and disk I/O. */
        platform_sdl_swap();
        diagnostics_write("Completed %d frames", s_frame_count);
        pak_stats(&files, &bytes, &reads);
        printf("platform: reached %d frames cleanly (pak: %u files, %u bytes, %u reads)\n",
               s_frame_count, files, bytes, reads);
        fflush(stdout);
        platform_sdl_shutdown();
        exit(0);
    }

    uint64_t before_swap = timer_us_gettime64();
    platform_sdl_swap();
    diagnostics_frame(s_frame_count, before_swap);
    platform_sdl_pump();

    while (platform_is_background() && !platform_should_quit()) {
        SDL_Delay(20);
        platform_sdl_pump();
    }

    if (platform_should_quit()) {
        SRPC_LOGI("platform: quit requested after %d frames", s_frame_count);
        fflush(stdout);
        platform_sdl_shutdown();
        exit(0);
    }

    /* Pace to ~60 Hz when interactive (skip sleep in headless smoke runs). */
    if (!s_headless) {
        uint64_t now = timer_us_gettime64();
        if (s_last_frame_us) {
            uint64_t dt = now - s_last_frame_us;
            if (dt < 16667ULL) {
                uint32_t ms = (uint32_t)((16667ULL - dt) / 1000ULL);
                if (ms > 0)
                    SDL_Delay(ms);
            }
        }
        s_last_frame_us = timer_us_gettime64();
    }
}

static int dir_has_assets(const char *dir) {
    char probe[1024];
    FILE *f;
    snprintf(probe, sizeof(probe), "%s/player/physics.bin", dir);
    f = sr_mod_fopen(probe, "rb");
    if (f) {
        fclose(f);
        return 1;
    }
    return 0;
}

static const char *detect_data_dir(void) {
    static const char *const candidates[] = {
        "build/disc",
        "disc",
        "../disc",
        "../build/disc",
        "../../build/disc",
        NULL
    };
    const char *env = getenv("SRPC_DATA_DIR");
    int i;
    if (env && env[0])
        return env;
    for (i = 0; candidates[i]; i++) {
        if (dir_has_assets(candidates[i]))
            return candidates[i];
    }
    return "build/disc";
}

int main(int argc, char **argv) {
    const char *data_dir = NULL;
    const char *save_path = NULL;
    char mods_arg[SR_MOD_PATH], data_arg[SR_MOD_PATH], save_arg[SR_MOD_PATH];
    const char *mods_dir = "mods";
    int no_mods = 0, trace_mods = 0;
    const char *dump_wav = NULL;
#ifdef __ANDROID__
    static char s_android_data[1024];
    static char s_android_save[1024];
#endif
    int i;

    setvbuf(stdout, NULL, _IONBF, 0);
#ifdef _WIN32
    SetUnhandledExceptionFilter(crash_handler);
#endif

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--data") == 0 && i + 1 < argc) {
            data_dir = mod_path_arg(argv, ++i, data_arg);
            if (!*data_dir || strlen(data_dir) >= 1024) {
                SRPC_LOGE("Invalid or too long --data path");
                return 2;
            }
        } else if (strcmp(argv[i], "--mods") == 0) {
            if (++i >= argc || !*(mods_dir = mod_path_arg(argv, i, mods_arg))) {
                SRPC_LOGE("Expected a directory after --mods");
                return 2;
            }
        } else if (strcmp(argv[i], "--no-mods") == 0) {
            no_mods = 1;
        } else if (strcmp(argv[i], "--trace-mods") == 0) {
            trace_mods = 1;
        } else if (strcmp(argv[i], "--save") == 0 && i + 1 < argc) {
            save_path = mod_path_arg(argv, ++i, save_arg);
            if (!*save_path || strlen(save_path) >= 1024) {
                SRPC_LOGE("Invalid or too long --save path");
                return 2;
            }
        } else if (strcmp(argv[i], "--max-frames") == 0 && i + 1 < argc) {
            s_max_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            s_screenshot_path = argv[++i];
        } else if (strcmp(argv[i], "--dump-wav") == 0 && i + 1 < argc) {
            dump_wav = argv[++i];
        } else if (strcmp(argv[i], "--auto-pad") == 0 && i + 1 < argc) {
            platform_input_set_script(argv[++i]);
        } else if (strcmp(argv[i], "--headless") == 0) {
            s_headless = 1;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: %s [--data <disc_dir>] [--mods <dir>] [--no-mods] [--trace-mods] [--save <file.sav>] [--headless] [--max-frames N] [--screenshot <out.bmp>] [--dump-wav <out.wav>]\n",
                   argv[0]);
            return 0;
        }
    }

#ifdef __ANDROID__
    if (!data_dir) {
        const char *ext = SDL_AndroidGetExternalStoragePath();
        const char *intl = SDL_AndroidGetInternalStoragePath();
        if (ext && ext[0]) {
            snprintf(s_android_data, sizeof(s_android_data), "%s/disc", ext);
            if (!dir_has_assets(s_android_data) && intl && intl[0]) {
                snprintf(s_android_data, sizeof(s_android_data), "%s/disc", intl);
            }
            data_dir = s_android_data;
        } else if (intl && intl[0]) {
            snprintf(s_android_data, sizeof(s_android_data), "%s/disc", intl);
            data_dir = s_android_data;
        }
    }
    if (!save_path) {
        const char *intl = SDL_AndroidGetInternalStoragePath();
        const char *ext = SDL_AndroidGetExternalStoragePath();
        const char *base = (intl && intl[0]) ? intl : ext;
        if (base && base[0]) {
            snprintf(s_android_save, sizeof(s_android_save), "%s/sonicrush.sav", base);
            save_path = s_android_save;
        } else {
            save_path = "sonicrush.sav";
        }
    }
#endif
    if (!data_dir)
        data_dir = detect_data_dir();
    if (!save_path)
        save_path = "sonicrush.sav";

#ifdef _WIN32
    int lock_status = lock_game_save(save_path);
    if (lock_status != 0)
        return lock_status;
#endif

    diagnostics_open();
    diagnostics_write("Launch headless=%d mods=%s limit=%d",
                      s_headless, no_mods ? "bypassed" : "allowed", s_max_frames);
    platform_fs_init(data_dir);
    platform_fs_mount_mods(no_mods ? NULL : mods_dir, trace_mods);
    platform_save_init(save_path);
    platform_audio_set_headless(s_headless);
    if (dump_wav && platform_audio_set_dump_wav(dump_wav) != 0)
        SRPC_LOGE("platform: failed to open WAV dump");
    if (platform_sdl_init(s_headless) == 0) {
        if (platform_gl_init() != 0)
            SRPC_LOGE("platform: OpenGL init failed, continuing without rendering");
    }

    SRPC_LOGI("Sonic Rush: headless=%d max_frames=%d gl=%d",
              s_headless, s_max_frames, platform_sdl_has_gl());

    int status = srdc_game_main(argc, argv);
    diagnostics_write("Main returned %d", status);
    diagnostics_close();
    return status;
}
