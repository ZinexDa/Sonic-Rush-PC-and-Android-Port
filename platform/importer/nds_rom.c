/* Nintendo DS ROM header, ARM9/Overlay, and NitroFS (FNT+FAT) parser in pure C. */
#include "srdc_importer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

static inline uint16_t rd16le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t rd32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

const char *srdc_strerror(int err) {
    switch (err) {
    case SRDC_OK:                return "OK";
    case SRDC_ERR_ARG:           return "invalid argument";
    case SRDC_ERR_IO:            return "I/O error";
    case SRDC_ERR_FORMAT:        return "corrupt or unsupported file format";
    case SRDC_ERR_WRONG_ROM:     return "not a Sonic Rush (Europe, ASCP rev 0) ROM";
    case SRDC_ERR_SHA1_MISMATCH: return "ROM SHA-1 mismatch";
    case SRDC_ERR_NOT_FOUND:     return "file not found";
    case SRDC_ERR_NOMEM:         return "out of memory";
    case SRDC_ERR_COLLISION:     return "FNV-1a hash collision";
    case SRDC_ERR_CANCELLED:     return "operation cancelled";
    case SRDC_ERR_NO_SPACE:      return "not enough free storage space (need ~700 MB)";
    default:                     return "unknown error";
    }
}

void srdc_free(void *ptr) {
    free(ptr);
}

/* ----------------------------------------------------------------------------
 * ROM source adapters (host FILE* and POSIX/Win32 fd)
 * ---------------------------------------------------------------------------- */
static int64_t file_read_at(void *ctx, uint64_t offset, void *dst, size_t len) {
    FILE *f = (FILE *)ctx;
    if (!f) return -1;
#ifdef _WIN32
    if (_fseeki64(f, (__int64)offset, SEEK_SET) != 0)
        return -1;
#else
    if (fseeko(f, (off_t)offset, SEEK_SET) != 0)
        return -1;
#endif
    return (int64_t)fread(dst, 1, len, f);
}

static void file_close(void *ctx) {
    if (ctx)
        fclose((FILE *)ctx);
}

int srdc_rom_open_path(const char *path, SrdcRomSource *out) {
    FILE *f;
    int64_t sz;
    if (!path || !out)
        return SRDC_ERR_ARG;
    memset(out, 0, sizeof(*out));
    f = fopen(path, "rb");
    if (!f)
        return SRDC_ERR_IO;
#ifdef _WIN32
    if (_fseeki64(f, 0, SEEK_END) != 0 || (sz = _ftelli64(f)) < 0) {
        fclose(f);
        return SRDC_ERR_IO;
    }
    _fseeki64(f, 0, SEEK_SET);
#else
    if (fseeko(f, 0, SEEK_END) != 0 || (sz = (int64_t)ftello(f)) < 0) {
        fclose(f);
        return SRDC_ERR_IO;
    }
    fseeko(f, 0, SEEK_SET);
#endif
    out->read_at = file_read_at;
    out->close   = file_close;
    out->ctx     = f;
    out->size    = (uint64_t)sz;
    return SRDC_OK;
}

typedef struct {
    int fd;
    int owned;
} FdRomCtx;

static int64_t fd_read_at(void *ctx, uint64_t offset, void *dst, size_t len) {
    FdRomCtx *c = (FdRomCtx *)ctx;
    uint8_t *p = (uint8_t *)dst;
    size_t total = 0;
    if (!c || c->fd < 0) return -1;
    while (total < len) {
        size_t chunk = len - total;
        int64_t r;
#ifdef _WIN32
        if (chunk > 0x40000000u) chunk = 0x40000000u;
        if (_lseeki64(c->fd, (__int64)(offset + total), SEEK_SET) < 0)
            return -1;
        r = (int64_t)_read(c->fd, p + total, (unsigned int)chunk);
#else
        r = (int64_t)pread(c->fd, p + total, chunk, (off_t)(offset + total));
#endif
        if (r < 0) return -1;
        if (r == 0) break;
        total += (size_t)r;
    }
    return (int64_t)total;
}

static void fd_close(void *ctx) {
    FdRomCtx *c = (FdRomCtx *)ctx;
    if (!c) return;
    if (c->owned && c->fd >= 0) {
#ifdef _WIN32
        _close(c->fd);
#else
        close(c->fd);
#endif
    }
    free(c);
}

int srdc_rom_open_fd(int fd, uint64_t size, int take_ownership, SrdcRomSource *out) {
    FdRomCtx *c;
    if (fd < 0 || !out)
        return SRDC_ERR_ARG;
    memset(out, 0, sizeof(*out));
    if (size == 0) {
#ifdef _WIN32
        __int64 end = _lseeki64(fd, 0, SEEK_END);
        if (end < 0) return SRDC_ERR_IO;
        size = (uint64_t)end;
#else
        off_t end = lseek(fd, 0, SEEK_END);
        if (end < 0) return SRDC_ERR_IO;
        size = (uint64_t)end;
#endif
    }
    c = (FdRomCtx *)malloc(sizeof(*c));
    if (!c) return SRDC_ERR_NOMEM;
    c->fd = fd;
    c->owned = take_ownership ? 1 : 0;
    out->read_at = fd_read_at;
    out->close   = fd_close;
    out->ctx     = c;
    out->size    = size;
    return SRDC_OK;
}

void srdc_rom_source_close(SrdcRomSource *src) {
    if (!src) return;
    if (src->close)
        src->close(src->ctx);
    memset(src, 0, sizeof(*src));
}

/* ----------------------------------------------------------------------------
 * Nintendo DS Backward-LZ77 (BLZ) decompressor (for compressed ARM9/overlays)
 * ---------------------------------------------------------------------------- */
static int blz_decompress(const uint8_t *src, uint32_t src_len, uint8_t **out_buf, uint32_t *out_len) {
    uint32_t inc_len, hdr_len, comp_len, dec_len;
    uint8_t *dst;
    int64_t in_pos, out_pos;

    if (src_len < 8)
        return SRDC_ERR_FORMAT;
    inc_len = rd32le(src + src_len - 4);
    hdr_len = src[src_len - 5];
    comp_len = (uint32_t)src[src_len - 8] | ((uint32_t)src[src_len - 7] << 8) | ((uint32_t)src[src_len - 6] << 16);
    if (hdr_len < 8 || comp_len > src_len || hdr_len > comp_len)
        return SRDC_ERR_FORMAT;

    dec_len = src_len + inc_len;
    dst = (uint8_t *)malloc(dec_len ? dec_len : 1);
    if (!dst)
        return SRDC_ERR_NOMEM;

    /* Copy uncompressed prefix before the compressed region */
    if (src_len > comp_len)
        memcpy(dst, src, src_len - comp_len);

    in_pos  = (int64_t)(src_len - hdr_len);
    out_pos = (int64_t)dec_len;
    {
        int64_t stop_in = (int64_t)(src_len - comp_len);
        while (in_pos > stop_in && out_pos > stop_in) {
            uint8_t flags;
            int bit;
            if (--in_pos < stop_in) break;
            flags = src[in_pos];
            for (bit = 7; bit >= 0 && in_pos > stop_in && out_pos > stop_in; bit--) {
                if (flags & (1u << bit)) {
                    uint8_t b1, b2;
                    uint32_t disp, cnt, k;
                    if (in_pos - 2 < stop_in) { free(dst); return SRDC_ERR_FORMAT; }
                    b1 = src[--in_pos];
                    b2 = src[--in_pos];
                    cnt  = ((uint32_t)(b1 >> 4) & 0x0Fu) + 3u;
                    disp = ((((uint32_t)(b1 & 0x0Fu)) << 8) | (uint32_t)b2) + 3u;
                    if (out_pos < (int64_t)cnt || out_pos + (int64_t)disp > (int64_t)dec_len) {
                        free(dst);
                        return SRDC_ERR_FORMAT;
                    }
                    for (k = 0; k < cnt; k++) {
                        uint8_t v = dst[out_pos - 1 + disp];
                        dst[--out_pos] = v;
                    }
                } else {
                    if (--in_pos < stop_in) { free(dst); return SRDC_ERR_FORMAT; }
                    dst[--out_pos] = src[in_pos];
                }
            }
        }
    }

    *out_buf = dst;
    *out_len = dec_len;
    return SRDC_OK;
}

/* ----------------------------------------------------------------------------
 * NDS ROM internal structure & NitroFS FNT/FAT parsing
 * ---------------------------------------------------------------------------- */
typedef struct {
    uint32_t start;
    uint32_t end;
} FatEntry;

typedef struct {
    char    *path;
    uint32_t file_id;
    uint32_t rom_offset;
    uint32_t size;
} NdsFileRec;

struct SrdcNdsRom {
    SrdcRomSource   src;
    int             owns_src;
    SrdcNdsInfo     info;
    FatEntry       *fat;
    uint32_t        fat_count;
    SrdcNdsOverlay *overlays;
    uint32_t        overlay_count;
    NdsFileRec     *files;
    uint32_t        file_count;
    uint32_t        file_cap;
};

static int rom_read_exact(const SrdcRomSource *src, uint64_t off, void *dst, size_t len) {
    if (off > src->size || len > src->size - off)
        return SRDC_ERR_IO;
    if (len == 0)
        return SRDC_OK;
    return src->read_at(src->ctx, off, dst, len) == (int64_t)len ? SRDC_OK : SRDC_ERR_IO;
}

static int nds_add_file(SrdcNdsRom *rom, const char *path, uint32_t fid) {
    NdsFileRec *r;
    size_t plen;
    if (fid >= rom->fat_count)
        return SRDC_ERR_FORMAT;
    if (rom->fat[fid].end < rom->fat[fid].start || rom->fat[fid].end > rom->src.size)
        return SRDC_ERR_FORMAT;
    if (rom->file_count >= rom->file_cap) {
        uint32_t cap = rom->file_cap ? rom->file_cap * 2u : 512u;
        NdsFileRec *p = (NdsFileRec *)realloc(rom->files, (size_t)cap * sizeof(NdsFileRec));
        if (!p) return SRDC_ERR_NOMEM;
        rom->files = p;
        rom->file_cap = cap;
    }
    plen = strlen(path);
    r = &rom->files[rom->file_count];
    r->path = (char *)malloc(plen + 1);
    if (!r->path) return SRDC_ERR_NOMEM;
    memcpy(r->path, path, plen + 1);
    r->file_id = fid;
    r->rom_offset = rom->fat[fid].start;
    r->size = rom->fat[fid].end - rom->fat[fid].start;
    rom->file_count++;
    return SRDC_OK;
}

static int fnt_walk(SrdcNdsRom *rom, const uint8_t *fnt, uint32_t fnt_size,
                    uint16_t dir_id, uint16_t total_dirs, const char *prefix, int depth) {
    uint32_t idx, sub_off, pos;
    uint16_t cur_fid;

    if (depth > 32)
        return SRDC_ERR_FORMAT;
    if (dir_id < 0xF000u)
        return SRDC_ERR_FORMAT;
    idx = (uint32_t)(dir_id - 0xF000u);
    if (idx >= total_dirs || (idx + 1u) * 8u > fnt_size)
        return SRDC_ERR_FORMAT;

    sub_off = rd32le(fnt + idx * 8u);
    cur_fid = rd16le(fnt + idx * 8u + 4u);
    if (sub_off >= fnt_size)
        return SRDC_ERR_FORMAT;

    pos = sub_off;
    while (pos < fnt_size) {
        uint8_t type_len = fnt[pos++];
        uint32_t name_len;
        char full[512];
        int n;
        if (type_len == 0)
            break;
        name_len = type_len & 0x7Fu;
        if (pos + name_len > fnt_size)
            return SRDC_ERR_FORMAT;

        if (prefix[0])
            n = snprintf(full, sizeof(full), "%s/%.*s", prefix, (int)name_len, (const char *)(fnt + pos));
        else
            n = snprintf(full, sizeof(full), "%.*s", (int)name_len, (const char *)(fnt + pos));
        if (n < 0 || (size_t)n >= sizeof(full))
            return SRDC_ERR_FORMAT;
        pos += name_len;

        if (type_len & 0x80u) {
            uint16_t sub_dir;
            int err;
            if (pos + 2u > fnt_size)
                return SRDC_ERR_FORMAT;
            sub_dir = rd16le(fnt + pos);
            pos += 2u;
            err = fnt_walk(rom, fnt, fnt_size, sub_dir, total_dirs, full, depth + 1);
            if (err != SRDC_OK)
                return err;
        } else {
            int err = nds_add_file(rom, full, cur_fid++);
            if (err != SRDC_OK)
                return err;
        }
    }
    return SRDC_OK;
}

static int file_rec_cmp(const void *a, const void *b) {
    const NdsFileRec *ra = (const NdsFileRec *)a;
    const NdsFileRec *rb = (const NdsFileRec *)b;
    return strcmp(ra->path, rb->path);
}

int srdc_nds_open(SrdcRomSource *src, int take_ownership, SrdcNdsRom **out) {
    uint8_t hdr[0x200];
    SrdcNdsRom *rom;
    uint8_t *fnt = NULL;
    uint8_t *fat_raw = NULL;
    uint8_t *ovt_raw = NULL;
    uint32_t i;
    int err;

    if (!src || !src->read_at || !out)
        return SRDC_ERR_ARG;
    *out = NULL;

    if (src->size < 0x200u)
        return SRDC_ERR_FORMAT;
    err = rom_read_exact(src, 0, hdr, sizeof(hdr));
    if (err != SRDC_OK)
        return err;

    rom = (SrdcNdsRom *)calloc(1, sizeof(*rom));
    if (!rom)
        return SRDC_ERR_NOMEM;
    rom->src = *src;
    rom->owns_src = take_ownership ? 1 : 0;

    memcpy(rom->info.title, hdr + 0x00, 12);
    rom->info.title[12] = '\0';
    memcpy(rom->info.game_code, hdr + 0x0C, 4);
    rom->info.game_code[4] = '\0';
    memcpy(rom->info.maker_code, hdr + 0x10, 2);
    rom->info.maker_code[2] = '\0';
    rom->info.rom_version     = hdr[0x1E];
    rom->info.arm9_offset     = rd32le(hdr + 0x20);
    rom->info.arm9_ram_addr   = rd32le(hdr + 0x28);
    rom->info.arm9_size       = rd32le(hdr + 0x2C);
    rom->info.arm7_offset     = rd32le(hdr + 0x30);
    rom->info.arm7_ram_addr   = rd32le(hdr + 0x38);
    rom->info.arm7_size       = rd32le(hdr + 0x3C);
    rom->info.fnt_offset      = rd32le(hdr + 0x40);
    rom->info.fnt_size        = rd32le(hdr + 0x44);
    rom->info.fat_offset      = rd32le(hdr + 0x48);
    rom->info.fat_size        = rd32le(hdr + 0x4C);
    rom->info.arm9_ovt_offset = rd32le(hdr + 0x50);
    rom->info.arm9_ovt_size   = rd32le(hdr + 0x54);

    if (rom->info.fat_size == 0 || (rom->info.fat_size % 8u) != 0 || rom->info.fnt_size < 8u) {
        err = SRDC_ERR_FORMAT;
        goto fail;
    }

    /* Read FAT */
    rom->fat_count = rom->info.fat_size / 8u;
    fat_raw = (uint8_t *)malloc(rom->info.fat_size);
    rom->fat = (FatEntry *)malloc((size_t)rom->fat_count * sizeof(FatEntry));
    if (!fat_raw || !rom->fat) {
        err = SRDC_ERR_NOMEM;
        goto fail;
    }
    err = rom_read_exact(&rom->src, rom->info.fat_offset, fat_raw, rom->info.fat_size);
    if (err != SRDC_OK)
        goto fail;
    for (i = 0; i < rom->fat_count; i++) {
        rom->fat[i].start = rd32le(fat_raw + i * 8u);
        rom->fat[i].end   = rd32le(fat_raw + i * 8u + 4u);
    }
    free(fat_raw);
    fat_raw = NULL;

    /* Read ARM9 overlay table */
    if (rom->info.arm9_ovt_size > 0 && (rom->info.arm9_ovt_size % 32u) == 0) {
        rom->overlay_count = rom->info.arm9_ovt_size / 32u;
        ovt_raw = (uint8_t *)malloc(rom->info.arm9_ovt_size);
        rom->overlays = (SrdcNdsOverlay *)malloc((size_t)rom->overlay_count * sizeof(SrdcNdsOverlay));
        if (!ovt_raw || !rom->overlays) {
            err = SRDC_ERR_NOMEM;
            goto fail;
        }
        err = rom_read_exact(&rom->src, rom->info.arm9_ovt_offset, ovt_raw, rom->info.arm9_ovt_size);
        if (err != SRDC_OK)
            goto fail;
        for (i = 0; i < rom->overlay_count; i++) {
            const uint8_t *o = ovt_raw + i * 32u;
            rom->overlays[i].id       = rd32le(o + 0);
            rom->overlays[i].ram_addr = rd32le(o + 4);
            rom->overlays[i].ram_size = rd32le(o + 8);
            rom->overlays[i].bss_size = rd32le(o + 12);
            rom->overlays[i].file_id  = rd32le(o + 24);
            rom->overlays[i].flags    = rd32le(o + 28);
        }
        free(ovt_raw);
        ovt_raw = NULL;
    }
    rom->info.num_overlays = rom->overlay_count;

    /* Read & walk FNT */
    fnt = (uint8_t *)malloc(rom->info.fnt_size);
    if (!fnt) {
        err = SRDC_ERR_NOMEM;
        goto fail;
    }
    err = rom_read_exact(&rom->src, rom->info.fnt_offset, fnt, rom->info.fnt_size);
    if (err != SRDC_OK)
        goto fail;

    {
        uint16_t total_dirs = rd16le(fnt + 6);
        err = fnt_walk(rom, fnt, rom->info.fnt_size, 0xF000u, total_dirs, "", 0);
        if (err != SRDC_OK)
            goto fail;
    }
    free(fnt);
    fnt = NULL;

    if (rom->file_count > 1)
        qsort(rom->files, rom->file_count, sizeof(NdsFileRec), file_rec_cmp);
    rom->info.num_files = rom->file_count;

    *out = rom;
    return SRDC_OK;

fail:
    free(fnt);
    free(fat_raw);
    free(ovt_raw);
    if (!take_ownership)
        rom->owns_src = 0;
    srdc_nds_close(rom);
    return err;
}

int srdc_nds_open_path(const char *path, SrdcNdsRom **out) {
    SrdcRomSource src;
    int err = srdc_rom_open_path(path, &src);
    if (err != SRDC_OK)
        return err;
    err = srdc_nds_open(&src, 1, out);
    if (err != SRDC_OK)
        srdc_rom_source_close(&src);
    return err;
}

void srdc_nds_close(SrdcNdsRom *rom) {
    uint32_t i;
    if (!rom) return;
    for (i = 0; i < rom->file_count; i++)
        free(rom->files[i].path);
    free(rom->files);
    free(rom->overlays);
    free(rom->fat);
    if (rom->owns_src)
        srdc_rom_source_close(&rom->src);
    free(rom);
}

void srdc_nds_get_info(const SrdcNdsRom *rom, SrdcNdsInfo *out) {
    if (!rom || !out) return;
    *out = rom->info;
}

int srdc_nds_compute_sha1(const SrdcNdsRom *rom, uint8_t digest[20], char hex_out[41],
                          SrdcProgressFn cb, void *userdata) {
    SrdcSha1 sha;
    const size_t chunk_sz = 1u << 20;
    uint8_t *buf;
    uint64_t off = 0;
    uint8_t d[20];

    if (!rom) return SRDC_ERR_ARG;
    buf = (uint8_t *)malloc(chunk_sz);
    if (!buf) return SRDC_ERR_NOMEM;

    srdc_sha1_init(&sha);
    while (off < rom->src.size) {
        size_t want = chunk_sz;
        int64_t got;
        if ((uint64_t)want > rom->src.size - off)
            want = (size_t)(rom->src.size - off);
        got = rom->src.read_at(rom->src.ctx, off, buf, want);
        if (got != (int64_t)want) {
            free(buf);
            return SRDC_ERR_IO;
        }
        srdc_sha1_update(&sha, buf, want);
        off += (uint64_t)want;
        if (cb && cb("sha1", (uint32_t)(off >> 20), (uint32_t)((rom->src.size + (1u << 20) - 1) >> 20),
                     "Verifying ROM SHA-1", userdata) != 0) {
            free(buf);
            return SRDC_ERR_CANCELLED;
        }
    }
    free(buf);

    srdc_sha1_final(&sha, d);
    if (digest)
        memcpy(digest, d, 20);
    if (hex_out)
        srdc_sha1_hex(d, hex_out);
    return SRDC_OK;
}

int srdc_nds_validate_sonic_rush(const SrdcNdsRom *rom, int verify_sha1,
                                 char sha1_hex_out[41],
                                 SrdcProgressFn cb, void *userdata) {
    char hex[41] = "";
    if (!rom) return SRDC_ERR_ARG;
    if (strcmp(rom->info.game_code, SRDC_EXPECTED_GAME_CODE) != 0 ||
        rom->info.rom_version != SRDC_EXPECTED_ROM_VERSION) {
        return SRDC_ERR_WRONG_ROM;
    }
    if (verify_sha1 || sha1_hex_out) {
        int err = srdc_nds_compute_sha1(rom, NULL, hex, cb, userdata);
        if (err != SRDC_OK)
            return err;
        if (sha1_hex_out)
            memcpy(sha1_hex_out, hex, 41);
        if (verify_sha1 && strcmp(hex, SRDC_EXPECTED_SHA1_HEX) != 0)
            return SRDC_ERR_SHA1_MISMATCH;
    }
    return SRDC_OK;
}

int srdc_nds_read_arm9(const SrdcNdsRom *rom, uint8_t **out_data, uint32_t *out_size) {
    uint8_t *buf;
    int err;
    if (!rom || !out_data || !out_size)
        return SRDC_ERR_ARG;
    *out_data = NULL;
    *out_size = 0;
    buf = (uint8_t *)malloc(rom->info.arm9_size ? rom->info.arm9_size : 1);
    if (!buf) return SRDC_ERR_NOMEM;
    err = rom_read_exact(&rom->src, rom->info.arm9_offset, buf, rom->info.arm9_size);
    if (err != SRDC_OK) {
        free(buf);
        return err;
    }
    *out_data = buf;
    *out_size = rom->info.arm9_size;
    return SRDC_OK;
}

int srdc_nds_read_arm7(const SrdcNdsRom *rom, uint8_t **out_data, uint32_t *out_size) {
    uint8_t *buf;
    int err;
    if (!rom || !out_data || !out_size) return SRDC_ERR_ARG;
    *out_data = NULL;
    *out_size = 0;
    buf = (uint8_t *)malloc(rom->info.arm7_size ? rom->info.arm7_size : 1);
    if (!buf) return SRDC_ERR_NOMEM;
    err = rom_read_exact(&rom->src, rom->info.arm7_offset, buf, rom->info.arm7_size);
    if (err != SRDC_OK) {
        free(buf);
        return err;
    }
    *out_data = buf;
    *out_size = rom->info.arm7_size;
    return SRDC_OK;
}

int srdc_nds_get_overlay_info(const SrdcNdsRom *rom, uint32_t ov_id, SrdcNdsOverlay *out) {
    uint32_t i;
    if (!rom || !out) return SRDC_ERR_ARG;
    for (i = 0; i < rom->overlay_count; i++) {
        if (rom->overlays[i].id == ov_id) {
            *out = rom->overlays[i];
            return SRDC_OK;
        }
    }
    return SRDC_ERR_NOT_FOUND;
}

int srdc_nds_read_overlay(const SrdcNdsRom *rom, uint32_t ov_id, uint8_t **out_data, uint32_t *out_size) {
    SrdcNdsOverlay ov;
    uint8_t *raw = NULL;
    uint32_t raw_sz = 0;
    int err;

    if (!rom || !out_data || !out_size)
        return SRDC_ERR_ARG;
    *out_data = NULL;
    *out_size = 0;

    err = srdc_nds_get_overlay_info(rom, ov_id, &ov);
    if (err != SRDC_OK) return err;

    err = srdc_nds_read_file_id(rom, ov.file_id, &raw, &raw_sz);
    if (err != SRDC_OK) return err;

    if (ov.flags & 1u) {
        uint8_t *dec = NULL;
        uint32_t dec_sz = 0;
        err = blz_decompress(raw, raw_sz, &dec, &dec_sz);
        free(raw);
        if (err != SRDC_OK) return err;
        *out_data = dec;
        *out_size = dec_sz;
        return SRDC_OK;
    }

    *out_data = raw;
    *out_size = raw_sz;
    return SRDC_OK;
}

uint32_t srdc_nds_file_count(const SrdcNdsRom *rom) {
    return rom ? rom->file_count : 0;
}

int srdc_nds_get_file_entry(const SrdcNdsRom *rom, uint32_t index, SrdcNdsFileEntry *out) {
    if (!rom || !out || index >= rom->file_count)
        return SRDC_ERR_ARG;
    out->path       = rom->files[index].path;
    out->file_id    = rom->files[index].file_id;
    out->rom_offset = rom->files[index].rom_offset;
    out->size       = rom->files[index].size;
    return SRDC_OK;
}

int srdc_nds_find_file(const SrdcNdsRom *rom, const char *path, SrdcNdsFileEntry *out) {
    uint32_t lo = 0, hi;
    if (!rom || !path)
        return SRDC_ERR_ARG;
    while (*path == '/' || *path == '\\')
        path++;
    hi = rom->file_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        int cmp = strcmp(rom->files[mid].path, path);
        if (cmp == 0) {
            if (out) {
                out->path       = rom->files[mid].path;
                out->file_id    = rom->files[mid].file_id;
                out->rom_offset = rom->files[mid].rom_offset;
                out->size       = rom->files[mid].size;
            }
            return SRDC_OK;
        }
        if (cmp < 0) lo = mid + 1u;
        else hi = mid;
    }
    return SRDC_ERR_NOT_FOUND;
}

int srdc_nds_read_file_id(const SrdcNdsRom *rom, uint32_t file_id, uint8_t **out_data, uint32_t *out_size) {
    uint32_t start, end, sz;
    uint8_t *buf;
    int err;
    if (!rom || !out_data || !out_size)
        return SRDC_ERR_ARG;
    *out_data = NULL;
    *out_size = 0;
    if (file_id >= rom->fat_count)
        return SRDC_ERR_NOT_FOUND;
    start = rom->fat[file_id].start;
    end   = rom->fat[file_id].end;
    if (end < start || end > rom->src.size)
        return SRDC_ERR_FORMAT;
    sz = end - start;
    buf = (uint8_t *)malloc(sz ? sz : 1);
    if (!buf) return SRDC_ERR_NOMEM;
    err = rom_read_exact(&rom->src, start, buf, sz);
    if (err != SRDC_OK) {
        free(buf);
        return err;
    }
    *out_data = buf;
    *out_size = sz;
    return SRDC_OK;
}

int srdc_nds_read_file(const SrdcNdsRom *rom, const char *path, uint8_t **out_data, uint32_t *out_size) {
    SrdcNdsFileEntry e;
    int err = srdc_nds_find_file(rom, path, &e);
    if (err != SRDC_OK)
        return err;
    return srdc_nds_read_file_id(rom, e.file_id, out_data, out_size);
}

int srdc_nds_read_banner_icon(const SrdcNdsRom *rom, uint8_t bitmap512[512], uint16_t pal16[16]) {
    uint8_t hdr4[4], palraw[32];
    uint32_t bofs;
    int err;
    if (!rom || !bitmap512 || !pal16) return SRDC_ERR_ARG;
    err = rom_read_exact(&rom->src, 0x68, hdr4, 4);
    if (err != SRDC_OK) return err;
    bofs = rd32le(hdr4);
    if (bofs == 0 || (uint64_t)bofs + 0x240 > rom->src.size) return SRDC_ERR_FORMAT;
    err = rom_read_exact(&rom->src, bofs + 0x20, bitmap512, 512);
    if (err != SRDC_OK) return err;
    err = rom_read_exact(&rom->src, bofs + 0x220, palraw, 32);
    if (err != SRDC_OK) return err;
    for (int i = 0; i < 16; i++) pal16[i] = rd16le(palraw + i * 2);
    return SRDC_OK;
}
