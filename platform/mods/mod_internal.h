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

enum {
    MOD_GP_SUPER_ENABLED       = 1u << 0,
    MOD_GP_SUPER_REQUIRE_CLEAR = 1u << 1,
    MOD_GP_SUPER_RING_COST     = 1u << 2,
    MOD_GP_SUPER_RING_DRAIN    = 1u << 3,
    MOD_GP_SUPER_SPEED_MULT    = 1u << 4,
    MOD_GP_SUPER_JUMP_MULT     = 1u << 5,
    MOD_GP_SUPER_ALLOW_BOSSES  = 1u << 6,
    MOD_GP_SUPER_INVINCIBLE    = 1u << 7,
    MOD_GP_SUPER_TRIGGER       = 1u << 8,
    MOD_GP_AIR_BOOST           = 1u << 9,
    MOD_GP_HOMING_RUSH         = 1u << 10,
    MOD_GP_STOMP               = 1u << 11,
    MOD_GP_SPECIAL_STAGE_RETRY = 1u << 12,
    MOD_GP_PHYS_TOP_MULT       = 1u << 13,
    MOD_GP_PHYS_ACCEL_MULT     = 1u << 14,
    MOD_GP_PHYS_JUMP_MULT      = 1u << 15
};

typedef struct {
    SrModGameplay values;
    unsigned set_mask;
} ModGameplaySpec;

typedef struct {
    char *path;
    const char *key; /* points into path, after .../disc/ */
    int owner;
} ModFile;

struct SrMods {
    char root[SR_MOD_PATH];
    SrModInfo *list;
    ModGameplaySpec *specs;
    size_t count;
    ModFile *index;
    size_t used, capacity;
    SrModGameplay gameplay;
};

int mod_error(char *err, size_t cap, const char *format, ...);
int mod_valid_id(const char *id);
char *mod_read_text(const char *path, char *text, size_t cap);
char *mod_next_line(char **p);
void mod_gameplay_defaults(SrModGameplay *g);
int mod_gameplay_is_active(const SrModGameplay *g);
int mod_read_info(const char *dir, SrModInfo *info, ModGameplaySpec *spec);
int mod_scan_files(const char *dir, const char *copy_to, SrModInfo *info, SrMods *mods, int owner);
int mod_file_compare(const void *a, const void *b);
int mod_casecmp(const char *a, const char *b);

#endif
