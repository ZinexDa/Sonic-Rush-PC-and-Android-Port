#ifndef SR_MODS_H
#define SR_MODS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Paths and metadata are UTF-8. A snapshot owns its records and resolved
 * paths. It is immutable and safe to read from the game's audio thread. */
typedef struct SrMods SrMods;
enum {
    SR_MOD_TRIGGER_ANY = 0,    /* Select OR L+R */
    SR_MOD_TRIGGER_SELECT = 1, /* Select only */
    SR_MOD_TRIGGER_LR = 2      /* L+R chord only */
};

typedef struct {
    int active;               /* 1 if any gameplay rule is active across enabled mods */
    int super_enabled;
    int super_require_clear;
    int super_ring_cost;
    int super_ring_drain;
    int super_speed_mult;
    int super_jump_mult;
    int super_allow_bosses;
    int super_invincible;
    int super_trigger;
    int air_boost;
    int homing_rush;
    int stomp;
    int special_stage_retry;
    int phys_top_mult;
    int phys_accel_mult;
    int phys_jump_mult;
} SrModGameplay;

typedef struct {
    char id[64], name[128], author[128], version[64], description[512];
    char folder[512], error[256];
    int enabled, managed, files, shadowed;
    int format, has_gameplay;
} SrModInfo;

/* Launcher: enabled mods first (highest priority first), then disabled and
 * invalid packages. A missing mods directory is an empty collection. */
SrMods *sr_mods_open(const char *root, char *err, size_t cap);
void sr_mods_close(SrMods *mods);
size_t sr_mods_count(const SrMods *mods);
const SrModInfo *sr_mods_get(const SrMods *mods, size_t index);
const SrModGameplay *sr_mods_gameplay(const SrMods *mods);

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
