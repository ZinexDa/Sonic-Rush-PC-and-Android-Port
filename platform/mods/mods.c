/* Catalog snapshots, priority and immutable path index. */
#include "mod_internal.h"

#include <stdlib.h>
#include <string.h>

size_t sr_mods_count(const SrMods *mods) { return mods ? mods->count : 0; }

const SrModInfo *sr_mods_get(const SrMods *mods, size_t index) {
    return index < sr_mods_count(mods) ? mods->list + index : NULL;
}

const SrModGameplay *sr_mods_gameplay(const SrMods *mods) {
    static const SrModGameplay k_defaults = {
        .active = 0,
        .super_enabled = 0,
        .super_require_clear = 1,
        .super_ring_cost = 50,
        .super_ring_drain = 60,
        .super_speed_mult = 135,
        .super_jump_mult = 115,
        .super_allow_bosses = 1,
        .super_invincible = 1,
        .super_trigger = SR_MOD_TRIGGER_ANY,
        .air_boost = 0,
        .homing_rush = 0,
        .stomp = 0,
        .special_stage_retry = 0,
        .phys_top_mult = 100,
        .phys_accel_mult = 100,
        .phys_jump_mult = 100
    };
    return mods ? &mods->gameplay : &k_defaults;
}

void sr_mods_close(SrMods *mods) {
    if (!mods) return;
    for (size_t i = 0; i < mods->used; ++i) free(mods->index[i].path);
    free(mods->index);
    free(mods->specs);
    free(mods->list);
    free(mods);
}

static SrModInfo *append(SrMods *mods) {
    if (mods->count == MOD_LIMIT) return NULL;
    SrModInfo *list = realloc(mods->list, (mods->count + 1) * sizeof(*list));
    if (!list) return NULL;
    mods->list = list;
    ModGameplaySpec *specs = realloc(mods->specs, (mods->count + 1) * sizeof(*specs));
    if (!specs) return NULL;
    mods->specs = specs;
    size_t idx = mods->count++;
    SrModInfo *info = &list[idx];
    memset(info, 0, sizeof(*info));
    mod_gameplay_defaults(&specs[idx].values);
    specs[idx].set_mask = 0;
    return info;
}

static int discover(const char *name, void *arg) {
    SrMods *mods = arg;
    char dir[SR_MOD_PATH], marker[SR_MOD_PATH], text[66];
    if (*name == '.' || !sr_mod_valid_path(name)) return 0;
    if (sr_mod_join(dir, sizeof(dir), mods->root, name)) return -1;
    int type = sr_mod_file_type(dir);
    if (type == 1) return 0;
    SrModInfo *info = append(mods);
    if (!info) return -1;
    size_t idx = mods->count - 1;
    strcpy(info->folder, name);
    if (type != 2) {
        strcpy(info->error, "Mod directory is a link or inaccessible");
    } else {
        mod_read_info(dir, info, &mods->specs[idx]);
        if (mod_valid_id(name) && !sr_mod_join(marker, sizeof(marker), dir, MOD_MARKER)) {
            char *id = mod_read_text(marker, text, sizeof(text));
            info->managed = id && !strcmp(id, name);
            if (info->managed && strcmp(name, info->id)) {
                strcpy(info->id, name);
                strcpy(info->error, "Missing or changed installed Id");
            }
        }
    }
    return 0;
}

/* Never allow filesystem enumeration order to break a tie. */
static int apply_order(SrMods *mods, char *order) {
    for (size_t i = 1; i < mods->count; ++i) {
        SrModInfo info = mods->list[i];
        ModGameplaySpec spec = mods->specs[i];
        size_t j = i;
        while (j > 0 && strcmp(mods->list[j - 1].folder, info.folder) > 0) {
            mods->list[j] = mods->list[j - 1];
            mods->specs[j] = mods->specs[j - 1];
            --j;
        }
        mods->list[j] = info;
        mods->specs[j] = spec;
    }
    for (size_t i = 0; i < mods->count; ++i) {
        SrModInfo *a = &mods->list[i];
        if (!mod_valid_id(a->id)) continue;
        for (size_t j = 0; j < i; j++) {
            SrModInfo *b = &mods->list[j];
            if (!strcmp(a->id, b->id)) {
                strcpy(a->error, "Duplicate mod Id");
                strcpy(b->error, a->error);
            }
        }
    }
    size_t pos = 0;
    char *id;
    while ((id = mod_next_line(&order))) {
        if (!mod_valid_id(id)) return -1;
        size_t i = 0;
        while (i < mods->count && strcmp(mods->list[i].id, id)) ++i;
        if (i < pos) return -1;
        if (i == mods->count) {
            SrModInfo *missing = append(mods);
            if (!missing) return -1;
            strcpy(missing->id, id);
            strcpy(missing->error, "Enabled mod missing");
        }
        SrModInfo current = mods->list[i];
        ModGameplaySpec cur_spec = mods->specs[i];
        current.enabled = !current.error[0];
        memmove(mods->list + pos + 1, mods->list + pos, (i - pos) * sizeof(current));
        memmove(mods->specs + pos + 1, mods->specs + pos, (i - pos) * sizeof(cur_spec));
        mods->list[pos] = current;
        mods->specs[pos] = cur_spec;
        pos++;
    }
    return 0;
}

static void merge_gameplay(SrMods *mods, size_t active) {
    mod_gameplay_defaults(&mods->gameplay);
    unsigned merged_mask = 0;
    for (size_t i = 0; i < active; i++) {
        const SrModInfo *m = &mods->list[i];
        const ModGameplaySpec *s = &mods->specs[i];
        if (m->format != 2 || !s->set_mask) continue;
        unsigned add = s->set_mask & ~merged_mask;
        if (!add) continue;
#define MERGE_FIELD(bit, field) \
        if (add & (bit)) mods->gameplay.field = s->values.field
        MERGE_FIELD(MOD_GP_SUPER_ENABLED, super_enabled);
        MERGE_FIELD(MOD_GP_SUPER_REQUIRE_CLEAR, super_require_clear);
        MERGE_FIELD(MOD_GP_SUPER_RING_COST, super_ring_cost);
        MERGE_FIELD(MOD_GP_SUPER_RING_DRAIN, super_ring_drain);
        MERGE_FIELD(MOD_GP_SUPER_SPEED_MULT, super_speed_mult);
        MERGE_FIELD(MOD_GP_SUPER_JUMP_MULT, super_jump_mult);
        MERGE_FIELD(MOD_GP_SUPER_ALLOW_BOSSES, super_allow_bosses);
        MERGE_FIELD(MOD_GP_SUPER_INVINCIBLE, super_invincible);
        MERGE_FIELD(MOD_GP_SUPER_TRIGGER, super_trigger);
        MERGE_FIELD(MOD_GP_AIR_BOOST, air_boost);
        MERGE_FIELD(MOD_GP_HOMING_RUSH, homing_rush);
        MERGE_FIELD(MOD_GP_STOMP, stomp);
        MERGE_FIELD(MOD_GP_SPECIAL_STAGE_RETRY, special_stage_retry);
        MERGE_FIELD(MOD_GP_PHYS_TOP_MULT, phys_top_mult);
        MERGE_FIELD(MOD_GP_PHYS_ACCEL_MULT, phys_accel_mult);
        MERGE_FIELD(MOD_GP_PHYS_JUMP_MULT, phys_jump_mult);
#undef MERGE_FIELD
        merged_mask |= add;
    }
    mods->gameplay.active = mod_gameplay_is_active(&mods->gameplay);
}

static SrMods *open_snapshot(const char *root, int active_only, char *err, size_t cap) {
    char path[SR_MOD_PATH], text[MOD_LIMIT * 66 + 1], *order = NULL;
    if (sr_mod_join(path, sizeof(path), root, MOD_ORDER)) {
        mod_error(err, cap, "Invalid mods path");
        return NULL;
    }
    SrMods *mods = calloc(1, sizeof(*mods));
    if (!mods) {
        mod_error(err, cap, "Cannot allocate mods catalog");
        return NULL;
    }
    mod_gameplay_defaults(&mods->gameplay);
    strcpy(mods->root, root);
    int type = sr_mod_file_type(root);
    if (!type) return mods;
    if (type != 2) {
        mod_error(err, cap, "Invalid mods directory");
        goto fail;
    }
    if (sr_mod_file_type(path) && !(order = mod_read_text(path, text, sizeof(text)))) {
        mod_error(err, cap, "Cannot read " MOD_ORDER " as UTF-8");
        goto fail;
    }
    if (active_only && (!order || !*order)) return mods;
    if (sr_mod_list(root, discover, mods)) {
        mod_error(err, cap, "Cannot enumerate mods (limit 256 folders)");
        goto fail;
    }
    if (apply_order(mods, order)) {
        mod_error(err, cap, "Invalid or repeated Id in " MOD_ORDER);
        goto fail;
    }
    size_t active = 0;
    for (size_t i = 0; i < mods->count; i++) {
        SrModInfo *info = &mods->list[i];
        if (info->error[0] || (active_only && !info->enabled)) continue;
        if (sr_mod_join(path, sizeof(path), root, info->folder) ||
            mod_scan_files(path, NULL, info, mods, (int)active)) info->enabled = 0;
        /* Invalid/missing entries must not leave gaps in the launcher's ranks. */
        if (info->enabled) {
            if (i != active) {
                SrModInfo current = *info;
                ModGameplaySpec cur_spec = mods->specs[i];
                memmove(mods->list + active + 1, mods->list + active, (i - active) * sizeof(current));
                memmove(mods->specs + active + 1, mods->specs + active, (i - active) * sizeof(cur_spec));
                mods->list[active] = current;
                mods->specs[active] = cur_spec;
            }
            active++;
        }
    }
    merge_gameplay(mods, active);
    if (mods->used) qsort(mods->index, mods->used, sizeof(ModFile), mod_file_compare);
    for (size_t i = 1; i < mods->used; i++) {
        ModFile *f = mods->index + i;
        if (!mod_casecmp(f[-1].key, f->key)) mods->list[f->owner].shadowed++;
    }
    return mods;
fail:
    sr_mods_close(mods);
    return NULL;
}

SrMods *sr_mods_open(const char *root, char *err, size_t cap) {
    return open_snapshot(root, 0, err, cap);
}

SrMods *sr_mods_mount(const char *root, char *err, size_t cap) {
    return open_snapshot(root, 1, err, cap);
}

const char *sr_mods_resolve(const SrMods *mods, const char *path) {
    if (!mods || !mods->used || !path || strncmp(path, "/cd/", 4)) return NULL;
    const char *key = path + 4;
    size_t lo = 0, hi = mods->used;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (mod_casecmp(mods->index[mid].key, key) < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo < mods->used && !mod_casecmp(key, mods->index[lo].key) ? mods->index[lo].path : NULL;
}
