/* Single-disk ZIP32 installer. The central directory supplies the sizes even
 * for streaming ZIP writers. Never use archive permissions or create links. */
#include "mod_zip.h"
#include "mod_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define ZIP_TAIL (22 + 65535) /* end record + maximum comment */
#define CHUNK 32768

typedef struct {
    char *name;
    uint32_t offset, packed, size, crc;
    uint16_t flags, method;
    int directory;
} Entry;

typedef struct {
    Entry *entries;
    uint32_t offset;
    unsigned count;
} Index;

static uint16_t u16(const uint8_t *p) {
    return p[0] | (uint16_t)p[1] << 8;
}

static uint32_t u32(const uint8_t *p) {
    return u16(p) | (uint32_t)u16(p + 2) << 16;
}

/* Accept Windows separators but validate the normalized path on every OS. */
static int read_name(FILE *fp, char *name, size_t len, int *directory) {
    if (!len || len > SR_MOD_REL || fread(name, 1, len, fp) != len || memchr(name, 0, len))
        return -1;
    for (size_t i = 0; i < len; ++i)
        if (name[i] == '\\') name[i] = '/';
    *directory = name[len - 1] == '/';
    name[len - *directory] = 0;
    return sr_mod_valid_path(name) ? 0 : -1;
}

static int compare_name(const void *a, const void *b) {
    return mod_casecmp(((const Entry *)a)->name, ((const Entry *)b)->name);
}

static int compare_offset(const void *a, const void *b) {
    uint32_t x = ((const Entry *)a)->offset, y = ((const Entry *)b)->offset;
    return (x > y) - (x < y);
}

static const char *read_index(FILE *fp, size_t size, Index *idx, uint8_t *buf) {
    size_t len = size < ZIP_TAIL ? size : ZIP_TAIL;
    if (fseek(fp, (long)(size - len), SEEK_SET) || fread(buf, 1, len, fp) != len)
        return "Cannot read ZIP";
    size_t end = len - 22;
    while (u32(buf + end) != 0x06054b50 || end + 22 + u16(buf + end + 20) != len) {
        if (!end) return "Invalid ZIP end record";
        --end;
    }
    const uint8_t *record = buf + end;
    uint32_t directory_end = (uint32_t)(size - len + end);
    idx->offset = u32(record + 16);
    idx->count = u16(record + 10);
    if (u32(record + 4) || u16(record + 8) != idx->count ||
        (uint64_t)idx->offset + u32(record + 12) != directory_end)
        return "Invalid ZIP directory or unsupported split/ZIP64 archive";
    if (!idx->count || idx->count > MOD_MAX_ENTRIES)
        return "ZIP must have 1 to 8192 entries";
    idx->entries = calloc(idx->count, sizeof(Entry));
    if (!idx->entries) return "Out of memory reading ZIP";
    if (fseek(fp, idx->offset, SEEK_SET)) return "Cannot seek to ZIP directory";
    uint32_t total = 0;
    for (unsigned i = 0; i < idx->count; ++i) {
        uint8_t h[46];
        Entry *e = &idx->entries[i];
        if (fread(h, 1, sizeof(h), fp) != sizeof(h) || u32(h) != 0x02014b50 || u16(h + 34))
            return "Invalid ZIP directory entry";
        e->flags = u16(h + 8);
        e->method = u16(h + 10);
        e->crc = u32(h + 16);
        e->packed = u32(h + 20);
        e->size = u32(h + 24);
        e->offset = u32(h + 42);
        /* UTF-8, descriptor and deflate options are the only supported flags. */
        if ((e->method != 0 && e->method != 8) || (e->flags & ~(e->method ? 0x080e : 0x0808)))
            return "ZIP requires unencrypted stored or deflated entries";
        if (e->size > MOD_MAX_FILE || e->size > MOD_MAX_TOTAL - total)
            return "ZIP exceeds 128 MiB per file or 512 MiB unpacked";
        total += e->size;
        if (e->offset >= idx->offset || (!e->method && e->size != e->packed))
            return "Invalid ZIP file offset or size";
        size_t n = u16(h + 28);
        if (!n || n > SR_MOD_REL) return "Invalid ZIP path length";
        e->name = malloc(n + 1);
        if (!e->name) return "Out of memory reading ZIP paths";
        if (read_name(fp, e->name, n, &e->directory))
            return "Unsafe or invalid ZIP path";
        uint32_t attrs = u32(h + 38), type = attrs >> 28;
        if ((type && type != (e->directory ? 4u : 8u)) || (attrs & 0x0408) ||
            ((attrs & 0x10) && !e->directory) || (e->directory && e->size))
            return "ZIP links and special files are not supported";
        if (fseek(fp, u16(h + 30) + u16(h + 32), SEEK_CUR))
            return "Cannot read ZIP entry metadata";
    }
    if (ftell(fp) != (long)directory_end) return "Wrong ZIP directory length";
    qsort(idx->entries, idx->count, sizeof(Entry), compare_name);
    for (unsigned i = 1; i < idx->count; ++i)
        if (!compare_name(&idx->entries[i - 1], &idx->entries[i]))
            return "Duplicate ZIP path";
    /* Each local record must finish before the next one starts. */
    qsort(idx->entries, idx->count, sizeof(Entry), compare_offset);
    return NULL;
}

static int matches_sizes(const Entry *e, const uint8_t *p) {
    return u32(p) == e->crc && u32(p + 4) == e->packed && u32(p + 8) == e->size;
}

static int read_local(FILE *fp, const Entry *e, uint32_t limit) {
    uint8_t h[30];
    char name[SR_MOD_REL + 1];
    int directory;
    if (fseek(fp, e->offset, SEEK_SET) || fread(h, 1, sizeof(h), fp) != sizeof(h) ||
        u32(h) != 0x04034b50 || u16(h + 6) != e->flags || u16(h + 8) != e->method ||
        read_name(fp, name, u16(h + 26), &directory) || directory != e->directory ||
        strcmp(name, e->name))
        return -1;
    if (e->flags & 8) {
        /* Streaming writers can leave these fields zero until the descriptor. */
        if ((u32(h + 14) && u32(h + 14) != e->crc) ||
            (u32(h + 18) && u32(h + 18) != e->packed) ||
            (u32(h + 22) && u32(h + 22) != e->size)) return -1;
    } else if (!matches_sizes(e, h + 14)) return -1;
    uint32_t start = e->offset + 30 + u16(h + 26) + u16(h + 28);
    if ((uint64_t)start + e->packed + ((e->flags & 8) ? 12 : 0) > limit)
        return -1;
    return fseek(fp, start, SEEK_SET);
}

static int read_descriptor(FILE *fp, const Entry *e, uint32_t limit) {
    uint8_t d[16];
    if (fread(d, 1, 12, fp) != 12) return -1;
    if (matches_sizes(e, d)) return 0; /* no signature */
    if (u32(d) != 0x08074b50 || ftell(fp) > (long)limit - 4 ||
        fread(d + 12, 1, 4, fp) != 4 || !matches_sizes(e, d + 4))
        return -1;
    return 0;
}

/* Reuse the end-record buffer as two 32 KiB streaming buffers. Check the
 * actual output bound before writing, even if the directory lied about it. */
static const char *copy_entry(FILE *in, FILE *out, const Entry *e, uint8_t *buf) {
    uint32_t packed = e->packed, remaining = e->size;
    uLong crc = crc32(0, Z_NULL, 0);
    z_stream z = {0};
    const char *error = "Corrupt or truncated ZIP stream";
    if (e->method && inflateInit2(&z, -MAX_WBITS) != Z_OK)
        return "Cannot initialize ZIP decompressor";
    for (;;) {
        unsigned n = packed < CHUNK ? packed : CHUNK;
        uint8_t *data = buf;
        int done;
        if (!z.avail_in && n) {
            if (fread(buf, 1, n, in) != n) break;
            packed -= n;
            z.next_in = buf;
            z.avail_in = n;
        }
        if (e->method) {
            z.next_out = data = buf + CHUNK;
            z.avail_out = CHUNK;
            int rc = inflate(&z, Z_NO_FLUSH);
            done = rc == Z_STREAM_END;
            if (!done && rc != Z_OK) break;
            n = CHUNK - z.avail_out;
        } else {
            z.avail_in = 0;
            done = !packed;
        }
        if (n > remaining) break;
        if (n && (!out || fwrite(data, 1, n, out) != n)) {
            error = "Cannot write ZIP output";
            break;
        }
        remaining -= n;
        crc = crc32(crc, data, n);
        if (done) {
            if (!remaining && !packed && !z.avail_in)
                error = crc == e->crc ? NULL : "ZIP CRC mismatch";
            break;
        }
    }
    if (e->method) inflateEnd(&z);
    return error;
}

static const char *extract_entry(FILE *in, const Entry *e, uint32_t limit, uint8_t *buf,
                                 const char *dest, unsigned *dirs) {
    char path[SR_MOD_PATH];
    if (read_local(in, e, limit)) return "Invalid ZIP local header";
    if (sr_mod_join(path, sizeof(path), dest, e->name)) return "ZIP path too long";
    for (char *p = path + strlen(path) - strlen(e->name); ; ++p) {
        if (!*p && !e->directory) break;
        if (*p && *p != '/') continue;
        char sep = *p;
        *p = 0;
        if (sr_mod_file_type(path) != 2) {
            if (++*dirs > MOD_MAX_ENTRIES) return "Too many ZIP directories";
            if (sr_mod_mkdir(path)) return "Cannot create ZIP directory";
        }
        if (!sep) break;
        *p = sep;
    }
    FILE *out = NULL;
    if (!e->directory) {
        out = sr_mod_fopen(path, "wbx");
        if (!out) return "Duplicate path or cannot create ZIP output";
    }
    const char *error = copy_entry(in, out, e, buf);
    if (out && fclose(out)) error = "Cannot finish ZIP output";
    if (!error && (e->flags & 8) && read_descriptor(in, e, limit))
        error = "Invalid ZIP data descriptor";
    return error;
}

int sr_mod_unzip(const char *archive, const char *empty_dest, char *err, size_t errcap) {
    size_t size;
    if (!archive || sr_mod_stat(archive, &size) != 1 || !empty_dest || sr_mod_file_type(empty_dest) != 2)
        return mod_error(err, errcap, "Invalid ZIP path or staging directory");
    if (size < 22 || size > MOD_MAX_TOTAL)
        return mod_error(err, errcap, "Invalid ZIP or archive exceeds 512 MiB");
    FILE *in = sr_mod_fopen(archive, "rb");
    if (!in) return mod_error(err, errcap, "Cannot open ZIP");
    Index idx = {0};
    uint8_t *buf = malloc(ZIP_TAIL);
    const char *name = NULL;
    const char *error = buf ? read_index(in, size, &idx, buf) : "Out of memory reading ZIP";
    unsigned dirs = 0;
    for (unsigned i = 0; !error && i < idx.count; ++i) {
        name = idx.entries[i].name;
        uint32_t limit = i + 1 < idx.count ? idx.entries[i + 1].offset : idx.offset;
        error = extract_entry(in, &idx.entries[i], limit, buf, empty_dest, &dirs);
    }
    if (error) mod_error(err, errcap, "%s%s%s", error, name ? ": " : "", name ? name : "");
    else if (err && errcap) err[0] = 0;
    if (idx.entries)
        for (unsigned i = 0; i < idx.count; ++i) free(idx.entries[i].name);
    free(idx.entries);
    free(buf);
    fclose(in);
    return error ? -1 : 0;
}
