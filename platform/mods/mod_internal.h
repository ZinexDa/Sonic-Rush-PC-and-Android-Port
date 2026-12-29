#ifndef SR_MOD_INTERNAL_H
#define SR_MOD_INTERNAL_H

#include "mods.h"
#include "mod_io.h"

#define MOD_LIMIT 256
#define MOD_ORDER "enabled.txt"
#define MOD_MARKER ".sr-installed"
#define MOD_MAX_FILE (128u * 1024 * 1024)
#define MOD_MAX_TOTAL (512u * 1024 * 1024)
#define MOD_MAX_ENTRIES 8192

typedef struct {
    char *path;
    const char *key; /* points into path, after .../disc/ */
    int owner;
} ModFile;

struct SrMods {
    char root[SR_MOD_PATH];
    SrModInfo *list;
    size_t count;
    ModFile *index;
    size_t used, capacity;
};

int mod_error(char *err, size_t cap, const char *format, ...);
int mod_valid_id(const char *id);
char *mod_read_text(const char *path, char *text, size_t cap);
char *mod_next_line(char **p);
int mod_read_info(const char *dir, SrModInfo *info);
int mod_scan_files(const char *dir, const char *copy_to, SrModInfo *info, SrMods *mods, int owner);
int mod_file_compare(const void *a, const void *b);
int mod_casecmp(const char *a, const char *b);

#endif
