/* A bounded, per-launch report. Keep console/logcat separate: it may contain
 * command-line paths, unrelated messages and unbounded per-resource traces. */
#include "sdl_compat.h"
#include "platform.h"
#include "mods/mod_io.h"
#include <arch/timer.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __ANDROID__
#include <sys/resource.h>
#endif

#define LOG_HEADER "Sonic Rush diagnostics v1\n"
#define LOG_LIMIT (512 * 1024)
static FILE *report;
static uint64_t started;
static SDL_SpinLock log_lock;

/* Never truncate an unrelated file or follow a link in a portable installation. */
static int log_owned(const char *path) {
    int type = sr_mod_file_type(path);
    if (!type) return 1;
    if (type != 1) return 0;
    FILE *f = sr_mod_fopen(path, "rb");
    if (!f) return 0;
    char header[sizeof LOG_HEADER];
    int ok = fgets(header, sizeof header, f) && !strcmp(header, LOG_HEADER);
    fclose(f);
    return ok;
}

void diagnostics_open(void) {
#ifdef __ANDROID__
    const char *dir = SDL_AndroidGetInternalStoragePath();
#else
    const char *dir = ".";
#endif
    char path[SR_MOD_PATH], previous[SR_MOD_PATH];
    if (!dir || sr_mod_join(path, sizeof path, dir, "sonicrush.log") ||
        sr_mod_join(previous, sizeof previous, dir, "sonicrush.previous.log") ||
        !log_owned(path)) return;
    if (sr_mod_file_type(path) == 1 &&
        (!log_owned(previous) || sr_mod_rename(path, previous))) return;
    report = sr_mod_fopen(path, "wbx");
    if (!report) return;
    started = timer_us_gettime64();
    fputs(LOG_HEADER, report);
    time_t now = time(NULL);
    char utc[32] = "unknown";
    struct tm *tm = gmtime(&now);
    if (tm) strftime(utc, sizeof utc, "%Y-%m-%dT%H:%M:%SZ", tm);
    SDL_version version;
    SDL_GetVersion(&version);
    diagnostics_write("Session %s | port " SRPC_VERSION " | %s %u-bit | SDL %d.%d.%d", utc, SDL_GetPlatform(),
        (unsigned)(sizeof(void *) * 8), version.major, version.minor, version.patch);
}

int srpc_game_printf(const char *format, ...) {
    va_list ap;
    va_start(ap, format);
    if (!strncmp(format, "stage %s: load ", 15) || !strncmp(format, "zonefx:", 7) ||
        !strncmp(format, "sp view:", 8) ||
        !strncmp(format, "player model:", 13) || !strncmp(format, "boss: %s", 8) ||
        !strncmp(format, "objects: %s", 11) || !strncmp(format, "player tables:", 14)) {
        char line[512];
        va_list copy;
        va_copy(copy, ap);
        vsnprintf(line, sizeof line, format, copy);
        va_end(copy);
        line[strcspn(line, "\r\n")] = 0;
        diagnostics_write("%s", line);
    }
    int result = vprintf(format, ap);
    va_end(ap);
    return result;
}

void diagnostics_write(const char *format, ...) {
    char line[1536];
    va_list ap;
    va_start(ap, format);
    vsnprintf(line, sizeof line, format, ap);
    va_end(ap);
    for (char *p = line; *p; ++p)
        if ((unsigned char)*p < 32) *p = ' ';
    SDL_AtomicLock(&log_lock);
    if (report) {
        long pos = ftell(report);
        if (pos >= 0 && pos < LOG_LIMIT - (long)sizeof line - 64) {
            fprintf(report, "[%9.3f] %s\n", (timer_us_gettime64() - started) / 1e6, line);
            fflush(report);
        } else {
            fputs("Log size limit reached.\n", report);
            fclose(report);
            report = NULL;
        }
    }
    SDL_AtomicUnlock(&log_lock);
}

void srpc_log(int error, const char *format, ...) {
    char line[4096];
    va_list ap;
    va_start(ap, format);
    vsnprintf(line, sizeof line, format, ap);
    va_end(ap);
#ifdef __ANDROID__
    __android_log_write(error ? ANDROID_LOG_ERROR : ANDROID_LOG_INFO, "SonicRush", line);
#else
    fprintf(error ? stderr : stdout, "%s\n", line);
#endif
    /* Do not copy file traces or absolute paths from SDL/driver messages. */
    if (strstr(line, " -> ")) return;
    if (strchr(line, '\\') || strstr(line, ":/") || strstr(line, " /") || line[0] == '/')
        diagnostics_write("%s [path omitted]", error ? "ERROR" : "Info");
    else
        diagnostics_write("%s%s", error ? "ERROR " : "", line);
}

/* Intervals between completed swaps include frame pacing. Never include time
 * spent in the background. Quantiles are over real frames, not instantaneous FPS. */
static uint64_t last_swap, intervals[300], total_us, swap_us;
static int count, last_frame, slow, stalls;

static int compare_us(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

void diagnostics_flush_frames(void) {
    last_swap = 0;
    if (!count || !total_us) return;
    qsort(intervals, count, sizeof *intervals, compare_us);
    int w, h;
    platform_sdl_get_drawable_size(&w, &h);
    diagnostics_write("Frame %d | %dx%d | n=%d elapsed=%.3fs fps=%.2f p50=%.2fms p95=%.2fms p99=%.2fms max=%.2fms over25=%d over50=%d swap_avg=%.2fms",
        last_frame, w, h, count, total_us / 1e6, 1e6 * count / total_us,
        intervals[(count-1)/2] / 1000., intervals[(count*95-1)/100] / 1000.,
        intervals[(count*99-1)/100] / 1000., intervals[count-1] / 1000.,
        slow, stalls, swap_us / (1000. * count));
#ifdef __ANDROID__
    struct rusage usage;
    if (!getrusage(RUSAGE_SELF, &usage))
        diagnostics_write("Peak RSS %ld KiB | CPU user %.3fs system %.3fs", usage.ru_maxrss,
            usage.ru_utime.tv_sec + usage.ru_utime.tv_usec / 1e6,
            usage.ru_stime.tv_sec + usage.ru_stime.tv_usec / 1e6);
#endif
    count = slow = stalls = 0;
    total_us = swap_us = 0;
}

void diagnostics_frame(int frame, uint64_t before_swap_us) {
    uint64_t now = timer_us_gettime64();
    if (last_swap && now > last_swap) {
        uint64_t dt = now - last_swap;
        intervals[count++] = dt;
        total_us += dt;
        swap_us += now - before_swap_us;
        slow += dt > 25000;
        stalls += dt > 50000;
        last_frame = frame;
        if (count == 300) diagnostics_flush_frames();
    }
    last_swap = now;
}

void diagnostics_close(void) {
    diagnostics_flush_frames();
    diagnostics_write("Session ended");
    SDL_AtomicLock(&log_lock);
    if (report) fclose(report);
    report = NULL;
    SDL_AtomicUnlock(&log_lock);
}
