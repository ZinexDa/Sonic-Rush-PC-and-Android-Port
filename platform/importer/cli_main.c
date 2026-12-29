/* Test CLI for platform/importer (srdc_importer C library). */
#include "srdc_importer.h"
#include "launcher_art.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <fcntl.h>
#include <io.h>
#endif

static int progress_cb(const char *stage, uint32_t cur, uint32_t total, const char *item, void *user) {
    (void)user;
    if (cur == total || (total > 0 && cur % 16 == 0))
        printf("[%s] %u/%u %s\n", stage, cur, total, item ? item : "");
    return 0;
}

static uint8_t *read_host_file(const char *path, uint32_t *out_sz) {
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *b;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0) { fclose(f); return NULL; }
    fseek(f, 0, SEEK_SET);
    b = (uint8_t *)malloc(sz > 0 ? (size_t)sz : 1);
    if (!b) { fclose(f); return NULL; }
    if (sz > 0 && fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); fclose(f); return NULL; }
    fclose(f);
    *out_sz = (uint32_t)sz;
    return b;
}

static int cmd_inspect(int argc, char **argv) {
    const char *rom_path;
    const char *cmp_dir = NULL;
    int verify_sha1 = 1;
    int list_files = 0;
    SrdcNdsRom *rom = NULL;
    SrdcNdsInfo info;
    char sha1_hex[41] = "";
    int err, i;

    if (argc < 1) {
        fprintf(stderr, "Usage: srdc_import_cli inspect <rom.nds> [--no-sha1] [--list] [--compare-dir <extract/eur>]\n");
        return 2;
    }
    rom_path = argv[0];
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--no-sha1") == 0) verify_sha1 = 0;
        else if (strcmp(argv[i], "--list") == 0) list_files = 1;
        else if (strcmp(argv[i], "--compare-dir") == 0 && i + 1 < argc) cmp_dir = argv[++i];
    }

    err = srdc_nds_open_path(rom_path, &rom);
    if (err != SRDC_OK) {
        fprintf(stderr, "Failed to open ROM '%s': %s (%d)\n", rom_path, srdc_strerror(err), err);
        return 1;
    }

    srdc_nds_get_info(rom, &info);
    printf("Title:    %s\n", info.title);
    printf("Code:     %s (maker %s, rev %u)\n", info.game_code, info.maker_code, (unsigned)info.rom_version);
    printf("ARM9:     off=0x%08X ram=0x%08X size=%u B\n", info.arm9_offset, info.arm9_ram_addr, info.arm9_size);
    printf("Overlays: %u (table off=0x%08X size=%u B)\n", info.num_overlays, info.arm9_ovt_offset, info.arm9_ovt_size);
    printf("NitroFS:  %u files (FNT=0x%08X/%u B, FAT=0x%08X/%u B)\n",
           info.num_files, info.fnt_offset, info.fnt_size, info.fat_offset, info.fat_size);

    err = srdc_nds_validate_sonic_rush(rom, verify_sha1, sha1_hex, NULL, NULL);
    if (verify_sha1)
        printf("SHA-1:    %s (%s)\n", sha1_hex, err == SRDC_OK ? "MATCH" : srdc_strerror(err));
    if (err != SRDC_OK) {
        fprintf(stderr, "Validation failed: %s\n", srdc_strerror(err));
        srdc_nds_close(rom);
        return 1;
    }

    if (list_files) {
        uint32_t fi, n = srdc_nds_file_count(rom);
        for (fi = 0; fi < n; fi++) {
            SrdcNdsFileEntry e;
            srdc_nds_get_file_entry(rom, fi, &e);
            printf("  [%4u] 0x%08X %8u B  %s\n", e.file_id, e.rom_offset, e.size, e.path);
        }
    }

    if (cmp_dir) {
        char p[1024];
        uint8_t *a = NULL, *b = NULL;
        uint32_t asz = 0, bsz = 0;
        uint32_t fi, n = srdc_nds_file_count(rom);
        uint32_t matched = 0, mismatches = 0;

        /* Compare arm9.bin prefix */
        snprintf(p, sizeof(p), "%s/arm9/arm9.bin", cmp_dir);
        b = read_host_file(p, &bsz);
        if (b && srdc_nds_read_arm9(rom, &a, &asz) == SRDC_OK) {
            if (asz >= bsz && memcmp(a, b, bsz) == 0)
                printf("Compare arm9.bin: OK (%u B prefix matches dsd exactly)\n", bsz);
            else {
                printf("Compare arm9.bin: MISMATCH (rom=%u dsd=%u)\n", asz, bsz);
                mismatches++;
            }
        } else {
            printf("Compare arm9.bin: SKIP/ERR\n");
            mismatches++;
        }
        srdc_free(a); free(b); a = b = NULL;

        /* Compare overlays */
        for (fi = 0; fi < info.num_overlays; fi++) {
            snprintf(p, sizeof(p), "%s/arm9_overlays/ov%03u.bin", cmp_dir, fi);
            b = read_host_file(p, &bsz);
            if (b && srdc_nds_read_overlay(rom, fi, &a, &asz) == SRDC_OK && asz == bsz && memcmp(a, b, bsz) == 0) {
                printf("Compare ov%03u.bin: OK (%u B exact match)\n", fi, bsz);
            } else {
                printf("Compare ov%03u.bin: MISMATCH (rom=%u dsd=%u)\n", fi, asz, bsz);
                mismatches++;
            }
            srdc_free(a); free(b); a = b = NULL;
        }

        /* Compare every NitroFS file byte-for-byte */
        for (fi = 0; fi < n; fi++) {
            SrdcNdsFileEntry e;
            srdc_nds_get_file_entry(rom, fi, &e);
            snprintf(p, sizeof(p), "%s/files/%s", cmp_dir, e.path);
            b = read_host_file(p, &bsz);
            if (!b) {
                fprintf(stderr, "  MISSING in dsd dir: %s\n", e.path);
                mismatches++;
                continue;
            }
            if (srdc_nds_read_file_id(rom, e.file_id, &a, &asz) != SRDC_OK ||
                asz != bsz || (bsz > 0 && memcmp(a, b, bsz) != 0)) {
                fprintf(stderr, "  MISMATCH: %s (rom=%u dsd=%u)\n", e.path, asz, bsz);
                mismatches++;
            } else {
                matched++;
            }
            srdc_free(a); free(b); a = b = NULL;
        }
        printf("Compare NitroFS: %u/%u files matched byte-for-byte (%u mismatches)\n", matched, n, mismatches);
        if (mismatches != 0) {
            srdc_nds_close(rom);
            return 1;
        }
    }

    srdc_nds_close(rom);
    return 0;
}

static int cmd_extract_file(int argc, char **argv) {
    SrdcNdsRom *rom = NULL;
    uint8_t *data = NULL;
    uint32_t size = 0;
    FILE *f;
    int err;
    if (argc < 3) {
        fprintf(stderr, "Usage: srdc_import_cli extract-file <rom.nds> <nitro_path> <out_file>\n");
        return 2;
    }
    err = srdc_nds_open_path(argv[0], &rom);
    if (err != SRDC_OK) { fprintf(stderr, "open failed: %s\n", srdc_strerror(err)); return 1; }
    err = srdc_nds_read_file(rom, argv[1], &data, &size);
    srdc_nds_close(rom);
    if (err != SRDC_OK) { fprintf(stderr, "read '%s' failed: %s\n", argv[1], srdc_strerror(err)); return 1; }
    f = fopen(argv[2], "wb");
    if (!f || (size > 0 && fwrite(data, 1, size, f) != size)) {
        if (f) fclose(f);
        srdc_free(data);
        fprintf(stderr, "write '%s' failed\n", argv[2]);
        return 1;
    }
    fclose(f);
    srdc_free(data);
    printf("Extracted %s -> %s (%u bytes)\n", argv[1], argv[2], size);
    return 0;
}

static int cmd_mkpak(int argc, char **argv) {
    const char *disc_dir, *out_pak;
    const char *subdirs[64];
    uint32_t n_sub = 0, flags = 0;
    const char *loose = NULL;
    SrdcPakStats st;
    int i, err;

    if (argc < 3) {
        fprintf(stderr, "Usage: srdc_import_cli mkpak <disc_dir> <out.pak> <subdir...> [--skip-argb-with-pt4] [--loose-ext=.csp] [--drop-packed]\n");
        return 2;
    }
    disc_dir = argv[0];
    out_pak  = argv[1];
    for (i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--skip-argb-with-pt4") == 0) flags |= SRDC_PAK_SKIP_ARGB_WITH_PT4;
        else if (strcmp(argv[i], "--drop-packed") == 0) flags |= SRDC_PAK_DROP_PACKED;
        else if (strncmp(argv[i], "--loose-ext=", 12) == 0) loose = argv[i] + 12;
        else if (n_sub < 64) subdirs[n_sub++] = argv[i];
    }

    err = srdc_pak_pack_dirs(disc_dir, out_pak, subdirs, n_sub, flags, loose, &st, progress_cb, NULL);
    if (err != SRDC_OK) {
        fprintf(stderr, "mkpak failed: %s (%d)\n", srdc_strerror(err), err);
        return 1;
    }
    printf("mkpak: %s (%u files, %u dirs, %llu bytes, %u argb skipped)\n",
           out_pak, st.num_files, st.num_dirs, (unsigned long long)st.total_bytes, st.num_skipped);
    return 0;
}

static int cmd_mkpak_stages(int argc, char **argv) {
    uint32_t n_packs = 0;
    int err;
    if (argc < 4) {
        fprintf(stderr, "Usage: srdc_import_cli mkpak-stages <disc_dir> <preload.txt> <stages_dir> <out_dir>\n");
        return 2;
    }
    err = srdc_pak_pack_stages(argv[0], argv[1], argv[2], argv[3], &n_packs, NULL, NULL);
    if (err != SRDC_OK) {
        fprintf(stderr, "mkpak-stages failed: %s (%d)\n", srdc_strerror(err), err);
        return 1;
    }
    printf("mkpak-stages: wrote %u stage packs to %s\n", n_packs, argv[3]);
    return 0;
}

static int cmd_verify_pak(int argc, char **argv) {
    SrdcPakStats sa, sb;
    int err;
    if (argc < 1) {
        fprintf(stderr, "Usage: srdc_import_cli verify-pak <a.pak> [b.pak]\n");
        return 2;
    }
    err = srdc_pak_inspect(argv[0], &sa);
    if (err != SRDC_OK) {
        fprintf(stderr, "verify-pak '%s' FAILED: %s\n", argv[0], srdc_strerror(err));
        return 1;
    }
    printf("verify-pak '%s': OK (%u files, %u dirs, %llu bytes)\n",
           argv[0], sa.num_files, sa.num_dirs, (unsigned long long)sa.total_bytes);

    if (argc >= 2) {
        uint32_t asz = 0, bsz = 0;
        uint8_t *a, *b;
        err = srdc_pak_inspect(argv[1], &sb);
        if (err != SRDC_OK) {
            fprintf(stderr, "verify-pak '%s' FAILED: %s\n", argv[1], srdc_strerror(err));
            return 1;
        }
        a = read_host_file(argv[0], &asz);
        b = read_host_file(argv[1], &bsz);
        if (!a || !b) {
            free(a); free(b);
            fprintf(stderr, "Failed to read pak files for comparison\n");
            return 1;
        }
        if (asz == bsz && memcmp(a, b, asz) == 0) {
            printf("Compare '%s' vs '%s': EXACT BYTE-FOR-BYTE MATCH (%u bytes)\n", argv[0], argv[1], asz);
        } else {
            printf("Compare '%s' vs '%s': DIFFERENT (a=%u B / %u files, b=%u B / %u files)\n",
                   argv[0], argv[1], asz, sa.num_files, bsz, sb.num_files);
            free(a); free(b);
            return 1;
        }
        free(a); free(b);
    }
    return 0;
}

typedef struct {
    uint32_t exact;
    uint32_t equiv_texorder;
    uint32_t same_size_diff;
    uint32_t diff_size;
    uint32_t missing_ref;
} CmpStats;

static int is_dir_path(const char *p) {
    struct stat st;
    return (stat(p, &st) == 0 && S_ISDIR(st.st_mode));
}

static int text_eq_ignore_cr(const uint8_t *a, uint32_t alen, const uint8_t *b, uint32_t blen) {
    uint32_t ia = 0, ib = 0;
    while (ia < alen || ib < blen) {
        while (ia < alen && a[ia] == '\r') ia++;
        while (ib < blen && b[ib] == '\r') ib++;
        if (ia == alen && ib == blen) return 1;
        if (ia == alen || ib == blen || a[ia] != b[ib]) return 0;
        ia++; ib++;
    }
    return 1;
}

static void cli_join(char *dst, size_t cap, const char *a, const char *b) {
    size_t la = a ? strlen(a) : 0, lb = b ? strlen(b) : 0, p = 0;
    if (!cap) return;
    if (la) {
        size_t n = la < cap - 1 ? la : cap - 1;
        memcpy(dst, a, n); p = n;
        if (p < cap - 1 && dst[p - 1] != '/' && dst[p - 1] != '\\') dst[p++] = '/';
    }
    if (lb && p < cap - 1) {
        size_t n = lb < cap - 1 - p ? lb : cap - 1 - p;
        memcpy(dst + p, b, n); p += n;
    }
    dst[p] = '\0';
}

typedef struct {
    uint8_t *buf;
    uint32_t len;
    uint32_t nfiles;
    uint32_t idx_off;
} PakRef;

static uint32_t cli_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t cli_rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* Check whether two equal-sized DCM1 v2 files are 100% identical except for the
 * order of appended pattern textures (Python matanim.py iterates set(m["frames"])). */
static int dcm_equiv_texorder(const uint8_t *g, uint32_t gsz, const uint8_t *r, uint32_t rsz) {
    if (gsz != rsz || gsz < 148u) return 0;
    if (memcmp(g, "DCM1", 4) != 0 || memcmp(r, "DCM1", 4) != 0) return 0;
    uint16_t nmat = cli_rd16(g + 38), ntex = cli_rd16(g + 40);
    uint32_t omat = cli_rd32(g + 72), otex = cli_rd32(g + 76);
    uint32_t otd  = cli_rd32(g + 92), omx  = cli_rd32(g + 140), otx = cli_rd32(g + 144);
    if (otex > otd || otd > omx || omx > otx || otx + 40u * ntex > gsz) return 0;
    if (otex + 16u * ntex > otd) return 0;
    /* Everything outside tex headers, texdata, and texx must match byte-for-byte */
    if (memcmp(g, r, otex) != 0) return 0;
    if (memcmp(g + otex + 16u * ntex, r + otex + 16u * ntex, otd - (otex + 16u * ntex)) != 0) return 0;
    if (memcmp(g + omx, r + omx, otx - omx) != 0) return 0;
    /* Every texture index directly referenced by a material must stay at the exact same slot */
    for (uint32_t m = 0; m < nmat; m++) {
        uint16_t ti = cli_rd16(g + omat + 40u * m);
        if (ti == 0xFFFFu) continue;
        if (ti >= ntex) return 0;
        if (memcmp(g + otx + 40u * ti, r + otx + 40u * ti, 40u) != 0) return 0;
    }
    /* Every texture entry in g must match a distinct texture entry in r (metadata + exact pixels) */
    uint8_t *used = (uint8_t *)calloc(ntex ? ntex : 1u, 1u);
    if (!used) return 0;
    for (uint32_t i = 0; i < ntex; i++) {
        const uint8_t *gh = g + otex + 16u * i;
        const uint8_t *gx = g + otx  + 40u * i;
        uint32_t gofs = cli_rd32(gh + 8), glen = cli_rd32(gh + 12);
        if (gofs + glen > gsz) { free(used); return 0; }
        int found = 0;
        for (uint32_t j = 0; j < ntex; j++) {
            if (used[j]) continue;
            const uint8_t *rh = r + otex + 16u * j;
            const uint8_t *rx = r + otx  + 40u * j;
            if (memcmp(gx, rx, 40u) != 0) continue;
            if (memcmp(gh, rh, 8u) != 0) continue; /* w, h, fmt, flags */
            uint32_t rofs = cli_rd32(rh + 8), rlen = cli_rd32(rh + 12);
            if (rlen != glen || rofs + rlen > rsz) continue;
            if (glen == 0 || memcmp(g + gofs, r + rofs, glen) == 0) {
                used[j] = 1;
                found = 1;
                break;
            }
        }
        if (!found) { free(used); return 0; }
    }
    free(used);
    return 1;
}

static void pakref_open(const char *disc_dir, PakRef *pr) {
    memset(pr, 0, sizeof(*pr));
    if (!disc_dir) return;
    char p[1024];
    cli_join(p, sizeof(p), disc_dir, "data.pak");
    pr->buf = read_host_file(p, &pr->len);
    if (!pr->buf || pr->len < 16 || memcmp(pr->buf, "SPAK", 4) != 0) {
        free(pr->buf); memset(pr, 0, sizeof(*pr)); return;
    }
    pr->nfiles  = cli_rd32(pr->buf + 8);
    pr->idx_off = 16u + 64u * cli_rd32(pr->buf + 12);
    if (pr->idx_off + 12u * pr->nfiles > pr->len) {
        free(pr->buf); memset(pr, 0, sizeof(*pr));
    }
}

static uint8_t *pakref_find(const PakRef *pr, const char *rel, uint32_t *out_sz) {
    if (!pr || !pr->buf) return NULL;
    char key[1024];
    if (strncmp(rel, "sprites/bac/", 12) == 0)
        snprintf(key, sizeof(key), "sprites/%s", rel + 12);
    else
        snprintf(key, sizeof(key), "%s", rel);
    uint32_t h = srdc_fnv1a32(key);
    uint32_t lo = 0, hi = pr->nfiles;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        const uint8_t *e = pr->buf + pr->idx_off + 12u * mid;
        uint32_t eh = cli_rd32(e);
        if (eh == h) {
            uint32_t ofs = cli_rd32(e + 4), sz = cli_rd32(e + 8);
            if (ofs + sz > pr->len) return NULL;
            uint8_t *cp = (uint8_t *)malloc(sz ? sz : 1u);
            if (cp && sz) memcpy(cp, pr->buf + ofs, sz);
            *out_sz = sz;
            return cp;
        }
        if (eh < h) lo = mid + 1u;
        else hi = mid;
    }
    return NULL;
}

static void compare_tree_rec(const char *gen_root, const char *ref_root, const char *ref_disc,
                             const PakRef *pak_ref, const char *rel, CmpStats *st,
                             int max_report, int *reported) {
    char gdir[1024];
    if (rel && rel[0]) cli_join(gdir, sizeof(gdir), gen_root, rel);
    else cli_join(gdir, sizeof(gdir), gen_root, NULL);

    DIR *d = opendir(gdir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char nrel[1024], gp[1024], rp[1024];
        if (rel && rel[0]) cli_join(nrel, sizeof(nrel), rel, de->d_name);
        else cli_join(nrel, sizeof(nrel), de->d_name, NULL);
        cli_join(gp, sizeof(gp), gen_root, nrel);
        cli_join(rp, sizeof(rp), ref_root, nrel);

        if (is_dir_path(gp)) {
            compare_tree_rec(gen_root, ref_root, ref_disc, pak_ref, nrel, st, max_report, reported);
        } else {
            uint32_t gsz = 0, rsz = 0;
            uint8_t *gb = read_host_file(gp, &gsz);
            uint8_t *rb = read_host_file(rp, &rsz);
            if (!rb && ref_disc) {
                char dp[1024];
                cli_join(dp, sizeof(dp), ref_disc, nrel);
                rb = read_host_file(dp, &rsz);
            }
            if (!rb && pak_ref) {
                rb = pakref_find(pak_ref, nrel, &rsz);
            }
            size_t nl = strlen(nrel);
            int is_txt = (nl >= 4 && strcmp(nrel + nl - 4, ".txt") == 0);
            if (!rb) {
                st->missing_ref++;
                if (*reported < max_report) {
                    printf("  [NO-REF] %s (%u B)\n", nrel, gsz);
                    (*reported)++;
                }
            } else if (gsz == rsz && (gsz == 0 || memcmp(gb, rb, gsz) == 0)) {
                st->exact++;
            } else if (is_txt && text_eq_ignore_cr(gb, gsz, rb, rsz)) {
                st->exact++;
            } else if (gsz == rsz && dcm_equiv_texorder(gb, gsz, rb, rsz)) {
                st->equiv_texorder++;
            } else if (gsz == rsz) {
                st->same_size_diff++;
                if (*reported < max_report) {
                    uint32_t first = 0;
                    while (first < gsz && gb[first] == rb[first]) first++;
                    printf("  [DIFF-BYTES] %s (%u B, first diff @0x%X: gen=%02X ref=%02X)\n",
                           nrel, gsz, first, gb[first], rb[first]);
                    (*reported)++;
                }
            } else {
                st->diff_size++;
                if (*reported < max_report) {
                    printf("  [DIFF-SIZE] %s (gen=%u B, ref=%u B)\n", nrel, gsz, rsz);
                    (*reported)++;
                }
            }
            free(gb);
            free(rb);
        }
    }
    closedir(d);
}

static int want_cat(const char *only, const char *cat) {
    if (!only || !only[0] || strcmp(only, "all") == 0) return 1;
    const char *p = only;
    size_t cl = strlen(cat);
    while (*p) {
        const char *c = strchr(p, ',');
        size_t len = c ? (size_t)(c - p) : strlen(p);
        if (len == cl && strncmp(p, cat, cl) == 0) return 1;
        if (!c) break;
        p = c + 1;
    }
    return 0;
}

static void report_cat(const char *name, const char *out_dir, const char *ref_dir,
                       const char *ref_disc, PakRef *pak_ref, const char *sub, int *any_err) {
    if (!ref_dir) return;
    if (ref_disc && !pak_ref->buf) pakref_open(ref_disc, pak_ref);
    CmpStats st = {0};
    int rep = 0;
    compare_tree_rec(out_dir, ref_dir, ref_disc, pak_ref, sub, &st, 20, &rep);
    if (st.equiv_texorder) {
        printf("  Compare %-10s: exact=%u, equiv-texorder=%u, same-size-diff=%u, diff-size=%u, no-ref=%u\n",
               name, st.exact, st.equiv_texorder, st.same_size_diff, st.diff_size, st.missing_ref);
    } else {
        printf("  Compare %-10s: exact=%u, same-size-diff=%u, diff-size=%u, no-ref=%u\n",
               name, st.exact, st.same_size_diff, st.diff_size, st.missing_ref);
    }
    if (st.same_size_diff || st.diff_size) *any_err = 1;
}

static int cmd_verify_convert(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: srdc_import_cli verify-convert <rom.nds> <out_dir> [--ref <dreamcast/build/dreamcast>] [--ref-disc <build/disc>] [--only cat1,cat2]\n");
        return 2;
    }
    const char *rom_path = argv[0];
    const char *out_dir  = argv[1];
    const char *ref_dir  = NULL;
    const char *ref_disc = NULL;
    const char *only     = "all";
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--ref") == 0 && i + 1 < argc) ref_dir = argv[++i];
        else if (strcmp(argv[i], "--ref-disc") == 0 && i + 1 < argc) ref_disc = argv[++i];
        else if (strcmp(argv[i], "--only") == 0 && i + 1 < argc) only = argv[++i];
    }

    SrdcNdsRom *rom = NULL;
    int err = srdc_nds_open_path(rom_path, &rom);
    if (err != SRDC_OK) {
        fprintf(stderr, "open ROM failed: %s\n", srdc_strerror(err));
        return 1;
    }
    PakRef pak_ref;
    memset(&pak_ref, 0, sizeof(pak_ref));
    int any_err = 0;

    if (want_cat(only, "player")) {
        printf("Converting player...\n");
        err = srdc_convert_player(rom, out_dir);
        if (err != SRDC_OK) { fprintf(stderr, "player failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else report_cat("player", out_dir, ref_dir, ref_disc, &pak_ref, "player", &any_err);
    }
    if (want_cat(only, "zonefx")) {
        printf("Converting zonefx...\n");
        err = srdc_convert_zonefx(rom, out_dir);
        if (err != SRDC_OK) { fprintf(stderr, "zonefx failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else report_cat("zonefx", out_dir, ref_dir, ref_disc, &pak_ref, "zonefx", &any_err);
    }
    if (want_cat(only, "demo")) {
        printf("Converting demo...\n");
        err = srdc_convert_demo(rom, out_dir);
        if (err != SRDC_OK) { fprintf(stderr, "demo failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else report_cat("demo", out_dir, ref_dir, ref_disc, &pak_ref, "demo", &any_err);
    }
    if (want_cat(only, "stages")) {
        printf("Converting stages (26)...\n");
        err = srdc_convert_stages(rom, out_dir, progress_cb, NULL);
        if (err != SRDC_OK) { fprintf(stderr, "stages failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else report_cat("stages", out_dir, ref_dir, ref_disc, &pak_ref, "stages", &any_err);
    }
    if (want_cat(only, "sprites")) {
        uint32_t nu = 0, nt = 0;
        printf("Converting sprites (all BACs)...\n");
        err = srdc_convert_sprites(rom, out_dir, 0, &nu, &nt, progress_cb, NULL);
        if (err != SRDC_OK) { fprintf(stderr, "sprites failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else {
            printf("  sprites: %u unique / %u total BACs converted\n", nu, nt);
            report_cat("sprites", out_dir, ref_dir, ref_disc, &pak_ref, "sprites", &any_err);
        }
    }
    if (want_cat(only, "objects")) {
        printf("Converting objects...\n");
        err = srdc_convert_objects(rom, out_dir);
        if (err != SRDC_OK) { fprintf(stderr, "objects failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else report_cat("objects", out_dir, ref_dir, ref_disc, &pak_ref, "objects", &any_err);
    }
    if (want_cat(only, "ui")) {
        printf("Converting ui...\n");
        err = srdc_convert_ui(rom, out_dir);
        if (err != SRDC_OK) { fprintf(stderr, "ui failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else report_cat("ui", out_dir, ref_dir, ref_disc, &pak_ref, "ui", &any_err);
    }
    if (want_cat(only, "boss")) {
        printf("Converting boss & extra boss...\n");
        err = srdc_convert_boss(rom, out_dir);
        if (err != SRDC_OK) { fprintf(stderr, "boss failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else {
            report_cat("boss", out_dir, ref_dir, ref_disc, &pak_ref, "boss", &any_err);
            report_cat("boss_cl", out_dir, ref_dir, ref_disc, &pak_ref, "models", &any_err);
        }
    }
    if (want_cat(only, "menus")) {
        printf("Converting menus & optart...\n");
        err = srdc_convert_menus(rom, out_dir);
        if (err != SRDC_OK) { fprintf(stderr, "menus failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else {
            report_cat("menus", out_dir, ref_dir, ref_disc, &pak_ref, "menus", &any_err);
            report_cat("optart", out_dir, ref_dir, ref_disc, &pak_ref, "sprites/bac/act__mnu_opti_dc", &any_err);
        }
    }
    if (want_cat(only, "special")) {
        printf("Converting special stages & padart...\n");
        err = srdc_convert_special(rom, out_dir);
        if (err != SRDC_OK) { fprintf(stderr, "special failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else report_cat("special", out_dir, ref_dir, ref_disc, &pak_ref, "special", &any_err);
    }
    if (want_cat(only, "cutscene")) {
        printf("Converting cutscene...\n");
        err = srdc_convert_cutscene(rom, out_dir);
        if (err != SRDC_OK) { fprintf(stderr, "cutscene failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else report_cat("cutscene", out_dir, ref_dir, ref_disc, &pak_ref, "cutscene", &any_err);
    }
    if (want_cat(only, "models")) {
        printf("Converting 3D models, animations & boss palettes...\n");
        clock_t t0 = clock();
        err = srdc_convert_models(rom, out_dir, progress_cb, NULL);
        double secs = (double)(clock() - t0) / (double)CLOCKS_PER_SEC;
        if (err != SRDC_OK) { fprintf(stderr, "models failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else {
            printf("  models conversion finished in %.2f s\n", secs);
            report_cat("models", out_dir, ref_dir, ref_disc, &pak_ref, "models", &any_err);
            report_cat("sp_models", out_dir, ref_dir, ref_disc, &pak_ref, "special/models", &any_err);
        }
    }
    if (want_cat(only, "audio")) {
        printf("Converting audio (SRB banks + BGM/STRM/LYR)...\n");
#ifdef _WIN32
        ULONGLONG wt0 = GetTickCount64();
#else
        clock_t t0 = clock();
#endif
        err = srdc_convert_audio(rom, out_dir, progress_cb, NULL);
#ifdef _WIN32
        double secs = (double)(GetTickCount64() - wt0) / 1000.0;
#else
        double secs = (double)(clock() - t0) / (double)CLOCKS_PER_SEC;
#endif
        if (err != SRDC_OK) { fprintf(stderr, "audio failed: %s\n", srdc_strerror(err)); any_err = 1; }
        else {
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS pmc;
            if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
                printf("  audio conversion finished in %.2f s (peak RSS %.1f MB)\n",
                       secs, (double)pmc.PeakWorkingSetSize / (1024.0 * 1024.0));
            } else
#endif
            printf("  audio conversion finished in %.2f s\n", secs);
            report_cat("sound", out_dir, ref_dir, ref_disc, &pak_ref, "sound", &any_err);
            report_cat("music", out_dir, ref_dir, ref_disc, &pak_ref, "music", &any_err);
        }
    }

    free(pak_ref.buf);
    srdc_nds_close(rom);
    return any_err ? 1 : 0;
}

static int import_progress_cb(const char *stage, uint32_t cur, uint32_t total,
                              const char *item, void *user) {
    int *last_pct = (int *)user;
    int pct = total ? (int)((uint64_t)cur * 100u / total) : 0;
    if (pct != *last_pct || cur == total) {
        *last_pct = pct;
        printf("[%3d%%] %-20s %s\n", pct, stage ? stage : "", item ? item : "");
        fflush(stdout);
    }
    return 0;
}

static uint64_t dir_size_rec(const char *path, uint32_t *out_files) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    if (!S_ISDIR(st.st_mode)) {
        if (out_files) (*out_files)++;
        return (uint64_t)st.st_size;
    }
    DIR *d = opendir(path);
    if (!d) return 0;
    uint64_t total = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char sub[1024];
        cli_join(sub, sizeof(sub), path, de->d_name);
        total += dir_size_rec(sub, out_files);
    }
    closedir(d);
    return total;
}

static int cmd_import(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: srdc_import_cli import <rom.nds> <out_disc_dir> [--routes <dir>] [--no-sha1]\n");
        return 2;
    }
    SrdcImportOptions opts;
    memset(&opts, 0, sizeof(opts));
    opts.rom_path     = argv[0];
    opts.out_disc_dir = argv[1];
    opts.verify_sha1  = 1;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--no-sha1") == 0) opts.verify_sha1 = 0;
        else if (strcmp(argv[i], "--routes") == 0 && i + 1 < argc) opts.routes_dir = argv[++i];
    }
    int last_pct = -1;
    opts.progress = import_progress_cb;
    opts.userdata = &last_pct;

#ifdef _WIN32
    ULONGLONG wt0 = GetTickCount64();
#else
    clock_t t0 = clock();
#endif
    int err = srdc_import_rom(&opts);
#ifdef _WIN32
    double secs = (double)(GetTickCount64() - wt0) / 1000.0;
#else
    double secs = (double)(clock() - t0) / (double)CLOCKS_PER_SEC;
#endif
    if (err != SRDC_OK) {
        fprintf(stderr, "Import failed: %s (%d)\n", srdc_strerror(err), err);
        return 1;
    }
    uint32_t nfiles = 0;
    uint64_t nbytes = dir_size_rec(opts.out_disc_dir, &nfiles);
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        printf("Import complete in %.2f s: %u files, %.1f MB (peak RSS %.1f MB) -> %s\n",
               secs, nfiles, (double)nbytes / (1024.0 * 1024.0),
               (double)pmc.PeakWorkingSetSize / (1024.0 * 1024.0), opts.out_disc_dir);
    } else
#endif
    printf("Import complete in %.2f s: %u files, %.1f MB -> %s\n",
           secs, nfiles, (double)nbytes / (1024.0 * 1024.0), opts.out_disc_dir);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Sonic Rush C Asset Importer CLI\n"
                        "Commands:\n"
                        "  import <rom.nds> <out_disc_dir> [--routes <dir>] [--no-sha1]\n"
                        "  inspect <rom.nds> [--no-sha1] [--list] [--compare-dir <extract/eur>]\n"
                        "  extract-file <rom.nds> <nitro_path> <out_file>\n"
                        "  mkpak <disc_dir> <out.pak> <subdir...> [--skip-argb-with-pt4] [--loose-ext=.csp] [--drop-packed]\n"
                        "  mkpak-stages <disc_dir> <preload.txt> <stages_dir> <out_dir>\n"
                        "  verify-pak <a.pak> [b.pak]\n"
                        "  verify-convert <rom.nds> <out_dir> [--ref <dreamcast/build/dreamcast>] [--only cat1,cat2]\n");
        return 2;
    }
    if (strcmp(argv[1], "launcher-art") == 0) {
        /* The launcher sets the working directory, including Unicode paths. */
        uint8_t *bytes = malloc(SRDC_ART_BYTES);
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        int ok = bytes && srdc_launcher_art(".", bytes) &&
                 fwrite(bytes, 1, SRDC_ART_BYTES, stdout) == SRDC_ART_BYTES;
        free(bytes);
        return ok ? 0 : 1;
    }
    if (strcmp(argv[1], "import") == 0)         return cmd_import(argc - 2, argv + 2);
    if (strcmp(argv[1], "inspect") == 0)        return cmd_inspect(argc - 2, argv + 2);
    if (strcmp(argv[1], "extract-file") == 0)   return cmd_extract_file(argc - 2, argv + 2);
    if (strcmp(argv[1], "mkpak") == 0)          return cmd_mkpak(argc - 2, argv + 2);
    if (strcmp(argv[1], "mkpak-stages") == 0)   return cmd_mkpak_stages(argc - 2, argv + 2);
    if (strcmp(argv[1], "verify-pak") == 0)     return cmd_verify_pak(argc - 2, argv + 2);
    if (strcmp(argv[1], "verify-convert") == 0) return cmd_verify_convert(argc - 2, argv + 2);
    fprintf(stderr, "Unknown command: %s\n", argv[1]);
    return 2;
}
