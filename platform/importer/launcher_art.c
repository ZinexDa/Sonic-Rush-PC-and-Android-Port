/* Extract just the six launcher sprites and printable RFNT glyphs.
 * Fixed output layout shared with RushArt.kt and web/app.js. No assets
 * are copied to disk. Legacy converted discs work without reimporting. */
#include "ds_prim.h"
#include "launcher_art.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FILE *file;
    uint32_t count, table, end;
} Pak;

static int read_at(Pak *pak, uint32_t offset, void *out, uint32_t size) {
    return offset <= pak->end && size <= pak->end - offset &&
           !fseek(pak->file, (long)offset, SEEK_SET) && fread(out, 1, size, pak->file) == size;
}

/* Search the sorted SPAK table without allocating anything based on the entry count. */
static uint8_t *resource(Pak *pak, const char *set, const char *file, uint32_t *length) {
    char path[128];
    snprintf(path, sizeof(path), "sprites/act__%s/%s", set, file);
    uint32_t key = srdc_fnv1a32(path), lo = 0, hi = pak->count;
    while (lo < hi) {
        uint32_t i = lo + (hi - lo) / 2;
        uint8_t rec[12];
        if (!read_at(pak, pak->table + 12 * i, rec, 12)) return NULL;
        uint32_t hash = ds_rd32(rec);
        if (hash < key) lo = i + 1;
        else if (hash > key) hi = i;
        else {
            uint32_t n = ds_rd32(rec + 8);
            if (!n || n > 1024 * 1024) return NULL;
            uint8_t *data = malloc(n);
            if (!data || !read_at(pak, ds_rd32(rec + 4), data, n)) {
                free(data);
                return NULL;
            }
            *length = n;
            return data;
        }
    }
    return NULL;
}

typedef struct { unsigned id, w, h, blank; } Sprite;

static int decode(Pak *pak, const char *set, const Sprite *list, size_t count, uint8_t **dst) {
    uint32_t flen = 0, plen = 0, alen = 0;
    uint8_t *frames = resource(pak, set, "frames.bin", &flen);
    uint8_t *pal = resource(pak, set, "palettes.bin", &plen);
    uint8_t *atlas = NULL;
    int last = -1, ok = 0;
    if (!frames || !pal || flen < 16 || plen < 16 ||
        memcmp(frames, "DSPR", 4) || memcmp(pal, "DCPL", 4)) goto done;
    unsigned pages = ds_rd16(frames + 6), banks = ds_rd16(pal + 12);
    unsigned base = 16 + ((pages + 3) & ~3u), ids = base + 34 * banks;
    for (size_t i = 0; i < count; ++i) {
        Sprite s = list[i];
        unsigned off = 16 + 4 * pages + 16 * s.id;
        if (off + 16 > flen || ids + 2 * s.id + 2 > plen) goto done;
        const uint8_t *rect = frames + off;
        unsigned page = rect[0], bank = ds_rd16(pal + ids + 2 * s.id);
        if (page >= pages || bank >= banks || pal[16 + page] != 1) goto done;
        unsigned pw = ds_rd16(frames + 16 + page * 4), ph = ds_rd16(frames + 18 + page * 4);
        unsigned x0 = ds_rd16(rect + 2), y0 = ds_rd16(rect + 4);
        if (ds_rd16(rect + 6) != s.w || ds_rd16(rect + 8) != s.h ||
            x0 + s.w > pw || y0 + s.h > ph || (pw & (pw - 1)) || (ph & (ph - 1))) goto done;
        if ((int)page != last) {
            char name[32];
            snprintf(name, sizeof(name), "atlas%u.pt4", page);
            free(atlas);
            atlas = resource(pak, set, name, &alen);
            if (!atlas || alen != pw * ph / 2) goto done;
            last = (int)page;
        }
        for (unsigned y = 0; y < s.h; ++y) {
            for (unsigned x = 0; x < s.w; ++x) {
                /* Keep the end caps and repeat the blank 8px tile under custom labels. */
                unsigned tx = s.blank && x >= 8 && x < s.w - 8 ? 8 + x % 8 : x;
                unsigned m = ds_twiddle_index(x0 + tx, y0 + y, pw, ph);
                if (m / 2 >= alen) goto done;
                unsigned idx = (atlas[m / 2] >> (4 * (m & 1))) & 15;
                unsigned rgb = ds_rd16(pal + base + 32 * bank + 2 * idx);
                for (int shift = 10; shift >= 0; shift -= 5)
                    *(*dst)++ = idx ? (((rgb >> shift) & 31) * 255 + 15) / 31 : 0;
                *(*dst)++ = idx ? 255 : 0;
            }
        }
    }
    ok = 1;
done:
    free(atlas);
    free(pal);
    free(frames);
    return ok;
}

static FILE *open_disc(const char *root, const char *name) {
    char path[4096];
    if (!root || strlen(root) + strlen(name) + 2 > sizeof(path)) return NULL;
    ds_path_join(path, sizeof(path), root, name);
    return fopen(path, "rb");
}

static void read_font(const char *root, uint8_t *dst) {
    FILE *file = open_disc(root, "menus/font8.bin");
    if (!file) return;
    uint8_t *bytes = malloc(65536);
    size_t len = bytes ? fread(bytes, 1, 65536, file) : 0;
    fclose(file);
    if (len >= 12 && !memcmp(bytes, "RFNT\1\0", 6)) {
        unsigned ranges = ds_rd16(bytes + 6), glyphs = ds_rd16(bytes + 8);
        unsigned base = 12 + ranges * 10;
        if (base + 64 * glyphs == len) {
            for (unsigned i = 0; i < ranges; ++i) {
                unsigned start = ds_rd16(bytes + 12 + i * 2);
                unsigned pos = ds_rd32(bytes + 12 + ranges * 2 + i * 4);
                unsigned n = ds_rd32(bytes + 12 + ranges * 6 + i * 4);
                if (pos >= glyphs || n > glyphs - pos) continue;
                for (unsigned j = 0; j < n && start + j < 128; ++j)
                    if (start + j >= 32)
                        memcpy(dst + (start + j - 32) * 64, bytes + base + (pos + j) * 64, 64);
            }
        }
    }
    free(bytes);
}

int srdc_launcher_art(const char *root, uint8_t *out) {
    static const Sprite controls[] = {{0,32,32,0}, {3,140,36,0}};
    static const Sprite plates[] = {{0,144,24,0}, {0,144,24,1}, {7,128,24,1}, {8,128,24,1}};
    Pak pak = {0};
    uint8_t header[16];
    long size;
    int ok = 0;
    pak.file = open_disc(root, "data.pak");
    if (!pak.file) return 0;
    if (fseek(pak.file, 0, SEEK_END) || (size = ftell(pak.file)) < 16 || size > INT32_MAX) goto done;
    pak.end = (uint32_t)size;
    if (!read_at(&pak, 0, header, 16) || memcmp(header, "SPAK", 4) || ds_rd32(header + 4) != 1) goto done;
    uint32_t dirs = ds_rd32(header + 12);
    if (dirs > (pak.end - 16) / 64) goto done;
    pak.table = 16 + dirs * 64;
    pak.count = ds_rd32(header + 8);
    if (pak.count > (pak.end - pak.table) / 12) goto done;
    if (!decode(&pak, "mnu_titl", controls, 2, &out) ||
        !decode(&pak, "mnu_titl_eng", plates, 4, &out)) goto done;
    memset(out, 0, 96 * 64);
    read_font(root, out);
    ok = 1;
done:
    fclose(pak.file);
    return ok;
}
