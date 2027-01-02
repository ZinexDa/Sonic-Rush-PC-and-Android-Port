/* Launcher writes. Stage on the same volume, publish only a complete package.
 * A hidden directory from an interrupted install is never considered a mod. */
#include "mod_internal.h"
#include "mod_zip.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static int ensure_root(const char *root) {
    if (!root || !*root || strlen(root) >= SR_MOD_PATH) return -1;
    if (!sr_mod_file_type(root)) return sr_mod_mkdir(root);
    return sr_mod_file_type(root) == 2 ? 0 : -1;
}

static int make_stage(const char *root, char *stage) {
    for (int i = 0; i < 100; i++) {
        char name[32];
        snprintf(name, sizeof(name), ".install-%d", i);
        if (sr_mod_join(stage, SR_MOD_PATH, root, name)) break;
        if (!sr_mod_mkdir(stage)) return 0;
        if (errno != EEXIST) break;
    }
    return -1;
}

static int write_order(const char *root, const char *const *ids, size_t n, char *err, size_t cap) {
    char dest[SR_MOD_PATH], stage[SR_MOD_PATH], tmp[SR_MOD_PATH];
    if (ensure_root(root) || sr_mod_join(dest, sizeof(dest), root, MOD_ORDER) ||
        sr_mod_file_type(dest) < 0 || make_stage(root, stage))
        return mod_error(err, cap, "Cannot create mods configuration");
    int ok = 0;
    if (!sr_mod_join(tmp, sizeof(tmp), stage, MOD_ORDER)) {
        FILE *fp = sr_mod_fopen(tmp, "wbx");
        if (fp) {
            size_t i = 0;
            for (; i < n; i++) if (fprintf(fp, "%s\n", ids[i]) < 0) break;
            ok = !fclose(fp) && i == n && !sr_mod_rename(tmp, dest);
        }
    }
    sr_mod_remove_tree(stage);
    return ok ? 0 : mod_error(err, cap, "Cannot save " MOD_ORDER);
}

int sr_mods_set_order(const char *root, const char *const *ids, size_t n, char *err, size_t cap) {
    if (!n) return write_order(root, NULL, 0, err, cap); /* Also repairs a damaged order file. */
    if (!ids || n > MOD_LIMIT) return mod_error(err, cap, "Invalid mod count");
    SrMods *mods = sr_mods_open(root, err, cap);
    if (!mods) return -1;
    for (size_t i = 0; i < n; i++) {
        if (!mod_valid_id(ids[i])) {
            sr_mods_close(mods);
            return mod_error(err, cap, "Invalid mod Id");
        }
        for (size_t j = 0; j < i; j++) {
            if (!strcmp(ids[i], ids[j])) {
                sr_mods_close(mods);
                return mod_error(err, cap, "Repeated Id: %s", ids[i]);
            }
        }
        size_t j = 0;
        while (j < mods->count && strcmp(mods->list[j].id, ids[i])) j++;
        if (j == mods->count || mods->list[j].error[0]) {
            mod_error(err, cap, "Cannot enable %s: %s", ids[i],
                      j == mods->count ? "unknown Id" : mods->list[j].error);
            sr_mods_close(mods);
            return -1;
        }
    }
    sr_mods_close(mods);
    return write_order(root, ids, n, err, cap);
}

typedef struct { const char *parent; char dir[SR_MOD_PATH]; } PackageRoot;

static int wrapper(const char *name, void *user) {
    PackageRoot *pkg = user;
    if (!strcmp(name, "__MACOSX") || !strcmp(name, ".DS_Store")) return 0;
    if (*pkg->dir || !sr_mod_valid_path(name) ||
        sr_mod_join(pkg->dir, sizeof(pkg->dir), pkg->parent, name) ||
        sr_mod_file_type(pkg->dir) != 2) return -1;
    return 0;
}

static const char *package_root(PackageRoot *pkg) {
    char path[SR_MOD_PATH];
    if (sr_mod_join(path, sizeof(path), pkg->parent, "mod.ini")) return NULL;
    if (sr_mod_file_type(path) == 1) return pkg->parent;
    if (sr_mod_list(pkg->parent, wrapper, pkg) || !pkg->dir[0]) return NULL;
    return pkg->dir;
}

int sr_mods_install(const char *root, const char *source, char id[64], char *err, size_t cap) {
    char stage[SR_MOD_PATH], dest[SR_MOD_PATH], marker[SR_MOD_PATH];
    int type = source && *source ? sr_mod_file_type(source) : 0;
    if (type < 1 || !id) return mod_error(err, cap, "Expected a ZIP file or mod directory");
    SrMods *mods = sr_mods_open(root, err, cap);
    if (!mods) return -1;
    if (mods->count == MOD_LIMIT || ensure_root(root) || make_stage(root, stage)) {
        sr_mods_close(mods);
        return mod_error(err, cap, "Cannot create staging folder or mod limit reached");
    }
    int result = -1;
    if (type == 1 && sr_mod_unzip(source, stage, err, cap)) goto done;
    PackageRoot pkg = { .parent = type == 1 ? stage : source };
    const char *dir = package_root(&pkg);
    SrModInfo info = {0};
    if (!dir || mod_read_info(dir, &info, NULL)) {
        mod_error(err, cap, "%s", dir ? info.error : "Expected one mod with mod.ini (and disc/ for Format 1)");
        goto done;
    }
    for (size_t i = 0; i < mods->count; i++) {
        SrModInfo *m = &mods->list[i];
        if (!strcmp(m->id, info.id)) {
            mod_error(err, cap, m->folder[0] ? "This mod is already installed (%s). Check the Mods list." :
                      "Remove missing Id from enabled.txt first: %s", info.id);
            goto done;
        }
    }
    if (sr_mod_join(dest, sizeof(dest), root, info.id) || sr_mod_file_type(dest)) {
        mod_error(err, cap, "Destination exists or is inaccessible");
        goto done;
    }
    if (mod_scan_files(dir, type == 2 ? stage : NULL, &info, mods, -1)) {
        mod_error(err, cap, "%s", info.error);
        goto done;
    }
    const char *ready = type == 1 ? dir : stage;
    FILE *fp = sr_mod_join(marker, sizeof(marker), ready, MOD_MARKER) ? NULL : sr_mod_fopen(marker, "wbx");
    int wrote = fp && fputs(info.id, fp) >= 0;
    if (!fp || fclose(fp) || !wrote || sr_mod_rename(ready, dest)) {
        mod_error(err, cap, "Cannot publish mod %s", info.id);
        goto done;
    }
    strcpy(id, info.id);
    if (ready == stage) stage[0] = 0;
    result = 0;
done:
    if (stage[0]) sr_mod_remove_tree(stage);
    sr_mods_close(mods);
    return result;
}

int sr_mods_remove(const char *root, const char *id, char *err, size_t cap) {
    char path[SR_MOD_PATH];
    if (!mod_valid_id(id) || sr_mod_join(path, sizeof(path), root, id))
        return mod_error(err, cap, "Invalid mod Id");
    SrMods *mods = sr_mods_open(root, err, cap);
    if (!mods) return -1;
    const char *keep[MOD_LIMIT];
    int found = 0;
    size_t n = 0;
    for (size_t i = 0; i < mods->count; i++) {
        SrModInfo *m = &mods->list[i];
        if (m->managed && !strcmp(m->folder, id)) found = 1;
        else if (m->enabled) keep[n++] = m->id;
    }
    int rc = found ? write_order(root, keep, n, err, cap)
                   : mod_error(err, cap, "Not installed by this manager: %s", id);
    sr_mods_close(mods);
    if (!rc && sr_mod_remove_tree(path))
        return mod_error(err, cap, "Disabled %s but could not remove all files", id);
    return rc;
}
