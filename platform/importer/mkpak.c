/* SPAK v1 packer (exact C port of tools/dreamcast/mkpak.py for engine/pak.c). */
#include "srdc_importer.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define srdc_mkdir(p) _mkdir(p)
#define srdc_rmdir(p) _rmdir(p)
#else
#include <unistd.h>
#define srdc_mkdir(p) mkdir((p), 0755)
#define srdc_rmdir(p) rmdir(p)
#endif

static inline void wr32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v);
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static inline uint32_t rd32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t srdc_fnv1a32(const char *s) {
    uint32_t h = 0x811C9DC5u;
    while (*s) {
        h = (h ^ (uint8_t)(*s++)) * 0x01000193u;
    }
    return h;
}

static int str_ends_with(const char *s, const char *suf) {
    size_t sl = strlen(s), fl = strlen(suf);
    return sl >= fl && strcmp(s + sl - fl, suf) == 0;
}

static int str_starts_with(const char *s, const char *pre) {
    return strncmp(s, pre, strlen(pre)) == 0;
}

static char *xstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static int file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int dir_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int read_entire_file(const char *path, uint8_t **out_buf, uint32_t *out_sz) {
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *b;
    if (!f) return SRDC_ERR_IO;
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0) {
        fclose(f);
        return SRDC_ERR_IO;
    }
    fseek(f, 0, SEEK_SET);
    b = (uint8_t *)malloc(sz > 0 ? (size_t)sz : 1);
    if (!b) {
        fclose(f);
        return SRDC_ERR_NOMEM;
    }
    if (sz > 0 && fread(b, 1, (size_t)sz, f) != (size_t)sz) {
        free(b);
        fclose(f);
        return SRDC_ERR_IO;
    }
    fclose(f);
    *out_buf = b;
    *out_sz = (uint32_t)sz;
    return SRDC_OK;
}

/* ----------------------------------------------------------------------------
 * Core SPAK v1 writer
 * ---------------------------------------------------------------------------- */
typedef struct {
    uint32_t hash;
    uint32_t offset;
    uint32_t size;
    const char *key;
} PakIdx;

static int pak_idx_cmp(const void *a, const void *b) {
    const PakIdx *ia = (const PakIdx *)a;
    const PakIdx *ib = (const PakIdx *)b;
    if (ia->hash < ib->hash) return -1;
    if (ia->hash > ib->hash) return 1;
    return 0;
}

int srdc_pak_write_entries(const char *out_path,
                           const SrdcPakInput *entries, uint32_t num_entries,
                           const char *const *dirs, uint32_t num_dirs,
                           SrdcPakStats *stats, SrdcProgressFn cb, void *userdata) {
    PakIdx *idx = NULL;
    uint32_t *offsets = NULL;
    uint32_t *sizes = NULL;
    uint8_t *hdr = NULL;
    FILE *fp = NULL;
    uint32_t hdr_sz, off, i;
    uint8_t zeros[32];
    int err = SRDC_OK;

    if (!out_path || (!entries && num_entries > 0) || (!dirs && num_dirs > 0) || num_dirs > 64)
        return SRDC_ERR_ARG;

    memset(zeros, 0, sizeof(zeros));
    idx = (PakIdx *)calloc(num_entries ? num_entries : 1, sizeof(PakIdx));
    offsets = (uint32_t *)calloc(num_entries ? num_entries : 1, sizeof(uint32_t));
    sizes   = (uint32_t *)calloc(num_entries ? num_entries : 1, sizeof(uint32_t));
    hdr_sz = 16u + 64u * num_dirs;
    hdr = (uint8_t *)calloc(1, hdr_sz);
    if (!idx || !offsets || !sizes || !hdr) {
        err = SRDC_ERR_NOMEM;
        goto cleanup;
    }

    /* Measure sizes & assign 32-byte aligned offsets */
    off = (hdr_sz + 12u * num_entries + 31u) & ~31u;
    for (i = 0; i < num_entries; i++) {
        uint32_t sz;
        if (!entries[i].key) {
            err = SRDC_ERR_ARG;
            goto cleanup;
        }
        if (entries[i].disk_path) {
            struct stat st;
            if (stat(entries[i].disk_path, &st) != 0) {
                err = SRDC_ERR_IO;
                goto cleanup;
            }
            sz = (uint32_t)st.st_size;
        } else {
            sz = entries[i].size;
        }
        offsets[i] = off;
        sizes[i]   = sz;
        idx[i].hash   = srdc_fnv1a32(entries[i].key);
        idx[i].offset = off;
        idx[i].size   = sz;
        idx[i].key    = entries[i].key;
        off = (off + sz + 31u) & ~31u;
    }

    /* Sort index by FNV-1a hash and reject collisions */
    if (num_entries > 1) {
        qsort(idx, num_entries, sizeof(PakIdx), pak_idx_cmp);
        for (i = 1; i < num_entries; i++) {
            if (idx[i].hash == idx[i - 1].hash) {
                err = SRDC_ERR_COLLISION;
                goto cleanup;
            }
        }
    }

    /* Build header */
    memcpy(hdr + 0, "SPAK", 4);
    wr32le(hdr + 4, 1u);
    wr32le(hdr + 8, num_entries);
    wr32le(hdr + 12, num_dirs);
    for (i = 0; i < num_dirs; i++) {
        size_t dl = strlen(dirs[i]);
        if (dl > 63) dl = 63;
        memcpy(hdr + 16u + i * 64u, dirs[i], dl);
    }

    fp = fopen(out_path, "wb");
    if (!fp) {
        err = SRDC_ERR_IO;
        goto cleanup;
    }

    if (fwrite(hdr, 1, hdr_sz, fp) != hdr_sz) {
        err = SRDC_ERR_IO;
        goto cleanup;
    }

    /* Write sorted index */
    for (i = 0; i < num_entries; i++) {
        uint8_t rec[12];
        wr32le(rec + 0, idx[i].hash);
        wr32le(rec + 4, idx[i].offset);
        wr32le(rec + 8, idx[i].size);
        if (fwrite(rec, 1, 12, fp) != 12) {
            err = SRDC_ERR_IO;
            goto cleanup;
        }
    }

    /* Write blobs at exact 32-byte aligned offsets in load order */
    {
        uint32_t cur_pos = hdr_sz + 12u * num_entries;
        for (i = 0; i < num_entries; i++) {
            uint32_t pad = offsets[i] - cur_pos;
            if (pad > 0) {
                if (fwrite(zeros, 1, pad, fp) != pad) { err = SRDC_ERR_IO; goto cleanup; }
                cur_pos += pad;
            }
            if (entries[i].disk_path) {
                uint8_t *buf = NULL;
                uint32_t bsz = 0;
                err = read_entire_file(entries[i].disk_path, &buf, &bsz);
                if (err != SRDC_OK) goto cleanup;
                if (bsz != sizes[i] || (bsz > 0 && fwrite(buf, 1, bsz, fp) != bsz)) {
                    free(buf);
                    err = SRDC_ERR_IO;
                    goto cleanup;
                }
                free(buf);
                cur_pos += bsz;
            } else if (sizes[i] > 0) {
                if (!entries[i].data || fwrite(entries[i].data, 1, sizes[i], fp) != sizes[i]) {
                    err = SRDC_ERR_IO;
                    goto cleanup;
                }
                cur_pos += sizes[i];
            }
            if (cb && ((i & 63u) == 0 || i + 1u == num_entries)) {
                if (cb("mkpak", i + 1u, num_entries, entries[i].key, userdata) != 0) {
                    err = SRDC_ERR_CANCELLED;
                    goto cleanup;
                }
            }
        }
        /* Match mkpak.py exact file end (no trailing padding after final blob) */
        if (stats) {
            stats->num_files   = num_entries;
            stats->num_dirs    = num_dirs;
            stats->total_bytes = cur_pos;
        }
    }

cleanup:
    if (fp) fclose(fp);
    if (err != SRDC_OK && out_path) remove(out_path);
    free(idx);
    free(offsets);
    free(sizes);
    free(hdr);
    return err;
}

/* ----------------------------------------------------------------------------
 * Directory scanner & load-order builder (matches tools/dreamcast/mkpak.py)
 * ---------------------------------------------------------------------------- */
typedef struct {
    char *key;
    char *path;
} FilePair;

typedef struct {
    FilePair *items;
    uint32_t  count;
    uint32_t  cap;
} PairList;

typedef struct {
    char    **items;
    uint32_t  count;
    uint32_t  cap;
} StrList;

static int strlist_push(StrList *l, const char *s) {
    char *dup;
    if (l->count >= l->cap) {
        uint32_t cap = l->cap ? l->cap * 2u : 64u;
        char **p = (char **)realloc(l->items, (size_t)cap * sizeof(char *));
        if (!p) return SRDC_ERR_NOMEM;
        l->items = p;
        l->cap = cap;
    }
    dup = xstrdup(s);
    if (!dup) return SRDC_ERR_NOMEM;
    l->items[l->count++] = dup;
    return SRDC_OK;
}

static void strlist_free(StrList *l) {
    uint32_t i;
    for (i = 0; i < l->count; i++) free(l->items[i]);
    free(l->items);
    memset(l, 0, sizeof(*l));
}

static int pairlist_push(PairList *l, const char *key, const char *path) {
    char *dk, *dp;
    if (l->count >= l->cap) {
        uint32_t cap = l->cap ? l->cap * 2u : 256u;
        FilePair *p = (FilePair *)realloc(l->items, (size_t)cap * sizeof(FilePair));
        if (!p) return SRDC_ERR_NOMEM;
        l->items = p;
        l->cap = cap;
    }
    dk = xstrdup(key);
    dp = xstrdup(path);
    if (!dk || !dp) { free(dk); free(dp); return SRDC_ERR_NOMEM; }
    l->items[l->count].key  = dk;
    l->items[l->count].path = dp;
    l->count++;
    return SRDC_OK;
}

static void pairlist_free(PairList *l) {
    uint32_t i;
    for (i = 0; i < l->count; i++) {
        free(l->items[i].key);
        free(l->items[i].path);
    }
    free(l->items);
    memset(l, 0, sizeof(*l));
}

static int file_load_priority(const char *name) {
    if (strcmp(name, "frames.bin") == 0) return 0;
    if (strcmp(name, "palettes.bin") == 0) return 2;
    return 3;
}

static int cmp_str_ptr(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int cmp_filename_load_order(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    int pa = file_load_priority(sa);
    int pb = file_load_priority(sb);
    if (pa != pb) return pa - pb;
    return strcmp(sa, sb);
}

static int matches_loose_ext(const char *fname, const char *csv) {
    const char *p = csv;
    if (!csv || !csv[0]) return 0;
    while (*p) {
        const char *q = strchr(p, ',');
        size_t elen = q ? (size_t)(q - p) : strlen(p);
        if (elen > 0) {
            size_t flen = strlen(fname);
            if (flen >= elen && memcmp(fname + flen - elen, p, elen) == 0)
                return 1;
        }
        if (!q) break;
        p = q + 1;
    }
    return 0;
}

static int join_path(char *out, size_t cap, const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    if (la == 0) {
        if (lb + 1 > cap) return -1;
        memcpy(out, b, lb + 1);
        return 0;
    }
    if (la + 1 + lb + 1 > cap) return -1;
    memcpy(out, a, la);
    out[la] = '/';
    memcpy(out + la + 1, b, lb + 1);
    return 0;
}

static int walk_collect_dirs(const char *base_dir, const char *rel_dir, StrList *all_dirs) {
    char full[1024];
    DIR *d;
    struct dirent *ent;
    StrList subdirs = {0};
    uint32_t i;
    int err = SRDC_OK;

    if (rel_dir[0]) {
        if (join_path(full, sizeof(full), base_dir, rel_dir) != 0) return SRDC_ERR_FORMAT;
    } else {
        if (strlen(base_dir) >= sizeof(full)) return SRDC_ERR_FORMAT;
        strcpy(full, base_dir);
    }

    d = opendir(full);
    if (!d)
        return SRDC_OK;

    err = strlist_push(all_dirs, rel_dir);
    if (err != SRDC_OK) { closedir(d); return err; }

    while ((ent = readdir(d)) != NULL) {
        char sub_full[1024], sub_rel[1024];
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        if (join_path(sub_full, sizeof(sub_full), full, ent->d_name) != 0)
            continue;
        if (dir_exists(sub_full)) {
            if (join_path(sub_rel, sizeof(sub_rel), rel_dir, ent->d_name) != 0)
                continue;
            err = strlist_push(&subdirs, sub_rel);
            if (err != SRDC_OK) break;
        }
    }
    closedir(d);

    if (err == SRDC_OK && subdirs.count > 1)
        qsort(subdirs.items, subdirs.count, sizeof(char *), cmp_str_ptr);

    for (i = 0; err == SRDC_OK && i < subdirs.count; i++)
        err = walk_collect_dirs(base_dir, subdirs.items[i], all_dirs);

    strlist_free(&subdirs);
    return err;
}

static int pair_find_key(const PairList *l, const char *key) {
    uint32_t i;
    for (i = 0; i < l->count; i++)
        if (strcmp(l->items[i].key, key) == 0)
            return (int)i;
    return -1;
}

static void prune_empty_dirs_recursive(const char *path) {
    DIR *d = opendir(path);
    struct dirent *ent;
    if (!d) return;
    while ((ent = readdir(d)) != NULL) {
        char sub[1024];
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        if (join_path(sub, sizeof(sub), path, ent->d_name) == 0 && dir_exists(sub))
            prune_empty_dirs_recursive(sub);
    }
    closedir(d);
    srdc_rmdir(path);
}

int srdc_pak_pack_dirs(const char *disc_dir, const char *out_path,
                       const char *const *subdirs, uint32_t num_subdirs,
                       uint32_t flags, const char *loose_exts_csv,
                       SrdcPakStats *stats, SrdcProgressFn cb, void *userdata) {
    PairList raw = {0};
    PairList ordered = {0};
    StrList skipped = {0};
    char **dir_prefixes = NULL;
    SrdcPakInput *inputs = NULL;
    uint32_t s, i;
    int err = SRDC_OK;

    if (!disc_dir || !out_path || !subdirs || num_subdirs == 0 || num_subdirs > 64)
        return SRDC_ERR_ARG;

    dir_prefixes = (char **)calloc(num_subdirs, sizeof(char *));
    if (!dir_prefixes) return SRDC_ERR_NOMEM;

    for (s = 0; s < num_subdirs; s++) {
        StrList dir_list = {0};
        char sd_clean[256];
        size_t sl;
        uint32_t di;

        snprintf(sd_clean, sizeof(sd_clean), "%s", subdirs[s]);
        sl = strlen(sd_clean);
        while (sl > 0 && (sd_clean[sl - 1] == '/' || sd_clean[sl - 1] == '\\'))
            sd_clean[--sl] = '\0';

        dir_prefixes[s] = (char *)malloc(sl + 2);
        if (!dir_prefixes[s]) { err = SRDC_ERR_NOMEM; goto cleanup; }
        memcpy(dir_prefixes[s], sd_clean, sl);
        dir_prefixes[s][sl] = '/';
        dir_prefixes[s][sl + 1] = '\0';

        err = walk_collect_dirs(disc_dir, sd_clean, &dir_list);
        if (err != SRDC_OK) { strlist_free(&dir_list); goto cleanup; }

        /* Match Python sorted(os.walk(root)) exact directory ordering */
        if (dir_list.count > 1)
            qsort(dir_list.items, dir_list.count, sizeof(char *), cmp_str_ptr);

        for (di = 0; di < dir_list.count; di++) {
            char cur_dir[1024];
            DIR *d;
            struct dirent *ent;
            StrList fnames = {0};
            uint32_t fi;

            if (join_path(cur_dir, sizeof(cur_dir), disc_dir, dir_list.items[di]) != 0) continue;
            d = opendir(cur_dir);
            if (!d) continue;
            while ((ent = readdir(d)) != NULL) {
                char fp[1024];
                if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
                    continue;
                if (join_path(fp, sizeof(fp), cur_dir, ent->d_name) == 0 && file_exists(fp)) {
                    err = strlist_push(&fnames, ent->d_name);
                    if (err != SRDC_OK) break;
                }
            }
            closedir(d);
            if (err != SRDC_OK) { strlist_free(&fnames); strlist_free(&dir_list); goto cleanup; }

            if (fnames.count > 1)
                qsort(fnames.items, fnames.count, sizeof(char *), cmp_filename_load_order);

            for (fi = 0; fi < fnames.count; fi++) {
                const char *fn = fnames.items[fi];
                char full_p[1024], rel_k[1024];
                if (str_ends_with(fn, ".pak"))
                    continue;
                if (matches_loose_ext(fn, loose_exts_csv))
                    continue;
                if (join_path(full_p, sizeof(full_p), cur_dir, fn) != 0 ||
                    join_path(rel_k, sizeof(rel_k), dir_list.items[di], fn) != 0)
                    continue;

                if ((flags & SRDC_PAK_SKIP_ARGB_WITH_PT4) &&
                    str_starts_with(fn, "atlas") && str_ends_with(fn, ".argb1555")) {
                    char pt4_p[1024];
                    char pt4_nm[256];
                    size_t stem = strlen(fn) - strlen(".argb1555");
                    if (stem + 5 < sizeof(pt4_nm)) {
                        memcpy(pt4_nm, fn, stem);
                        memcpy(pt4_nm + stem, ".pt4", 5);
                        if (join_path(pt4_p, sizeof(pt4_p), cur_dir, pt4_nm) == 0 && file_exists(pt4_p)) {
                            err = strlist_push(&skipped, full_p);
                            if (err != SRDC_OK) { strlist_free(&fnames); strlist_free(&dir_list); goto cleanup; }
                            continue;
                        }
                    }
                }
                err = pairlist_push(&raw, rel_k, full_p);
                if (err != SRDC_OK) { strlist_free(&fnames); strlist_free(&dir_list); goto cleanup; }
            }
            strlist_free(&fnames);
        }
        strlist_free(&dir_list);
    }

    /* Reorder: place objects/hbx/<id>.hbx right after sprites/<id>/frames.bin (matches mkpak.py) */
    for (i = 0; i < raw.count; i++) {
        const char *k = raw.items[i].key;
        if (str_starts_with(k, "objects/hbx/") && str_ends_with(k, ".hbx")) {
            char spr_key[512];
            size_t id_len = strlen(k) - 12u - 4u;
            snprintf(spr_key, sizeof(spr_key), "sprites/%.*s/frames.bin", (int)id_len, k + 12);
            if (pair_find_key(&raw, spr_key) >= 0)
                continue;
        }
        err = pairlist_push(&ordered, k, raw.items[i].path);
        if (err != SRDC_OK) goto cleanup;

        if (str_starts_with(k, "sprites/") && str_ends_with(k, "/frames.bin")) {
            char hbx_key[512];
            size_t id_len = strlen(k) - 8u - 11u;
            int hi;
            snprintf(hbx_key, sizeof(hbx_key), "objects/hbx/%.*s.hbx", (int)id_len, k + 8);
            hi = pair_find_key(&raw, hbx_key);
            if (hi >= 0) {
                err = pairlist_push(&ordered, raw.items[hi].key, raw.items[hi].path);
                if (err != SRDC_OK) goto cleanup;
            }
        }
    }

    inputs = (SrdcPakInput *)calloc(ordered.count ? ordered.count : 1, sizeof(SrdcPakInput));
    if (!inputs) { err = SRDC_ERR_NOMEM; goto cleanup; }
    for (i = 0; i < ordered.count; i++) {
        inputs[i].key = ordered.items[i].key;
        inputs[i].disk_path = ordered.items[i].path;
    }

    err = srdc_pak_write_entries(out_path, inputs, ordered.count,
                                 (const char *const *)dir_prefixes, num_subdirs,
                                 stats, cb, userdata);
    if (err != SRDC_OK) goto cleanup;
    if (stats)
        stats->num_skipped = skipped.count;

    if (flags & SRDC_PAK_DROP_PACKED) {
        for (i = 0; i < ordered.count; i++)
            remove(ordered.items[i].path);
        for (i = 0; i < skipped.count; i++)
            remove(skipped.items[i]);
        for (s = 0; s < num_subdirs; s++) {
            char sd_path[1024];
            snprintf(sd_path, sizeof(sd_path), "%s/%s", disc_dir, subdirs[s]);
            prune_empty_dirs_recursive(sd_path);
        }
    }

cleanup:
    free(inputs);
    pairlist_free(&ordered);
    pairlist_free(&raw);
    strlist_free(&skipped);
    if (dir_prefixes) {
        for (s = 0; s < num_subdirs; s++) free(dir_prefixes[s]);
        free(dir_prefixes);
    }
    return err;
}

int srdc_pak_pack_stages(const char *disc_dir, const char *preload_txt,
                         const char *stages_dir, const char *out_dir,
                         uint32_t *out_num_packs, SrdcProgressFn cb, void *userdata) {
    FILE *fp;
    char line[4096];
    uint32_t n_packs = 0;
    const char *dirs[2] = { "sprites/", "objects/hbx/" };
    int err = SRDC_OK;

    if (!disc_dir || !preload_txt || !stages_dir || !out_dir)
        return SRDC_ERR_ARG;
    srdc_mkdir(out_dir);

    fp = fopen(preload_txt, "r");
    if (!fp) return SRDC_ERR_IO;

    while (fgets(line, sizeof(line), fp)) {
        char *toks[256];
        int nt = 0;
        char *p = line;
        char lv_path[1024], out_pak[1024];
        FILE *lvf;
        uint8_t lv_hdr[9];
        uint8_t sid;
        PairList files = {0};
        SrdcPakInput *inputs = NULL;
        int ti;
        uint32_t fi;

        while (*p && nt < 256) {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
            if (!*p) break;
            toks[nt++] = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
            if (*p) *p++ = '\0';
        }
        if (nt < 3 || strcmp(toks[0], "res") != 0 || strcmp(toks[2], "preload") != 0)
            continue;

        snprintf(lv_path, sizeof(lv_path), "%s/%s/level.bin", stages_dir, toks[1]);
        lvf = fopen(lv_path, "rb");
        if (!lvf) continue;
        if (fread(lv_hdr, 1, 9, lvf) != 9) { fclose(lvf); continue; }
        fclose(lvf);
        sid = lv_hdr[8];

        for (ti = 3; ti < nt; ti++) {
            const char *res_id = toks[ti];
            char sp_dir[1024];
            DIR *d;
            struct dirent *ent;
            StrList fnames = {0};

            snprintf(sp_dir, sizeof(sp_dir), "%s/sprites/%s", disc_dir, res_id);
            d = opendir(sp_dir);
            if (!d) continue;
            while ((ent = readdir(d)) != NULL) {
                char full_p[1024];
                if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
                    continue;
                if (join_path(full_p, sizeof(full_p), sp_dir, ent->d_name) == 0 && file_exists(full_p))
                    strlist_push(&fnames, ent->d_name);
            }
            closedir(d);

            if (fnames.count > 1)
                qsort(fnames.items, fnames.count, sizeof(char *), cmp_filename_load_order);

            for (fi = 0; fi < fnames.count; fi++) {
                const char *nm = fnames.items[fi];
                char full_p[1024], rel_k[512];
                if (str_ends_with(nm, ".argb1555")) {
                    char pt4_p[1024], pt4_nm[256];
                    size_t stem = strlen(nm) - 9u;
                    if (stem + 5 < sizeof(pt4_nm)) {
                        memcpy(pt4_nm, nm, stem);
                        memcpy(pt4_nm + stem, ".pt4", 5);
                        if (join_path(pt4_p, sizeof(pt4_p), sp_dir, pt4_nm) == 0 && file_exists(pt4_p))
                            continue;
                    }
                }
                if (join_path(full_p, sizeof(full_p), sp_dir, nm) != 0)
                    continue;
                snprintf(rel_k, sizeof(rel_k), "sprites/%s/%s", res_id, nm);
                pairlist_push(&files, rel_k, full_p);

                if (strcmp(nm, "frames.bin") == 0) {
                    char hbx_p[1024], hbx_k[512];
                    snprintf(hbx_p, sizeof(hbx_p), "%s/objects/hbx/%s.hbx", disc_dir, res_id);
                    if (file_exists(hbx_p)) {
                        snprintf(hbx_k, sizeof(hbx_k), "objects/hbx/%s.hbx", res_id);
                        pairlist_push(&files, hbx_k, hbx_p);
                    }
                }
            }
            strlist_free(&fnames);
        }

        inputs = (SrdcPakInput *)calloc(files.count ? files.count : 1, sizeof(SrdcPakInput));
        if (!inputs) { pairlist_free(&files); err = SRDC_ERR_NOMEM; break; }
        for (fi = 0; fi < files.count; fi++) {
            inputs[fi].key = files.items[fi].key;
            inputs[fi].disk_path = files.items[fi].path;
        }
        snprintf(out_pak, sizeof(out_pak), "%s/stage%02u.pak", out_dir, (unsigned)sid);
        err = srdc_pak_write_entries(out_pak, inputs, files.count, dirs, 2, NULL, NULL, NULL);
        free(inputs);
        pairlist_free(&files);
        if (err != SRDC_OK) break;
        n_packs++;
        if (cb && cb("mkpak-stages", n_packs, 26, toks[1], userdata) != 0) {
            err = SRDC_ERR_CANCELLED;
            break;
        }
    }

    fclose(fp);
    if (out_num_packs) *out_num_packs = n_packs;
    return err;
}

int srdc_pak_inspect(const char *pak_path, SrdcPakStats *stats) {
    FILE *f;
    uint8_t hdr[16];
    uint32_t ver, n_files, n_dirs, i, prev_hash = 0;
    long total_sz;
    uint8_t *idx_raw;
    int err = SRDC_OK;

    if (!pak_path) return SRDC_ERR_ARG;
    f = fopen(pak_path, "rb");
    if (!f) return SRDC_ERR_IO;
    if (fseek(f, 0, SEEK_END) != 0 || (total_sz = ftell(f)) < 16) {
        fclose(f);
        return SRDC_ERR_FORMAT;
    }
    fseek(f, 0, SEEK_SET);
    if (fread(hdr, 1, 16, f) != 16 || memcmp(hdr, "SPAK", 4) != 0) {
        fclose(f);
        return SRDC_ERR_FORMAT;
    }
    ver     = rd32le(hdr + 4);
    n_files = rd32le(hdr + 8);
    n_dirs  = rd32le(hdr + 12);
    if (ver != 1u || n_dirs > 64u ||
        (uint64_t)16u + (uint64_t)64u * n_dirs + (uint64_t)12u * n_files > (uint64_t)total_sz) {
        fclose(f);
        return SRDC_ERR_FORMAT;
    }

    fseek(f, (long)(16u + 64u * n_dirs), SEEK_SET);
    idx_raw = (uint8_t *)malloc(n_files ? (size_t)n_files * 12u : 1);
    if (!idx_raw) { fclose(f); return SRDC_ERR_NOMEM; }
    if (n_files > 0 && fread(idx_raw, 12, n_files, f) != n_files) {
        free(idx_raw);
        fclose(f);
        return SRDC_ERR_IO;
    }
    fclose(f);

    for (i = 0; i < n_files; i++) {
        uint32_t h = rd32le(idx_raw + i * 12u);
        uint32_t o = rd32le(idx_raw + i * 12u + 4u);
        uint32_t s = rd32le(idx_raw + i * 12u + 8u);
        if (i > 0 && h <= prev_hash) { err = SRDC_ERR_FORMAT; break; }
        if ((uint64_t)o + (uint64_t)s > (uint64_t)total_sz) { err = SRDC_ERR_FORMAT; break; }
        prev_hash = h;
    }
    free(idx_raw);

    if (err == SRDC_OK && stats) {
        memset(stats, 0, sizeof(*stats));
        stats->num_files   = n_files;
        stats->num_dirs    = n_dirs;
        stats->total_bytes = (uint64_t)total_sz;
    }
    return err;
}
