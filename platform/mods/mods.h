#ifndef SR_MODS_H
#define SR_MODS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Paths and metadata are UTF-8. A snapshot owns its records and resolved
 * paths. It is immutable and safe to read from the game's audio thread. */
typedef struct SrMods SrMods;
typedef struct {
    char id[64], name[128], author[128], version[64], description[512];
    char folder[512], error[256];
    int enabled, managed, files, shadowed;
} SrModInfo;

/* Launcher: enabled mods first (highest priority first), then disabled and
 * invalid packages. A missing mods directory is an empty collection. */
SrMods *sr_mods_open(const char *root, char *err, size_t cap);
void sr_mods_close(SrMods *mods);
size_t sr_mods_count(const SrMods *mods);
const SrModInfo *sr_mods_get(const SrMods *mods, size_t index);

/* Game: as above, skipping the directory walk for inactive packages.
 * Lookup accepts /cd/... only. NULL means use the original resource. */
SrMods *sr_mods_mount(const char *root, char *err, size_t cap);
const char *sr_mods_resolve(const SrMods *mods, const char *path);

/* Serialize edits in the launcher, outside gameplay. Reopen after editing.
 * Return 0 on success, -1 and an error message on failure. Installation
 * accepts one ZIP or folder. Only manager-installed copies can be removed. */
int sr_mods_install(const char *root, const char *source, char id[64], char *err, size_t cap);
int sr_mods_set_order(const char *root, const char *const *ids, size_t n, char *err, size_t cap);
int sr_mods_remove(const char *root, const char *id, char *err, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
