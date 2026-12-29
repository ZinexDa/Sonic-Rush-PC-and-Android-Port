/* Catalog snapshots, priority and immutable path index. */
#include "mod_internal.h"

#include <stdlib.h>
#include <string.h>

size_t sr_mods_count(const SrMods *mods) { return mods ? mods->count : 0; }

const SrModInfo *sr_mods_get(const SrMods *mods, size_t index) {
    return index < sr_mods_count(mods) ? mods->list + index : NULL;
}

void sr_mods_close(SrMods *mods) {
    if (!mods) return;
    for (size_t i = 0; i < mods->used; ++i) free(mods->index[i].path);
    free(mods->index);
    free(mods->list);
    free(mods);
}

static SrModInfo *append(SrMods *mods) {
    if (mods->count == MOD_LIMIT) return NULL;
    SrModInfo *list = realloc(mods->list, (mods->count + 1) * sizeof(*list));
    if (!list) return NULL;
    mods->list = list;
    SrModInfo *info = &list[mods->count++];
    memset(info, 0, sizeof(*info));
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
    strcpy(info->folder, name);
    if (type != 2) {
        strcpy(info->error, "Mod directory is a link or inaccessible");
    } else {
        mod_read_info(dir, info);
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

static int by_folder(const void *a, const void *b) {
    return strcmp(((const SrModInfo *)a)->folder, ((const SrModInfo *)b)->folder);
}

/* Never allow filesystem enumeration order to break a tie. */
static int apply_order(SrMods *mods, char *order) {
    if (mods->count) qsort(mods->list, mods->count, sizeof(*mods->list), by_folder);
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
        current.enabled = !current.error[0];
        memmove(mods->list + pos + 1, mods->list + pos, (i - pos) * sizeof(current));
        mods->list[pos++] = current;
    }
    return 0;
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
                memmove(mods->list + active + 1, mods->list + active, (i - active) * sizeof(current));
                mods->list[active] = current;
            }
            active++;
        }
    }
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
