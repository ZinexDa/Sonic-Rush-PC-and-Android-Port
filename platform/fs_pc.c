/* Native filesystem (/cd/ mapping), monotonic timers, and portable memory helpers. */
#define SRDC_NO_FOPEN_WRAP
#define SRDC_NO_MEMALIGN_WRAP

#include "platform.h"
#include "sdl_compat.h"
#include "mods/mod_internal.h"
#include "../dreamcast/dreamcast/game/engine/pak.h"
#include <kos/fs.h>
#include <arch/timer.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif

static char s_data_dir[1024] = "build/disc";
static SrMods *s_mods;
static int s_trace_mods;

/* Called before starting SDL/audio. The snapshot remains read-only for the
 * entire session, including background audio and level loading. */
void platform_fs_mount_mods(const char *root, int trace) {
    char error[512];
    sr_mods_close(s_mods);
    s_mods = NULL;
    s_trace_mods = trace;
    if (!root) return;
    s_mods = sr_mods_mount(root, error, sizeof(error));
    if (!s_mods) {
        SRPC_LOGE("mods: %s. Continuing with base data", error);
        return;
    }
    for (size_t i = 0; i < sr_mods_count(s_mods); ++i) {
        const SrModInfo *m = sr_mods_get(s_mods, i);
        if (m->error[0]) {
            SRPC_LOGE("mods: skipped %s %s: %s", m->folder, m->id, m->error);
        } else if (m->enabled) {
            SRPC_LOGI("mods: %s (%d files, %d shadowed%s)", m->id, m->files, m->shadowed,
                      m->has_gameplay ? ", gameplay" : "");
        }
    }
    const SrModGameplay *g = sr_mods_gameplay(s_mods);
    if (g->active) {
        SRPC_LOGI("mods: gameplay active (super=%d air_boost=%d homing_rush=%d stomp=%d ss_retry=%d phys=%d/%d/%d)",
                  g->super_enabled, g->air_boost, g->homing_rush, g->stomp, g->special_stage_retry,
                  g->phys_top_mult, g->phys_accel_mult, g->phys_jump_mult);
    }
}

const SrModGameplay *platform_mods_gameplay(void) {
    return sr_mods_gameplay(s_mods);
}

void platform_fs_init(const char *data_dir) {
    if (data_dir && data_dir[0]) {
        size_t n = strlen(data_dir);
        if (n >= sizeof(s_data_dir))
            n = sizeof(s_data_dir) - 1;
        memcpy(s_data_dir, data_dir, n);
        s_data_dir[n] = '\0';
        while (n > 1 && (s_data_dir[n - 1] == '/' || s_data_dir[n - 1] == '\\'))
            s_data_dir[--n] = '\0';
    }
}

const char *platform_fs_data_dir(void) {
    return s_data_dir;
}

static int resolve_base(const char *path, char *out, size_t out_sz) {
    if (!path || !out || out_sz == 0)
        return -1;
    if (strncmp(path, "/cd/", 4) == 0) {
        if (path[4] && !sr_mod_valid_path(path + 4)) return -1;
        int r = snprintf(out, out_sz, "%s/%s", s_data_dir, path + 4);
        return (r > 0 && (size_t)r < out_sz) ? 0 : -1;
    }
    if (strcmp(path, "/cd") == 0) {
        int r = snprintf(out, out_sz, "%s", s_data_dir);
        return (r > 0 && (size_t)r < out_sz) ? 0 : -1;
    }
    {
        int r = snprintf(out, out_sz, "%s", path);
        return (r > 0 && (size_t)r < out_sz) ? 0 : -1;
    }
}

int platform_fs_resolve(const char *path, char *out, size_t out_sz) {
    const char *mod = sr_mods_resolve(s_mods, path);
    if (!mod) return resolve_base(path, out, out_sz);
    if (!out || strlen(mod) >= out_sz) return -1;
    strcpy(out, mod);
    return 0;
}

static FILE *open_override(const char *path, const char *mode, const char *kind) {
    const char *mod = sr_mods_resolve(s_mods, path);
    if (!mod) return NULL;
    FILE *f = sr_mod_fopen(mod, mode);
    if (!f) {
        SRPC_LOGE("mods: cannot open %s, using original", mod);
    } else if (s_trace_mods) {
        SRPC_LOGI("mods: %s %s -> %s", kind, path, mod);
    }
    return f;
}

FILE *srdc_fopen(const char *path, const char *mode) {
    char resolved[1536];
    if (mode[0] == 'r' && !strchr(mode, '+')) {
        FILE *mod = open_override(path, mode, "file");
        if (mod) return mod;
    }
    if (resolve_base(path, resolved, sizeof(resolved)) != 0)
        return NULL;
    return sr_mod_fopen(resolved, mode);
}

void *srdc_memalign(size_t align, size_t size) {
    (void)align;
    /* Standard malloc is 16-byte aligned on x86_64/arm64 and safely freeable via free(). */
    return malloc(size ? size : 1);
}

/* Upstream checks the stage pack and data.pak before trying a loose file.
 * Override individual keys first, including pack-only reads and PAK_MISSING.
 * Leave the original read-ahead buffer and pack ownership untouched. */
int __real_pak_load(const char *path, void **out, uint32_t *size);
int __real_pak_prefetch(const char *path);

int __wrap_pak_load(const char *path, void **out, uint32_t *size) {
    FILE *f = open_override(path, "rb", "pak");
    if (f) {
        long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
        if (n >= 0 && (size_t)n <= MOD_MAX_FILE && !fseek(f, 0, SEEK_SET)) {
            unsigned char *b = srdc_memalign(32, (size_t)n + 32);
            if (b && fread(b, 1, n, f) == (size_t)n) {
                fclose(f);
                memset(b + n, 0, 32);
                *out = b;
                if (size) *size = (uint32_t)n;
                return PAK_FOUND;
            }
            free(b);
        }
        fclose(f);
        SRPC_LOGE("mods: failed reading %s, using original pack", path);
    }
    return __real_pak_load(path, out, size);
}

int __wrap_pak_prefetch(const char *path) {
    if (sr_mods_resolve(s_mods, path)) return 0;
    return __real_pak_prefetch(path);
}

/* ---- KOS fs_* compatibility layer (thread-safe for background audio reader) ---- */
#define FS_MAX_HANDLES 64
static FILE *s_handles[FS_MAX_HANDLES];
#ifdef _WIN32
static CRITICAL_SECTION s_fs_cs;
static volatile LONG s_fs_cs_init = 0;
static void fs_lock(void) {
    if (InterlockedCompareExchange(&s_fs_cs_init, 1, 0) == 0) {
        InitializeCriticalSection(&s_fs_cs);
        InterlockedExchange(&s_fs_cs_init, 2);
    } else {
        while (InterlockedCompareExchange(&s_fs_cs_init, 2, 2) != 2)
            Sleep(0);
    }
    EnterCriticalSection(&s_fs_cs);
}
static void fs_unlock(void) { LeaveCriticalSection(&s_fs_cs); }
#else
static pthread_mutex_t s_fs_mtx = PTHREAD_MUTEX_INITIALIZER;
static void fs_lock(void) { pthread_mutex_lock(&s_fs_mtx); }
static void fs_unlock(void) { pthread_mutex_unlock(&s_fs_mtx); }
#endif

file_t fs_open(const char *path, int mode) {
    FILE *f;
    int i;
    (void)mode;
    f = srdc_fopen(path, "rb");
    if (path && !strncmp(path, "/cd/objects/stage", 17) && strstr(path, ".pak"))
        diagnostics_write("Stage pack %.32s %s", path + 12, f ? "opened" : "unavailable");
    if (!f)
        return FILEHND_INVALID;
    fs_lock();
    for (i = 0; i < FS_MAX_HANDLES; i++) {
        if (!s_handles[i]) {
            s_handles[i] = f;
            fs_unlock();
            return i + 1; /* valid handles are >= 1 (also satisfies f >= 0 checks) */
        }
    }
    fs_unlock();
    fclose(f);
    return FILEHND_INVALID;
}

static FILE *get_fp(file_t hnd) {
    int idx = hnd - 1;
    FILE *f;
    if (idx < 0 || idx >= FS_MAX_HANDLES)
        return NULL;
    fs_lock();
    f = s_handles[idx];
    fs_unlock();
    return f;
}

ssize_t fs_read(file_t hnd, void *buffer, size_t cnt) {
    FILE *f = get_fp(hnd);
    if (!f)
        return -1;
    return (ssize_t)fread(buffer, 1, cnt, f);
}

off_t fs_seek(file_t hnd, off_t offset, int whence) {
    FILE *f = get_fp(hnd);
    if (!f)
        return -1;
#ifdef _WIN32
    if (_fseeki64(f, (__int64)offset, whence) != 0)
        return -1;
    return (off_t)_ftelli64(f);
#else
    if (fseeko(f, offset, whence) != 0)
        return -1;
    return (off_t)ftello(f);
#endif
}

off_t fs_tell(file_t hnd) {
    FILE *f = get_fp(hnd);
    if (!f)
        return -1;
#ifdef _WIN32
    return (off_t)_ftelli64(f);
#else
    return (off_t)ftello(f);
#endif
}

size_t fs_total(file_t hnd) {
    FILE *f = get_fp(hnd);
    if (!f)
        return 0;
#ifdef _WIN32
    __int64 cur = _ftelli64(f);
    __int64 end;
    _fseeki64(f, 0, SEEK_END);
    end = _ftelli64(f);
    _fseeki64(f, cur, SEEK_SET);
    return end > 0 ? (size_t)end : 0;
#else
    off_t cur = ftello(f);
    off_t end;
    fseeko(f, 0, SEEK_END);
    end = ftello(f);
    fseeko(f, cur, SEEK_SET);
    return end > 0 ? (size_t)end : 0;
#endif
}

int fs_close(file_t hnd) {
    int idx = hnd - 1;
    FILE *f;
    if (idx < 0 || idx >= FS_MAX_HANDLES)
        return -1;
    fs_lock();
    f = s_handles[idx];
    s_handles[idx] = NULL;
    fs_unlock();
    if (!f)
        return -1;
    fclose(f);
    return 0;
}

/* ---- Monotonic timers (arch/timer.h) ---- */
uint64_t timer_us_gettime64(void) {
#ifdef _WIN32
    static LARGE_INTEGER s_freq;
    static LARGE_INTEGER s_t0;
    LARGE_INTEGER now;
    if (s_freq.QuadPart == 0) {
        QueryPerformanceFrequency(&s_freq);
        QueryPerformanceCounter(&s_t0);
    }
    QueryPerformanceCounter(&now);
    uint64_t dt = (uint64_t)(now.QuadPart - s_t0.QuadPart);
    return (dt / (uint64_t)s_freq.QuadPart) * 1000000ULL +
           ((dt % (uint64_t)s_freq.QuadPart) * 1000000ULL) / (uint64_t)s_freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000ULL);
#endif
}

uint64_t timer_ms_gettime64(void) {
    return timer_us_gettime64() / 1000ULL;
}

/* ---- Weak-symbol stubs for platforms without ELF weak-undefined support (MinGW PE/COFF) ---- */
void memtrack_scene(const char *name) { (void)name; }
void memtrack_retag(void *p, void *caller) { (void)p; (void)caller; }
