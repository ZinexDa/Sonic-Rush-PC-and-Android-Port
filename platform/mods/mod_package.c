/* Format v1: UTF-8 mod.ini, one disc/ tree of port-native resources. */
#include "mod_internal.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

int mod_error(char *err, size_t cap, const char *format, ...) {
    if (err && cap) {
        va_list args;
        va_start(args, format);
        vsnprintf(err, cap, format, args);
        va_end(args);
        if (!sr_mod_valid_utf8(err)) snprintf(err, cap, "Invalid package or path");
    }
    return -1;
}

/* Only ASCII folds: locale and filesystem casing must not change priorities. */
int mod_casecmp(const char *a, const char *b) {
    for (;;) {
        unsigned char x = *a++, y = *b++;
        if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y || !x) return (int)x - y;
    }
}

int mod_valid_id(const char *id) {
    if (!id || !*id || strlen(id) >= 64 || !sr_mod_valid_path(id) ||
        !strcmp(id, MOD_ORDER)) return 0;
    for (const char *p = id; *p; p++)
        if (!(*p >= 'a' && *p <= 'z') && !(*p >= '0' && *p <= '9') &&
            (p == id || !strchr("._-", *p))) return 0;
    return 1;
}

char *mod_read_text(const char *path, char *text, size_t cap) {
    if (sr_mod_file_type(path) != 1) return NULL;
    FILE *fp = sr_mod_fopen(path, "rb");
    if (!fp) return NULL;
    size_t n = fread(text, 1, cap, fp);
    int ok = n < cap && !ferror(fp) && !memchr(text, 0, n);
    fclose(fp);
    if (!ok) return NULL;
    text[n] = 0;
    if (!sr_mod_valid_utf8(text)) return NULL;
    return !strncmp(text, "\xef\xbb\xbf", 3) ? text + 3 : text;
}

static char *trim(char *s) {
    s += strspn(s, " \t\r");
    size_t n = strlen(s);
    while (n && strchr(" \t\r", s[n - 1])) s[--n] = 0;
    return s;
}

char *mod_next_line(char **p) {
    while (*p && **p) {
        char *s = *p;
        *p = strchr(s, '\n');
        if (*p) *(*p)++ = 0;
        s = trim(s);
        if (*s && *s != ';' && *s != '#') return s;
    }
    return NULL;
}

#define ISSUE(...) mod_error(info->error, sizeof(info->error), __VA_ARGS__)

int mod_read_info(const char *dir, SrModInfo *info) {
    char path[SR_MOD_PATH], buf[8193], format[8] = "";
    struct Field { const char *name; char *out; size_t cap; int seen; };
    struct Field fields[] = {
        {"Id", info->id, sizeof(info->id), 0}, {"Name", info->name, sizeof(info->name), 0},
        {"Author", info->author, sizeof(info->author), 0}, {"Version", info->version, sizeof(info->version), 0},
        {"Description", info->description, sizeof(info->description), 0}, {"Format", format, sizeof(format), 0}
    };
    if (sr_mod_join(path, sizeof(path), dir, "mod.ini")) return ISSUE("Path too long");
    char *p = mod_read_text(path, buf, sizeof(buf));
    if (!p) return ISSUE("Expected UTF-8 mod.ini (max 8 KiB) and disc/");
    char *line;
    while ((line = mod_next_line(&p))) {
        if (!mod_casecmp(line, "[Mod]")) continue;
        char *value = strchr(line, '=');
        if (!value) return ISSUE("Expected [Mod] or key=value in mod.ini");
        *value++ = 0;
        line = trim(line);
        value = trim(value);
        size_t i;
        for (i = 0; i < sizeof(fields) / sizeof(*fields); i++) {
            struct Field *f = &fields[i];
            if (mod_casecmp(line, f->name)) continue;
            if (f->seen++ || strlen(value) >= f->cap || strpbrk(value, "\r\t"))
                return ISSUE("Invalid or repeated %s in mod.ini", f->name);
            strcpy(f->out, value);
            break;
        }
        if (i == sizeof(fields) / sizeof(*fields)) return ISSUE("Unknown mod.ini field: %.80s", line);
    }
    if (format[0] && strcmp(format, "1")) return ISSUE("Unsupported mod format");
    if (!mod_valid_id(info->id)) return ISSUE("Id must match [a-z0-9][a-z0-9._-]{0,62} and be a safe filename");
    if (!info->name[0]) strcpy(info->name, info->id);
    return 0;
}

static int in_list(const char *s, const char *const *items) {
    for (; *items; items++) if (!mod_casecmp(s, *items)) return 1;
    return 0;
}

static int resource_allowed(const char *key) {
    static const char *const dirs[] = {
        "boss", "cutscene", "demo", "menus", "models", "music", "objects", "player",
        "sound", "special", "sprites", "stages", "ui", "vs", "zonefx", NULL
    };
    static const char *const extensions[] = {
        ".ama", ".argb1555", ".bac", ".bbg", ".bin", ".bpd", ".bpl", ".btk", ".csi", ".csp", ".csr",
        ".dca", ".dcc", ".dcm", ".dcp", ".dct", ".dcv", ".df", ".hbx", ".lyr", ".mnbg",
        ".nsbma", ".nsbmd", ".nsbta", ".nsbtp", ".pt4", ".rte", ".sld", ".srb", ".ssd",
        ".sst", ".txt", ".wav", NULL
    };
    /* Only the non-destructive stage/character selectors from /cd/debug. */
    if (!mod_casecmp(key, "debug/start.txt") || !mod_casecmp(key, "debug/chara.txt")) return 1;
    const char *slash = strchr(key, '/'), *ext = strrchr(key, '.');
    char group[32];
    if (!slash || !ext || (size_t)(slash - key) >= sizeof(group)) return 0;
    memcpy(group, key, (size_t)(slash - key));
    group[slash - key] = 0;
    return in_list(group, dirs) && in_list(ext, extensions);
}

int mod_file_compare(const void *a, const void *b) {
    const ModFile *x = a, *y = b;
    int cmp = mod_casecmp(x->key, y->key);
    return cmp ? cmp : x->owner - y->owner;
}

static int add_resource(SrMods *mods, int owner, const char *path, const char *key) {
    if (mods->used >= 65536) return -1;
    if (mods->used == mods->capacity) {
        size_t next = mods->capacity ? mods->capacity * 2 : 64;
        ModFile *files = realloc(mods->index, next * sizeof(*files));
        if (!files) return -1;
        mods->index = files;
        mods->capacity = next;
    }
    char *copy = strdup(path);
    if (!copy) return -1;
    mods->index[mods->used++] = (ModFile){ copy, copy + strlen(copy) - strlen(key), owner };
    return 0;
}

typedef struct {
    const char *dir, *dest;
    SrModInfo *info;
    SrMods *mods;
    int owner;
    unsigned entries;
    size_t bytes;
    char rel[SR_MOD_REL];
} Walk;

/* Use a bounded buffer even for very large music streams. */
static int copy_file(const char *src_path, const char *path, size_t size) {
    FILE *src = sr_mod_fopen(src_path, "rb");
    if (!src) return -1;
    FILE *out = sr_mod_fopen(path, "wbx");
    if (!out) {
        fclose(src);
        return -1;
    }
    unsigned char buf[32768];
    while (size) {
        size_t chunk = size < sizeof(buf) ? size : sizeof(buf);
        if (fread(buf, 1, chunk, src) != chunk || fwrite(buf, 1, chunk, out) != chunk) break;
        size -= chunk;
    }
    int ok = !size && fgetc(src) == EOF && !ferror(src);
    fclose(src);
    return fclose(out) || !ok ? -1 : 0;
}

static int visit(const char *name, void *arg) {
    Walk *w = arg;
    SrModInfo *info = w->info;
    char path[SR_MOD_PATH], dest[SR_MOD_PATH];
    size_t n = strlen(w->rel);
    if (n + strlen(name) + (n != 0) >= sizeof(w->rel))
        return ISSUE("Too many entries or path too long");
    int marker = !n && !strcmp(name, MOD_MARKER);
    if (!marker && ++w->entries > MOD_MAX_ENTRIES)
        return ISSUE("Too many package entries");
    if (n) w->rel[n] = '/';
    strcpy(w->rel + n + (n != 0), name);
    if (!sr_mod_valid_path(w->rel) || sr_mod_join(path, sizeof(path), w->dir, w->rel) ||
        (w->dest && sr_mod_join(dest, sizeof(dest), w->dest, w->rel)))
        return ISSUE("Invalid package path");
    size_t bytes = 0;
    int type = sr_mod_stat(path, &bytes);
    /* Folder installs copy into a fresh stage and write their own marker.
     * Never copy the source marker or accept one supplied by a ZIP. */
    if (marker && type == 1 && (w->dest || info->managed)) {
        w->rel[0] = 0;
        return 0;
    }
    if (type == 2) {
        if (!n && strcmp(name, "disc")) return ISSUE("Unexpected directory: %.100s (expected disc/)", name);
        if ((w->dest && sr_mod_mkdir(dest)) || sr_mod_list(path, visit, w)) return -1;
    } else if (type == 1) {
        if (!n) {
            static const char *const extras[] = { ".txt", ".md", ".png", ".jpg", ".jpeg", NULL };
            const char *ext = strrchr(name, '.');
            if (strcmp(name, "mod.ini") && strcmp(name, "LICENSE") && strcmp(name, ".DS_Store") &&
                !(ext && in_list(ext, extras)))
                return ISSUE("Unexpected package file: %.100s", name);
        } else if (strcmp(name, ".DS_Store")) {
            const char *key = w->rel + 5; /* disc/ */
            if (!resource_allowed(key)) return ISSUE("Unsupported resource: %.140s", key);
            if (add_resource(w->mods, w->owner, path, key)) return ISSUE("Resource index limit reached");
            info->files++;
        }
        int ok = bytes <= MOD_MAX_FILE && (w->bytes += bytes) <= MOD_MAX_TOTAL;
        if (n && !mod_casecmp(w->rel, "disc/player/trig.bin")) ok &= bytes == 16642;
        if (n && !mod_casecmp(w->rel, "disc/player/physics.bin")) ok &= bytes == 96;
        if (!mod_casecmp(w->rel, "disc/debug/start.txt") || !mod_casecmp(w->rel, "disc/debug/chara.txt")) {
            /* The original debug selectors call atoi on a non-padded buffer. */
            char text[16];
            if (mod_read_text(path, text, sizeof(text)) != text)
                return ISSUE("Expected a number and newline in %.140s", w->rel);
            size_t digits = strspn(text, "0123456789");
            if (!digits || digits > 2 || (strcmp(text + digits, "\n") && strcmp(text + digits, "\r\n")) ||
                atoi(text) > (!mod_casecmp(w->rel, "disc/debug/start.txt") ? 25 : 1))
                return ISSUE("Expected a valid number and newline in %.140s", w->rel);
        }
        if (ok && w->dest) ok = !copy_file(path, dest, bytes);
        if (!ok) return ISSUE("Invalid size, total limit or copy failure: %.140s", w->rel);
    } else return ISSUE("Link or unsupported entry: %.140s", w->rel);
    w->rel[n] = 0;
    return 0;
}

int mod_scan_files(const char *dir, const char *copy_to, SrModInfo *info, SrMods *mods, int owner) {
    Walk w = { .dir = dir, .dest = copy_to, .info = info, .mods = mods, .owner = owner };
    size_t start = mods->used;
    if (sr_mod_list(dir, visit, &w)) {
        if (!info->error[0]) ISSUE("Cannot read or copy package");
    } else if (!info->files) {
        ISSUE("No resources in disc/");
    } else {
        qsort(mods->index + start, mods->used - start, sizeof(ModFile), mod_file_compare);
        for (size_t i = start + 1; i < mods->used; i++) {
            if (!mod_casecmp(mods->index[i - 1].key, mods->index[i].key)) {
                ISSUE("Duplicate path: %.140s", mods->index[i].key);
                break;
            }
        }
    }
    if (info->error[0] || !info->enabled)
        while (mods->used > start) free(mods->index[--mods->used].path);
    return info->error[0] ? -1 : 0;
}
