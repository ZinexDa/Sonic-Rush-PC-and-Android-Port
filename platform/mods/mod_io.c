/* Shared filesystem rules for ZIP contents and unpacked packages. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "mod_io.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#include <wchar.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

int sr_mod_valid_utf8(const char *text) {
    const unsigned char *p = (const unsigned char *)text;
    if (!p) return 0;
    while (*p) {
        unsigned c = *p++;
        if (c < 0x80) continue;
        /* Exclude overlong encodings, UTF-16 surrogate code points and values > U+10FFFF. */
        if (c < 0xc2 || c > 0xf4 ||
            (c == 0xe0 && *p < 0xa0) || (c == 0xed && *p >= 0xa0) ||
            (c == 0xf0 && *p < 0x90) || (c == 0xf4 && *p >= 0x90)) return 0;
        int tails = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        while (tails--)
            if ((*p++ & 0xc0) != 0x80) return 0;
    }
    return 1;
}

static int reserved_device(const char *s, size_t len) {
    char stem[8];
    size_t n = 0;
    while (n < len && s[n] != '.') n++;
    while (n && s[n - 1] == ' ') n--;
    if (n >= sizeof(stem)) return 0;
    for (size_t i = 0; i < n; i++)
        stem[i] = s[i] >= 'a' && s[i] <= 'z' ? s[i] - 'a' + 'A' : s[i];
    stem[n] = '\0';
    if (!strcmp(stem, "CON") || !strcmp(stem, "PRN") || !strcmp(stem, "AUX") ||
        !strcmp(stem, "NUL") || !strcmp(stem, "CONIN$") || !strcmp(stem, "CONOUT$") ||
        !strcmp(stem, "CLOCK$")) return 1;
    if (strncmp(stem, "COM", 3) && strncmp(stem, "LPT", 3)) return 0;
    /* Windows also treats superscript 1, 2 and 3 as device numbers. */
    return (n == 4 && stem[3] >= '0' && stem[3] <= '9') ||
           (n == 5 && (unsigned char)stem[3] == 0xc2 &&
            ((unsigned char)stem[4] == 0xb9 || (unsigned char)stem[4] == 0xb2 ||
             (unsigned char)stem[4] == 0xb3));
}

int sr_mod_valid_path(const char *relative) {
    if (!relative || strlen(relative) >= SR_MOD_REL || !sr_mod_valid_utf8(relative)) return 0;
    const char *part = relative;
    int depth = 0;
    for (const char *p = relative; ; p++) {
        unsigned char c = (unsigned char)*p;
        if (!c || c == '/') {
            size_t len = (size_t)(p - part);
            if (!len || len > 255 || ++depth > 32 || p[-1] == '.' || p[-1] == ' ' ||
                reserved_device(part, len)) return 0;
            if (!c) return 1;
            part = p + 1;
        } else if (c < 0x20 || c == 0x7f || (c == 0xc2 && (unsigned char)p[1] < 0xa0) ||
                   strchr("<>:\"\\|?*", c)) {
            return 0;
        }
    }
}

static int separator(char c) {
#ifdef _WIN32
    if (c == '\\') return 1;
#endif
    return c == '/';
}

int sr_mod_join(char *out, size_t cap, const char *dir, const char *relative) {
    if (!out || !dir || !*dir || !relative || !*relative) return -1;
    size_t n = strlen(dir), m = strlen(relative);
    int slash = !separator(dir[n - 1]);
    if (n >= cap || m + slash >= cap - n) return -1;
    memmove(out, dir, n);
    if (slash) out[n++] = '/';
    memcpy(out + n, relative, m + 1);
    return 0;
}

#ifdef _WIN32
/* Normalize relative paths before using the extended-length Unicode namespace. */
static int wide_path(const char *path, wchar_t *out) {
    wchar_t input[SR_MOD_PATH];
    if (!path || !*path ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, input, SR_MOD_PATH)) {
        errno = EINVAL;
        return -1;
    }
    DWORD n = GetFullPathNameW(input, SR_MOD_PATH - 8, out + 4, NULL);
    if (!n || n >= SR_MOD_PATH - 8) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (!wcsncmp(out + 4, L"\\\\", 2)) {
        if (out[6] == '?' || out[6] == '.') {
            errno = EINVAL;
            return -1;
        }
        wmemmove(out + 8, out + 6, n - 1);
        wmemcpy(out, L"\\\\?\\UNC\\", 8);
    } else {
        wmemcpy(out, L"\\\\?\\", 4);
    }
    return 0;
}
#endif

FILE *sr_mod_fopen(const char *path, const char *mode) {
#ifdef _WIN32
    wchar_t w[SR_MOD_PATH], m[16];
    if (wide_path(path, w) || !MultiByteToWideChar(CP_UTF8, 0, mode, -1, m, 16)) return NULL;
    return _wfopen(w, m);
#else
    /* Enforce exclusive creation even on older Android libcs. */
    if (*mode == 'w' && strchr(mode, 'x')) {
        int update = strchr(mode, '+') != NULL;
        int fd = open(path, O_CREAT | O_EXCL | O_CLOEXEC | (update ? O_RDWR : O_WRONLY), 0600);
        if (fd < 0) return NULL;
        FILE *f = fdopen(fd, update ? "w+b" : "wb");
        if (!f) close(fd);
        return f;
    }
    return fopen(path, mode);
#endif
}

int sr_mod_mkdir(const char *path) {
#ifdef _WIN32
    wchar_t w[SR_MOD_PATH];
    return wide_path(path, w) ? -1 : _wmkdir(w);
#else
    return mkdir(path, 0700);
#endif
}

int sr_mod_stat(const char *path, size_t *bytes) {
    /* A trailing '/' forces lstat to dereference a directory symlink. */
    char trimmed[SR_MOD_PATH];
    if (!path || !*path) return -1;
    size_t len = strlen(path);
    if (len >= sizeof(trimmed)) return -1;
    if (separator(path[len - 1])) {
        while (len > 1 && separator(path[len - 1])) {
#ifdef _WIN32
            if (len == 3 && path[1] == ':') break;
#endif
            len--;
        }
        memcpy(trimmed, path, len);
        trimmed[len] = '\0';
        path = trimmed;
    }
#ifdef _WIN32
    wchar_t w[SR_MOD_PATH];
    if (wide_path(path, w)) return -1;
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(w, GetFileExInfoStandard, &data)) {
        DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ? 0 : -1;
    }
    if (data.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) return -1;
    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return 2;
    uint64_t size = ((uint64_t)data.nFileSizeHigh << 32) | data.nFileSizeLow;
#else
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    if (S_ISDIR(st.st_mode)) return 2;
    if (!S_ISREG(st.st_mode)) return -1;
    uint64_t size = (uint64_t)st.st_size;
#endif
    if (bytes) *bytes = size > SIZE_MAX ? SIZE_MAX : (size_t)size;
    return 1;
}

int sr_mod_file_type(const char *path) {
    return sr_mod_stat(path, NULL);
}

int sr_mod_list(const char *dir, int (*callback)(const char *, void *), void *user) {
    int rc = 0;
    if (sr_mod_file_type(dir) != 2) return -1;
#ifdef _WIN32
    char pattern[SR_MOD_PATH], name[MAX_PATH * 4];
    wchar_t w[SR_MOD_PATH];
    WIN32_FIND_DATAW data;
    if (sr_mod_join(pattern, sizeof(pattern), dir, "*") || wide_path(pattern, w)) return -1;
    HANDLE h = FindFirstFileW(w, &data);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : -1;
    do {
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data.cFileName, -1,
                                 name, sizeof(name), NULL, NULL)) {
            rc = -1;
            break;
        }
        if (strcmp(name, ".") && strcmp(name, "..") && (rc = callback(name, user))) break;
    } while (FindNextFileW(h, &data));
    if (!rc && GetLastError() != ERROR_NO_MORE_FILES) rc = -1;
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d) return -1;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            if (errno) rc = -1;
            break;
        }
        const char *name = e->d_name;
        if (strcmp(name, ".") && strcmp(name, "..") && (rc = callback(name, user))) break;
    }
    closedir(d);
#endif
    return rc;
}

int sr_mod_rename(const char *from, const char *to) {
#ifdef _WIN32
    wchar_t src[SR_MOD_PATH], dst[SR_MOD_PATH];
    if (wide_path(from, src) || wide_path(to, dst)) return -1;
    return MoveFileExW(src, dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? 0 : -1;
#else
    return rename(from, to);
#endif
}

struct remove_ctx {
    const char *parent;
    int depth;
};

static int remove_child(const char *name, void *user) {
    const struct remove_ctx *ctx = user;
    char path[SR_MOD_PATH];
    if (ctx->depth > 32 || !sr_mod_valid_path(name) ||
        sr_mod_join(path, sizeof(path), ctx->parent, name)) return -1;
    int type = sr_mod_file_type(path);
    if (type <= 0) return type;
    if (type == 2) {
        struct remove_ctx next = { path, ctx->depth + 1 };
        if (sr_mod_list(path, remove_child, &next)) return -1;
    }
#ifdef _WIN32
    wchar_t w[SR_MOD_PATH];
    if (wide_path(path, w)) return -1;
    return type == 2 ? _wrmdir(w) : _wremove(w);
#else
    return type == 2 ? rmdir(path) : unlink(path);
#endif
}

int sr_mod_remove_tree(const char *path) {
    char parent[SR_MOD_PATH];
    if (!path || !*path || strlen(path) >= sizeof(parent)) return -1;
    const char *base = path + strlen(path);
    while (base > path && !separator(base[-1])) base--;
    if (base <= path + 1 || !*base) return -1;
    size_t len = (size_t)(base - path) - 1;
#ifdef _WIN32
    if (len == 2 && path[1] == ':') return -1;
#endif
    memcpy(parent, path, len);
    parent[len] = '\0';
    if (sr_mod_file_type(parent) != 2) return -1;
    struct remove_ctx ctx = { parent, 0 };
    return remove_child(base, &ctx);
}
