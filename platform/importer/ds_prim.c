/* Shared Nintendo DS compression, NARC, BBG, twiddle, buffer, and I/O primitives. */
#include "ds_prim.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define ds_mkdir1(p) _mkdir(p)
#else
#include <unistd.h>
#define ds_mkdir1(p) mkdir((p), 0755)
#endif

/* ----------------------------------------------------------------------------
 * Morton twiddle (PVR texture layout)
 * ---------------------------------------------------------------------------- */
uint32_t ds_twiddle_index(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint32_t s = w < h ? w : h;
    uint32_t blk = (w > h) ? (x / s) : (y / s);
    uint32_t idx = 0, bit = 0;
    x %= s;
    y %= s;
    while ((1u << bit) < s) {
        idx |= ((y >> bit) & 1u) << (2u * bit);
        idx |= ((x >> bit) & 1u) << (2u * bit + 1u);
        bit++;
    }
    return blk * s * s + idx;
}

void ds_twiddle_8(const uint8_t *src, uint32_t w, uint32_t h, uint8_t *dst) {
    uint32_t x, y;
    for (y = 0; y < h; y++) {
        const uint8_t *row = src + (size_t)y * w;
        for (x = 0; x < w; x++) {
            dst[ds_twiddle_index(x, y, w, h)] = row[x];
        }
    }
}

/* ----------------------------------------------------------------------------
 * DS BIOS-style decompression (0x00, 0x10 LZ10, 0x11 LZ11, 0x24/0x28 Huff, 0x30 RLE)
 * ---------------------------------------------------------------------------- */
static int parse_comp_hdr(const uint8_t *src, uint32_t len, uint8_t *kind, uint32_t *size, uint32_t *pos) {
    uint32_t h;
    if (len < 4) return SRDC_ERR_FORMAT;
    h = ds_rd32(src);
    *kind = (uint8_t)(h & 0xFFu);
    *size = h >> 8;
    *pos  = 4;
    if (*size == 0) {
        if (len < 8) return SRDC_ERR_FORMAT;
        *size = ds_rd32(src + 4);
        *pos  = 8;
    }
    return SRDC_OK;
}

static int dec_lz10(const uint8_t *src, uint32_t src_len, uint32_t size, uint32_t pos, uint8_t *out) {
    uint32_t op = 0;
    while (op < size) {
        uint8_t flags;
        int bit;
        if (pos >= src_len) return SRDC_ERR_FORMAT;
        flags = src[pos++];
        for (bit = 0; bit < 8 && op < size; bit++) {
            if (flags & (0x80u >> bit)) {
                uint8_t b0, b1;
                uint32_t ln, disp, k;
                if (pos + 1 >= src_len) return SRDC_ERR_FORMAT;
                b0 = src[pos++];
                b1 = src[pos++];
                ln   = (uint32_t)(b0 >> 4) + 3u;
                disp = ((((uint32_t)(b0 & 0x0Fu)) << 8) | b1) + 1u;
                if (disp > op) return SRDC_ERR_FORMAT;
                for (k = 0; k < ln && op < size; k++) {
                    out[op] = out[op - disp];
                    op++;
                }
            } else {
                if (pos >= src_len) return SRDC_ERR_FORMAT;
                out[op++] = src[pos++];
            }
        }
    }
    return SRDC_OK;
}

static int dec_lz11(const uint8_t *src, uint32_t src_len, uint32_t size, uint32_t pos, uint8_t *out) {
    uint32_t op = 0;
    while (op < size) {
        uint8_t flags;
        int bit;
        if (pos >= src_len) return SRDC_ERR_FORMAT;
        flags = src[pos++];
        for (bit = 0; bit < 8 && op < size; bit++) {
            if (flags & (0x80u >> bit)) {
                uint8_t b0;
                uint32_t ind, ln, disp, k;
                if (pos + 1 >= src_len) return SRDC_ERR_FORMAT;
                b0  = src[pos];
                ind = b0 >> 4;
                if (ind == 0) {
                    if (pos + 2 >= src_len) return SRDC_ERR_FORMAT;
                    ln   = ((((uint32_t)(b0 & 0x0Fu)) << 4) | (src[pos + 1] >> 4)) + 0x11u;
                    disp = ((((uint32_t)(src[pos + 1] & 0x0Fu)) << 8) | src[pos + 2]) + 1u;
                    pos += 3;
                } else if (ind == 1) {
                    if (pos + 3 >= src_len) return SRDC_ERR_FORMAT;
                    ln   = ((((uint32_t)(b0 & 0x0Fu)) << 12) | ((uint32_t)src[pos + 1] << 4) | (src[pos + 2] >> 4)) + 0x111u;
                    disp = ((((uint32_t)(src[pos + 2] & 0x0Fu)) << 8) | src[pos + 3]) + 1u;
                    pos += 4;
                } else {
                    ln   = ind + 1u;
                    disp = ((((uint32_t)(b0 & 0x0Fu)) << 8) | src[pos + 1]) + 1u;
                    pos += 2;
                }
                if (disp > op) return SRDC_ERR_FORMAT;
                for (k = 0; k < ln && op < size; k++) {
                    out[op] = out[op - disp];
                    op++;
                }
            } else {
                if (pos >= src_len) return SRDC_ERR_FORMAT;
                out[op++] = src[pos++];
            }
        }
    }
    return SRDC_OK;
}

static int dec_rle(const uint8_t *src, uint32_t src_len, uint32_t size, uint32_t pos, uint8_t *out) {
    uint32_t op = 0;
    while (op < size) {
        uint8_t f;
        if (pos >= src_len) return SRDC_ERR_FORMAT;
        f = src[pos++];
        if (f & 0x80u) {
            uint32_t ln = (uint32_t)(f & 0x7Fu) + 3u;
            uint8_t v;
            if (pos >= src_len) return SRDC_ERR_FORMAT;
            v = src[pos++];
            if (op + ln > size) ln = size - op;
            memset(out + op, v, ln);
            op += ln;
        } else {
            uint32_t ln = (uint32_t)(f & 0x7Fu) + 1u;
            if (pos + ln > src_len) return SRDC_ERR_FORMAT;
            if (op + ln > size) ln = size - op;
            memcpy(out + op, src + pos, ln);
            pos += (uint32_t)(f & 0x7Fu) + 1u;
            op += ln;
        }
    }
    return SRDC_OK;
}

static int dec_huff(const uint8_t *src, uint32_t src_len, uint32_t size, uint32_t pos, int bits, uint8_t *out) {
    uint32_t tree_sz, stream, acc = 0, nacc = 0;
    uint32_t op = 0, nib_half = 0;
    uint8_t cur_byte = 0;
    if (pos >= src_len) return SRDC_ERR_FORMAT;
    tree_sz = ((uint32_t)src[pos] + 1u) * 2u;
    stream = pos + tree_sz;
    if (stream > src_len) return SRDC_ERR_FORMAT;

    while (op < size) {
        uint32_t node = pos + 1u;
        for (;;) {
            uint32_t bit, child;
            uint8_t nd;
            if (nacc == 0) {
                if (stream + 4u > src_len) return SRDC_ERR_FORMAT;
                acc = ds_rd32(src + stream);
                stream += 4u;
                nacc = 32;
            }
            bit = (acc >> 31) & 1u;
            acc <<= 1;
            nacc--;
            if (node >= src_len) return SRDC_ERR_FORMAT;
            nd = src[node];
            child = (node & ~1u) + ((uint32_t)(nd & 0x3Fu) * 2u) + 2u + bit;
            if (child >= src_len) return SRDC_ERR_FORMAT;
            if (nd & (bit ? 0x40u : 0x80u)) {
                uint8_t sym = src[child];
                if (bits == 8) {
                    out[op++] = sym;
                } else {
                    if (!nib_half) {
                        cur_byte = sym & 0x0Fu;
                        nib_half = 1;
                    } else {
                        out[op++] = (uint8_t)(cur_byte | ((sym & 0x0Fu) << 4));
                        nib_half = 0;
                    }
                }
                break;
            }
            node = child;
        }
    }
    return SRDC_OK;
}

int ds_decompress(const uint8_t *src, uint32_t src_len, uint8_t **out, uint32_t *out_len) {
    uint8_t kind = 0;
    uint32_t size = 0, pos = 0;
    uint8_t *dst;
    int err;

    if (!src || !out || !out_len) return SRDC_ERR_ARG;
    *out = NULL;
    *out_len = 0;

    err = parse_comp_hdr(src, src_len, &kind, &size, &pos);
    if (err != SRDC_OK) return err;
    if (size > 64u * 1024u * 1024u) return SRDC_ERR_FORMAT;

    dst = (uint8_t *)malloc(size ? size : 1);
    if (!dst) return SRDC_ERR_NOMEM;

    if (kind == 0x00) {
        if (pos + size > src_len) { free(dst); return SRDC_ERR_FORMAT; }
        memcpy(dst, src + pos, size);
        err = SRDC_OK;
    } else if (kind == 0x10) {
        err = dec_lz10(src, src_len, size, pos, dst);
    } else if (kind == 0x11) {
        err = dec_lz11(src, src_len, size, pos, dst);
    } else if (kind == 0x30) {
        err = dec_rle(src, src_len, size, pos, dst);
    } else if (kind == 0x24) {
        err = dec_huff(src, src_len, size, pos, 4, dst);
    } else if (kind == 0x28) {
        err = dec_huff(src, src_len, size, pos, 8, dst);
    } else {
        /* Compress_GetData default: stored if (kind & 0xF0) == 0 */
        if ((kind & 0xF0u) == 0 && pos + size <= src_len) {
            memcpy(dst, src + pos, size);
            err = SRDC_OK;
        } else {
            err = SRDC_ERR_FORMAT;
        }
    }

    if (err != SRDC_OK) {
        free(dst);
        return err;
    }
    *out = dst;
    *out_len = size;
    return SRDC_OK;
}

int ds_maybe_decompress(const uint8_t *src, uint32_t src_len, uint8_t **out, uint32_t *out_len) {
    uint8_t kind = 0;
    uint32_t size = 0, pos = 0;
    if (!src || !out || !out_len) return SRDC_ERR_ARG;
    if (src_len >= 4 && (memcmp(src, "NARC", 4) == 0 || memcmp(src, "BAC\n", 4) == 0)) {
        uint8_t *copy = (uint8_t *)malloc(src_len ? src_len : 1);
        if (!copy) return SRDC_ERR_NOMEM;
        memcpy(copy, src, src_len);
        *out = copy;
        *out_len = src_len;
        return SRDC_OK;
    }
    if (src_len >= 5 && parse_comp_hdr(src, src_len, &kind, &size, &pos) == SRDC_OK &&
        (kind == 0x10 || kind == 0x11) && size > 0 && size < 64u * 1024u * 1024u) {
        if (ds_decompress(src, src_len, out, out_len) == SRDC_OK)
            return SRDC_OK;
    }
    {
        uint8_t *copy = (uint8_t *)malloc(src_len ? src_len : 1);
        if (!copy) return SRDC_ERR_NOMEM;
        memcpy(copy, src, src_len);
        *out = copy;
        *out_len = src_len;
        return SRDC_OK;
    }
}

/* ----------------------------------------------------------------------------
 * NARC parser
 * ---------------------------------------------------------------------------- */
static void narc_walk_btnf(const uint8_t *btnf, uint32_t btnf_len, uint16_t dir_id,
                           uint16_t ndirs, const char *prefix, DsNarcEntry *entries,
                           uint32_t count, int depth) {
    uint32_t idx, off, p;
    uint16_t fid;
    if (depth > 24 || dir_id < 0xF000u) return;
    idx = (uint32_t)(dir_id - 0xF000u);
    if (idx >= ndirs || (idx + 1u) * 8u > btnf_len) return;
    off = ds_rd32(btnf + idx * 8u);
    fid = ds_rd16(btnf + idx * 8u + 4u);
    if (off >= btnf_len) return;
    p = off;
    while (p < btnf_len) {
        uint8_t ln = btnf[p++];
        uint32_t nlen;
        char full[512];
        if (ln == 0) break;
        nlen = ln & 0x7Fu;
        if (p + nlen > btnf_len) break;
        if (prefix[0])
            snprintf(full, sizeof(full), "%s/%.*s", prefix, (int)nlen, (const char *)(btnf + p));
        else
            snprintf(full, sizeof(full), "%.*s", (int)nlen, (const char *)(btnf + p));
        p += nlen;
        if (ln & 0x80u) {
            uint16_t sub;
            if (p + 2u > btnf_len) break;
            sub = ds_rd16(btnf + p);
            p += 2u;
            narc_walk_btnf(btnf, btnf_len, sub, ndirs, full, entries, count, depth + 1);
        } else {
            if (fid < count) {
                free(entries[fid].name);
                entries[fid].name = (char *)malloc(strlen(full) + 1);
                if (entries[fid].name) strcpy(entries[fid].name, full);
            }
            fid++;
        }
    }
}

int ds_narc_open_mem(const uint8_t *raw, uint32_t raw_len, int auto_decompress, DsNarc *out) {
    uint8_t *buf = NULL;
    uint32_t blen = 0;
    uint16_t hdr_sz, nsec;
    uint32_t pos, i;
    uint32_t btaf_off = 0, btnf_off = 0, btnf_sz = 0, gmif_off = 0;
    int has_btaf = 0, has_btnf = 0, has_gmif = 0;
    uint32_t count;

    if (!raw || !out) return SRDC_ERR_ARG;
    memset(out, 0, sizeof(*out));

    if (auto_decompress) {
        int err = ds_maybe_decompress(raw, raw_len, &buf, &blen);
        if (err != SRDC_OK) return err;
    } else {
        buf = (uint8_t *)malloc(raw_len ? raw_len : 1);
        if (!buf) return SRDC_ERR_NOMEM;
        memcpy(buf, raw, raw_len);
        blen = raw_len;
    }

    if (blen < 16 || memcmp(buf, "NARC", 4) != 0) {
        free(buf);
        return SRDC_ERR_FORMAT;
    }
    hdr_sz = ds_rd16(buf + 12);
    nsec   = ds_rd16(buf + 14);
    pos = hdr_sz;
    for (i = 0; i < nsec && pos + 8u <= blen; i++) {
        uint32_t ssz = ds_rd32(buf + pos + 4);
        if (ssz < 8u || pos + ssz > blen) break;
        if (memcmp(buf + pos, "BTAF", 4) == 0) { btaf_off = pos; has_btaf = 1; }
        else if (memcmp(buf + pos, "BTNF", 4) == 0) { btnf_off = pos; btnf_sz = ssz; has_btnf = 1; }
        else if (memcmp(buf + pos, "GMIF", 4) == 0) { gmif_off = pos; has_gmif = 1; }
        pos += ssz;
    }
    if (!has_btaf || !has_gmif || btaf_off + 12u > blen) {
        free(buf);
        return SRDC_ERR_FORMAT;
    }

    count = ds_rd16(buf + btaf_off + 8);
    if (btaf_off + 12u + count * 8u > blen) {
        free(buf);
        return SRDC_ERR_FORMAT;
    }

    out->buf = buf;
    out->buf_len = blen;
    out->count = count;
    out->entries = (DsNarcEntry *)calloc(count ? count : 1, sizeof(DsNarcEntry));
    if (!out->entries) {
        free(buf);
        memset(out, 0, sizeof(*out));
        return SRDC_ERR_NOMEM;
    }

    for (i = 0; i < count; i++) {
        uint32_t s = ds_rd32(buf + btaf_off + 12u + i * 8u);
        uint32_t e = ds_rd32(buf + btaf_off + 16u + i * 8u);
        uint32_t abs_s = gmif_off + 8u + s;
        uint32_t abs_e = gmif_off + 8u + e;
        char defname[32];
        if (abs_e < abs_s || abs_e > blen) {
            ds_narc_free(out);
            return SRDC_ERR_FORMAT;
        }
        snprintf(defname, sizeof(defname), "%04u.bin", i);
        out->entries[i].name = (char *)malloc(strlen(defname) + 1);
        if (out->entries[i].name) strcpy(out->entries[i].name, defname);
        out->entries[i].offset = abs_s;
        out->entries[i].size   = abs_e - abs_s;
    }

    if (has_btnf && btnf_sz >= 16u) {
        const uint8_t *btnf = buf + btnf_off + 8u;
        uint32_t bl = btnf_sz - 8u;
        uint32_t sub_off = ds_rd32(btnf);
        uint16_t ndirs   = ds_rd16(btnf + 6);
        if (!(sub_off <= 8u && ndirs <= 1u && sub_off < bl && btnf[sub_off] == 0)) {
            narc_walk_btnf(btnf, bl, 0xF000u, ndirs, "", out->entries, count, 0);
        }
    }

    return SRDC_OK;
}

int ds_narc_open_rom(const SrdcNdsRom *rom, const char *nitro_path, int auto_decompress, DsNarc *out) {
    uint8_t *raw = NULL;
    uint32_t raw_len = 0;
    int err = srdc_nds_read_file(rom, nitro_path, &raw, &raw_len);
    if (err != SRDC_OK) return err;
    err = ds_narc_open_mem(raw, raw_len, auto_decompress, out);
    srdc_free(raw);
    return err;
}

void ds_narc_free(DsNarc *n) {
    uint32_t i;
    if (!n) return;
    for (i = 0; i < n->count; i++)
        free(n->entries[i].name);
    free(n->entries);
    free(n->buf);
    memset(n, 0, sizeof(*n));
}

int ds_narc_find(const DsNarc *n, const char *name) {
    uint32_t i;
    if (!n || !name) return -1;
    for (i = 0; i < n->count; i++) {
        if (n->entries[i].name && strcmp(n->entries[i].name, name) == 0)
            return (int)i;
    }
    return -1;
}

/* ----------------------------------------------------------------------------
 * BBG decoder (matches stage2dc.py decode_bbg)
 * ---------------------------------------------------------------------------- */
int ds_bbg_palette(const uint8_t *bbg, uint32_t bbg_len, uint8_t **out_pal, uint32_t *out_len) {
    uint32_t pal_off;
    if (!bbg || bbg_len < 24 || memcmp(bbg, "BBG\0", 4) != 0)
        return SRDC_ERR_FORMAT;
    pal_off = ds_rd32(bbg + 16);
    if (pal_off >= bbg_len) return SRDC_ERR_FORMAT;
    return ds_decompress(bbg + pal_off, bbg_len - pal_off, out_pal, out_len);
}

int ds_bbg_decode(const uint8_t *bbg, uint32_t bbg_len, DsBbg *out) {
    uint32_t chr_off, scr_off, pal_off;
    uint8_t *ch = NULL, *scr = NULL, *pal = NULL;
    uint32_t ch_len = 0, scr_len = 0, pal_len = 0;
    uint32_t tx, ty, py, px;
    int err;

    if (!bbg || !out || bbg_len < 32 || memcmp(bbg, "BBG\0", 4) != 0)
        return SRDC_ERR_FORMAT;
    memset(out, 0, sizeof(*out));

    chr_off      = ds_rd32(bbg + 8);
    scr_off      = ds_rd32(bbg + 12);
    pal_off      = ds_rd32(bbg + 16);
    out->flags   = ds_rd32(bbg + 20);
    out->w_tiles = ds_rd16(bbg + 24);
    out->h_tiles = ds_rd16(bbg + 26);
    out->unk1c   = ds_rd32(bbg + 28);
    out->type    = out->flags & 0xFu;
    out->bpp     = (out->type == 1u) ? 4u : 8u;
    out->w       = out->w_tiles * 8u;
    out->h       = out->h_tiles * 8u;

    if (chr_off >= bbg_len || scr_off >= bbg_len || pal_off >= bbg_len)
        return SRDC_ERR_FORMAT;

    err = ds_decompress(bbg + chr_off, bbg_len - chr_off, &ch, &ch_len);
    if (err != SRDC_OK) goto fail;
    err = ds_decompress(bbg + scr_off, bbg_len - scr_off, &scr, &scr_len);
    if (err != SRDC_OK) goto fail;
    err = ds_decompress(bbg + pal_off, bbg_len - pal_off, &pal, &pal_len);
    if (err != SRDC_OK) goto fail;

    if (scr_len < out->w_tiles * out->h_tiles * 2u) {
        err = SRDC_ERR_FORMAT;
        goto fail;
    }

    out->img = (uint8_t *)calloc((size_t)out->w * out->h, 1);
    if (!out->img) { err = SRDC_ERR_NOMEM; goto fail; }
    out->pal = pal;
    out->pal_len = pal_len;
    pal = NULL;

    for (ty = 0; ty < out->h_tiles; ty++) {
        for (tx = 0; tx < out->w_tiles; tx++) {
            uint16_t ent = ds_rd16(scr + (ty * out->w_tiles + tx) * 2u);
            uint32_t cid = ent & 0x3FFu;
            uint32_t hflip = (ent >> 10) & 1u;
            uint32_t vflip = (ent >> 11) & 1u;
            uint32_t bank  = (ent >> 12) & 0xFu;

            for (py = 0; py < 8; py++) {
                uint32_t sy = vflip ? (7u - py) : py;
                uint8_t *dst_row = out->img + (size_t)(ty * 8u + py) * out->w + tx * 8u;
                for (px = 0; px < 8; px++) {
                    uint32_t sx = hflip ? (7u - px) : px;
                    uint8_t v = 0;
                    if (out->bpp == 4u) {
                        uint32_t boff = cid * 32u + sy * 4u + (sx >> 1);
                        if (boff < ch_len)
                            v = (sx & 1u) ? (uint8_t)(ch[boff] >> 4) : (uint8_t)(ch[boff] & 0x0Fu);
                        if (v != 0)
                            v = (uint8_t)(v + bank * 16u);
                    } else {
                        uint32_t boff = cid * 64u + sy * 8u + sx;
                        if (boff < ch_len)
                            v = ch[boff];
                    }
                    dst_row[px] = v;
                }
            }
        }
    }

    free(ch);
    free(scr);
    return SRDC_OK;

fail:
    free(ch);
    free(scr);
    free(pal);
    ds_bbg_free(out);
    return err;
}

void ds_bbg_free(DsBbg *b) {
    if (!b) return;
    free(b->img);
    free(b->pal);
    memset(b, 0, sizeof(*b));
}

/* ----------------------------------------------------------------------------
 * Dynamic byte buffer
 * ---------------------------------------------------------------------------- */
int ds_buf_reserve(DsBuf *b, uint32_t add) {
    if (b->len + add > b->cap) {
        uint32_t cap = b->cap ? b->cap * 2u : 4096u;
        uint8_t *p;
        while (cap < b->len + add) cap *= 2u;
        p = (uint8_t *)realloc(b->data, cap);
        if (!p) return SRDC_ERR_NOMEM;
        b->data = p;
        b->cap = cap;
    }
    return SRDC_OK;
}

int ds_buf_append(DsBuf *b, const void *src, uint32_t n) {
    int err;
    if (n == 0) return SRDC_OK;
    err = ds_buf_reserve(b, n);
    if (err != SRDC_OK) return err;
    memcpy(b->data + b->len, src, n);
    b->len += n;
    return SRDC_OK;
}

int ds_buf_u8(DsBuf *b, uint8_t v) {
    return ds_buf_append(b, &v, 1);
}

int ds_buf_u16(DsBuf *b, uint16_t v) {
    uint8_t tmp[2];
    ds_wr16(tmp, v);
    return ds_buf_append(b, tmp, 2);
}

int ds_buf_u32(DsBuf *b, uint32_t v) {
    uint8_t tmp[4];
    ds_wr32(tmp, v);
    return ds_buf_append(b, tmp, 4);
}

int ds_buf_zeros(DsBuf *b, uint32_t n) {
    int err;
    if (n == 0) return SRDC_OK;
    err = ds_buf_reserve(b, n);
    if (err != SRDC_OK) return err;
    memset(b->data + b->len, 0, n);
    b->len += n;
    return SRDC_OK;
}

int ds_buf_align(DsBuf *b, uint32_t align) {
    uint32_t rem = b->len % align;
    if (rem == 0) return SRDC_OK;
    return ds_buf_zeros(b, align - rem);
}

void ds_buf_free(DsBuf *b) {
    if (!b) return;
    free(b->data);
    memset(b, 0, sizeof(*b));
}

/* ----------------------------------------------------------------------------
 * Filesystem & vmem helpers
 * ---------------------------------------------------------------------------- */
int ds_mkdir_p(const char *path) {
    char tmp[1024];
    size_t len, i;
    if (!path || !path[0]) return SRDC_ERR_ARG;
    len = strlen(path);
    if (len >= sizeof(tmp)) return SRDC_ERR_ARG;
    memcpy(tmp, path, len + 1);
    for (i = 1; i < len; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved = tmp[i];
            if (i == 2 && tmp[1] == ':') continue; /* Windows drive root C:\ */
            tmp[i] = '\0';
            ds_mkdir1(tmp);
            tmp[i] = saved;
        }
    }
    ds_mkdir1(tmp);
    {
        struct stat st;
        if (stat(tmp, &st) == 0 && S_ISDIR(st.st_mode))
            return SRDC_OK;
    }
    return SRDC_ERR_IO;
}

int ds_write_file(const char *path, const void *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return SRDC_ERR_IO;
    if (len > 0 && fwrite(data, 1, len, f) != len) {
        fclose(f);
        return SRDC_ERR_IO;
    }
    fclose(f);
    return SRDC_OK;
}

int ds_read_file(const char *path, uint8_t **out, uint32_t *out_len) {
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
    if (!b) { fclose(f); return SRDC_ERR_NOMEM; }
    if (sz > 0 && fread(b, 1, (size_t)sz, f) != (size_t)sz) {
        free(b);
        fclose(f);
        return SRDC_ERR_IO;
    }
    fclose(f);
    *out = b;
    *out_len = (uint32_t)sz;
    return SRDC_OK;
}

const uint8_t *ds_vmem_ptr(const uint8_t *bin, uint32_t bin_len, uint32_t base_addr,
                           uint32_t vaddr, uint32_t need) {
    uint32_t off;
    if (!bin || vaddr < base_addr) return NULL;
    off = vaddr - base_addr;
    if (off > bin_len || need > bin_len - off) return NULL;
    return bin + off;
}

const uint8_t *ds_rom_mem(const uint8_t *arm9, uint32_t arm9_len,
                          const uint8_t *ov, uint32_t ov_len,
                          uint32_t addr, uint32_t need) {
    const uint8_t *p = ds_vmem_ptr(arm9, arm9_len, SRDC_ARM9_BASE, addr, need);
    if (p) return p;
    return ds_vmem_ptr(ov, ov_len, SRDC_OV_BASE, addr, need);
}

void ds_path_join(char *dst, size_t cap, const char *a, const char *b) {
    size_t la = a ? strlen(a) : 0;
    size_t lb = b ? strlen(b) : 0;
    size_t pos = 0;
    if (cap == 0) return;
    if (la > 0) {
        size_t n = (la < cap - 1) ? la : (cap - 1);
        memcpy(dst, a, n);
        pos = n;
        if (pos < cap - 1 && dst[pos - 1] != '/' && dst[pos - 1] != '\\')
            dst[pos++] = '/';
    }
    if (lb > 0 && pos < cap - 1) {
        size_t rem = cap - 1 - pos;
        size_t n = (lb < rem) ? lb : rem;
        memcpy(dst + pos, b, n);
        pos += n;
    }
    dst[pos] = '\0';
}

void ds_path_join3(char *dst, size_t cap, const char *a, const char *b, const char *c) {
    char tmp[1024];
    ds_path_join(tmp, sizeof(tmp), a, b);
    ds_path_join(dst, cap, tmp, c);
}

/* ----------------------------------------------------------------------------
 * Extended BBG loader (handles menubg, uibg, bossexdata, csdata)
 * ---------------------------------------------------------------------------- */
static int bbg_sub_decomp(const uint8_t *data, uint32_t len, uint32_t off,
                          uint8_t **out, uint32_t *out_len) {
    *out = NULL;
    *out_len = 0;
    if (!off || off + 4 > len) return SRDC_OK;
    if (data[off] == 0 && (ds_rd32(data + off) >> 8) == 0) return SRDC_OK;
    if (ds_decompress(data + off, len - off, out, out_len) != SRDC_OK) {
        *out = NULL;
        *out_len = 0;
    }
    return SRDC_OK;
}

int ds_bbg_load_ex(const uint8_t *data, uint32_t len, int tile_base, int wrap_tile_base, DsBbgEx *out) {
    uint32_t ochr, oscr, opal, flags;
    uint16_t wt, ht, pofs, pslot;
    uint8_t *chars = NULL, *scr = NULL, *palraw = NULL;
    uint32_t chars_len = 0, scr_len = 0, pal_len = 0;
    uint32_t W, H, tsz, nchar;
    int bpp8;

    memset(out, 0, sizeof(*out));
    if (!data || len < 32 || memcmp(data, "BBG\0", 4) != 0)
        return SRDC_ERR_FORMAT;

    ochr  = ds_rd32(data + 8);
    oscr  = ds_rd32(data + 12);
    opal  = ds_rd32(data + 16);
    flags = ds_rd32(data + 20);
    wt    = ds_rd16(data + 24);
    ht    = ds_rd16(data + 26);
    pofs  = ds_rd16(data + 28);
    pslot = ds_rd16(data + 30);

    bbg_sub_decomp(data, len, ochr, &chars, &chars_len);
    bbg_sub_decomp(data, len, oscr, &scr, &scr_len);
    bbg_sub_decomp(data, len, opal, &palraw, &pal_len);

    W = (uint32_t)wt * 8u;
    H = (uint32_t)ht * 8u;
    bpp8 = ((flags & 0xFu) != 1u);
    tsz = bpp8 ? 64u : 32u;
    nchar = chars_len / tsz;

    out->type = (uint16_t)(flags & 0xFu);
    out->flags = (uint16_t)(flags & 0xFFFFu);
    out->w_tiles = wt;
    out->h_tiles = ht;
    out->w = (uint16_t)W;
    out->h = (uint16_t)H;
    out->pofs = pofs;
    out->pslot = pslot;
    out->screen = scr;
    out->screen_len = scr_len;

    out->npal = pal_len / 2u;
    if (out->npal > 0) {
        out->pal = (uint16_t *)malloc(out->npal * sizeof(uint16_t));
        if (!out->pal) { free(chars); free(palraw); ds_bbg_ex_free(out); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < out->npal; i++)
            out->pal[i] = ds_rd16(palraw + i * 2u);
    }
    free(palraw);

    out->px = (uint8_t *)calloc((size_t)W * (size_t)H + 1u, 1);
    if (!out->px) { free(chars); ds_bbg_ex_free(out); return SRDC_ERR_NOMEM; }

    for (uint32_t ty = 0; ty < ht; ty++) {
        for (uint32_t tx = 0; tx < wt; tx++) {
            uint32_t i = ty * wt + tx;
            if (2u * i + 2u > scr_len) continue;
            uint16_t e = ds_rd16(scr + 2u * i);
            int32_t c = (int32_t)(e & 0x3FFu) - tile_base;
            if (wrap_tile_base) c &= 0x3FF;
            if (c < 0 || (uint32_t)c >= nchar) continue;
            int hf = (e >> 10) & 1;
            int vf = (e >> 11) & 1;
            uint32_t bank = e >> 12;
            uint32_t base = (uint32_t)c * tsz;
            for (uint32_t y = 0; y < 8; y++) {
                uint32_t sy = vf ? (7u - y) : y;
                uint32_t row = (ty * 8u + y) * W + tx * 8u;
                for (uint32_t x = 0; x < 8; x++) {
                    uint32_t sx = hf ? (7u - x) : x;
                    if (bpp8) {
                        uint8_t v = chars[base + sy * 8u + sx];
                        if (v) out->px[row + x] = v;
                    } else {
                        uint8_t byte = chars[base + sy * 4u + (sx >> 1)];
                        uint8_t v = (sx & 1u) ? (byte >> 4) : (byte & 0xFu);
                        if (v) out->px[row + x] = (uint8_t)((bank * 16u + v) & 0xFFu);
                    }
                }
            }
        }
    }
    free(chars);
    return SRDC_OK;
}

void ds_bbg_ex_free(DsBbgEx *b) {
    if (!b) return;
    free(b->px);
    free(b->pal);
    free(b->screen);
    memset(b, 0, sizeof(*b));
}

int ds_write_mnbg(const char *path, uint16_t w, uint16_t h, uint16_t type,
                  uint16_t pofs, uint16_t pslot, const uint16_t pal256[256], const uint8_t *px) {
    DsBuf b = {0};
    ds_buf_append(&b, "MNBG", 4);
    ds_buf_u16(&b, w);
    ds_buf_u16(&b, h);
    ds_buf_u16(&b, type);
    ds_buf_u16(&b, pofs);
    ds_buf_u16(&b, pslot);
    ds_buf_u16(&b, 0);
    for (int i = 0; i < 256; i++) ds_buf_u16(&b, pal256[i]);
    ds_buf_append(&b, px, (uint32_t)w * (uint32_t)h);
    int rc = ds_write_file(path, b.data, b.len);
    ds_buf_free(&b);
    return rc;
}

int ds_write_section_table(const char magic[4], const DsSection *secs, uint32_t nsec, const char *path) {
    DsBuf out = {0}, body = {0};
    uint32_t off = (8u + 20u * nsec + 3u) & ~3u;
    ds_buf_append(&out, magic, 4);
    ds_buf_u16(&out, 1);
    ds_buf_u16(&out, (uint16_t)nsec);
    for (uint32_t i = 0; i < nsec; i++) {
        ds_buf_align(&body, 4);
        char nm[12];
        memset(nm, 0, sizeof(nm));
        size_t ln = strlen(secs[i].name);
        if (ln > 11) ln = 11;
        memcpy(nm, secs[i].name, ln);
        ds_buf_append(&out, nm, 12);
        ds_buf_u32(&out, off + body.len);
        ds_buf_u32(&out, secs[i].size);
        if (secs[i].size > 0) ds_buf_append(&body, secs[i].data, secs[i].size);
    }
    while (out.len < off) ds_buf_u8(&out, 0);
    if (body.len > 0) ds_buf_append(&out, body.data, body.len);
    /* RUID / RMND pad trailing body to 4 bytes only if caller expects it?
       Check: uidata.py & uibg.py pad every section AFTER data (so file ends 4-aligned).
       menudata.py & csdata.py pad BEFORE each section (so last section is NOT padded).
       Keep magic-aware padding to match byte-for-byte! */
    if (memcmp(magic, "RUID", 4) == 0) ds_buf_align(&out, 4);
    int rc = ds_write_file(path, out.data, out.len);
    ds_buf_free(&out);
    ds_buf_free(&body);
    return rc;
}

/* ----------------------------------------------------------------------------
 * Lightweight NNS G3D header helpers (BMD0 model/node names, anim frame counts)
 * ---------------------------------------------------------------------------- */
static int g3d_find_block(const uint8_t *d, uint32_t len, const char magic4[4], uint32_t *out_off) {
    if (len < 16) return SRDC_ERR_FORMAT;
    if (ds_rd16(d + 4) != 0xFEFFu) return SRDC_ERR_FORMAT;
    uint16_t hsize = ds_rd16(d + 12);
    uint16_t nblk  = ds_rd16(d + 14);
    for (uint16_t i = 0; i < nblk; i++) {
        uint32_t pos = (uint32_t)hsize + 4u * i;
        if (pos + 4 > len) return SRDC_ERR_FORMAT;
        uint32_t bo = ds_rd32(d + pos);
        if (bo + 4 <= len && memcmp(d + bo, magic4, 4) == 0) {
            *out_off = bo;
            return SRDC_OK;
        }
    }
    return SRDC_ERR_NOT_FOUND;
}

typedef struct {
    char     name[17];
    uint32_t data_off;
    uint16_t size_unit;
} G3dDictEnt;

static int g3d_read_dict(const uint8_t *d, uint32_t len, uint32_t off,
                         G3dDictEnt **out_ents, uint32_t *out_num) {
    *out_ents = NULL;
    *out_num = 0;
    if (off + 8 > len) return SRDC_ERR_FORMAT;
    if (d[off] != 0) return SRDC_ERR_FORMAT;
    uint8_t num = d[off + 1];
    uint16_t ofs_entry = ds_rd16(d + off + 6);
    uint32_t eo = off + ofs_entry;
    if (eo + 4 > len) return SRDC_ERR_FORMAT;
    uint16_t size_unit = ds_rd16(d + eo);
    uint16_t ofs_name  = ds_rd16(d + eo + 2);
    if (num == 0) return SRDC_OK;
    G3dDictEnt *ents = (G3dDictEnt *)calloc(num, sizeof(G3dDictEnt));
    if (!ents) return SRDC_ERR_NOMEM;
    for (uint32_t i = 0; i < num; i++) {
        uint32_t doff = eo + 4u + i * size_unit;
        uint32_t noff = eo + ofs_name + 16u * i;
        if (doff + size_unit > len || noff + 16u > len) { free(ents); return SRDC_ERR_FORMAT; }
        ents[i].data_off = doff;
        ents[i].size_unit = size_unit;
        memcpy(ents[i].name, d + noff, 16);
        ents[i].name[16] = '\0';
    }
    *out_ents = ents;
    *out_num = num;
    return SRDC_OK;
}

int ds_g3d_bmd_meta(const uint8_t *data, uint32_t len, DsG3dModelMeta **out_models, uint32_t *out_count) {
    *out_models = NULL;
    *out_count = 0;
    uint32_t bo = 0;
    int rc = g3d_find_block(data, len, "MDL0", &bo);
    if (rc == SRDC_ERR_NOT_FOUND) return SRDC_OK; /* BTX0 has no MDL0 */
    if (rc != SRDC_OK) return rc;

    G3dDictEnt *mdict = NULL;
    uint32_t nmod = 0;
    rc = g3d_read_dict(data, len, bo + 8u, &mdict, &nmod);
    if (rc != SRDC_OK) return rc;

    DsG3dModelMeta *mods = (DsG3dModelMeta *)calloc(nmod ? nmod : 1u, sizeof(DsG3dModelMeta));
    if (!mods) { free(mdict); return SRDC_ERR_NOMEM; }

    for (uint32_t i = 0; i < nmod; i++) {
        memcpy(mods[i].name, mdict[i].name, 17);
        uint32_t mo = bo + ds_rd32(data + mdict[i].data_off);
        if (mo + 64u + 8u <= len) {
            G3dDictEnt *ndict = NULL;
            uint32_t nnod = 0;
            if (g3d_read_dict(data, len, mo + 64u, &ndict, &nnod) == SRDC_OK && nnod > 0) {
                mods[i].nodes = (char (*)[17])calloc(nnod, 17);
                if (mods[i].nodes) {
                    for (uint32_t j = 0; j < nnod; j++) memcpy(mods[i].nodes[j], ndict[j].name, 17);
                    mods[i].num_nodes = nnod;
                }
            }
            free(ndict);
        }
    }
    free(mdict);
    *out_models = mods;
    *out_count = nmod;
    return SRDC_OK;
}

void ds_g3d_bmd_meta_free(DsG3dModelMeta *models, uint32_t count) {
    if (!models) return;
    for (uint32_t i = 0; i < count; i++) free(models[i].nodes);
    free(models);
}

int ds_g3d_anim_frame_counts(const uint8_t *data, uint32_t len, uint16_t **out_frames, uint32_t *out_count) {
    *out_frames = NULL;
    *out_count = 0;
    if (!data || len < 16) return SRDC_ERR_FORMAT;
    const char *blk = NULL;
    if (memcmp(data, "BTA0", 4) == 0) blk = "SRT0";
    else if (memcmp(data, "BMA0", 4) == 0) blk = "MAT0";
    else if (memcmp(data, "BTP0", 4) == 0) blk = "PAT0";
    else if (memcmp(data, "BCA0", 4) == 0) blk = "JNT0";
    else if (memcmp(data, "BVA0", 4) == 0) blk = "VIS0";
    else return SRDC_ERR_FORMAT;

    uint32_t bo = 0;
    int rc = g3d_find_block(data, len, blk, &bo);
    if (rc != SRDC_OK) return rc;

    G3dDictEnt *adict = NULL;
    uint32_t nanim = 0;
    rc = g3d_read_dict(data, len, bo + 8u, &adict, &nanim);
    if (rc != SRDC_OK) return rc;

    uint16_t *frames = (uint16_t *)calloc(nanim ? nanim : 1u, sizeof(uint16_t));
    if (!frames) { free(adict); return SRDC_ERR_NOMEM; }
    for (uint32_t i = 0; i < nanim; i++) {
        uint32_t ao = bo + ds_rd32(data + adict[i].data_off);
        if (ao + 6u <= len) frames[i] = ds_rd16(data + ao + 4u);
    }
    free(adict);
    *out_frames = frames;
    *out_count = nanim;
    return SRDC_OK;
}

/* ----------------------------------------------------------------------------
 * Canonical ROM Sprite Map & Model Map (zero-JSON equivalents of manifest.json)
 * ---------------------------------------------------------------------------- */
static int str_ends_with(const char *s, const char *suf) {
    size_t ls = strlen(s), lf = strlen(suf);
    return (ls >= lf && strcmp(s + ls - lf, suf) == 0);
}

static int cmp_cstr_ptr(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static char *dup_str(const char *s) {
    size_t n = strlen(s) + 1;
    char *r = (char *)malloc(n);
    if (r) memcpy(r, s, n);
    return r;
}

static void build_slash_dunder(const char *a, const char *b, char *out, size_t cap) {
    size_t p = 0;
    for (const char *s = a; *s && p + 2 < cap; s++) {
        if (*s == '/') { out[p++] = '_'; out[p++] = '_'; }
        else out[p++] = *s;
    }
    if (b && p + 2 < cap) {
        out[p++] = '_'; out[p++] = '_';
        for (const char *s = b; *s && p + 2 < cap; s++) {
            if (*s == '/') { out[p++] = '_'; out[p++] = '_'; }
            else out[p++] = *s;
        }
    }
    out[p] = '\0';
}

int ds_sprite_map_build(const SrdcNdsRom *rom, DsSpriteMap *out) {
    memset(out, 0, sizeof(*out));
    uint32_t nfiles = srdc_nds_file_count(rom);
    const char **bacs  = (const char **)malloc((nfiles ? nfiles : 1u) * sizeof(char *));
    const char **narcs = (const char **)malloc((nfiles ? nfiles : 1u) * sizeof(char *));
    if (!bacs || !narcs) { free(bacs); free(narcs); return SRDC_ERR_NOMEM; }

    uint32_t nbacs = 0, nnarcs = 0;
    for (uint32_t i = 0; i < nfiles; i++) {
        SrdcNdsFileEntry e;
        if (srdc_nds_get_file_entry(rom, i, &e) == SRDC_OK) {
            if (str_ends_with(e.path, ".bac"))       bacs[nbacs++] = e.path;
            else if (str_ends_with(e.path, ".narc")) narcs[nnarcs++] = e.path;
        }
    }
    qsort(bacs, nbacs, sizeof(char *), cmp_cstr_ptr);
    qsort(narcs, nnarcs, sizeof(char *), cmp_cstr_ptr);

    typedef struct { uint8_t sha1[20]; char *canon; } ShaEnt;
    ShaEnt *shas = NULL;
    uint32_t nshas = 0, cap_shas = 0, cap_ents = 0;
    int rc = SRDC_OK;

    /* Helper macro to add a sprite entry */
    #define ADD_SPR(SRC_STR, IDENT_STR, PTR, LEN) do { \
        uint8_t dig[20]; \
        SrdcSha1 sh; srdc_sha1_init(&sh); srdc_sha1_update(&sh, (PTR), (LEN)); srdc_sha1_final(&sh, dig); \
        const char *can = NULL; \
        for (uint32_t _k = 0; _k < nshas; _k++) { \
            if (memcmp(shas[_k].sha1, dig, 20) == 0) { can = shas[_k].canon; break; } \
        } \
        if (!can) { \
            if (nshas == cap_shas) { \
                uint32_t _nc = cap_shas ? cap_shas * 2u : 128u; \
                ShaEnt *_ns = (ShaEnt *)realloc(shas, _nc * sizeof(ShaEnt)); \
                if (!_ns) { rc = SRDC_ERR_NOMEM; break; } \
                shas = _ns; cap_shas = _nc; \
            } \
            memcpy(shas[nshas].sha1, dig, 20); \
            shas[nshas].canon = dup_str(IDENT_STR); \
            can = shas[nshas].canon; \
            nshas++; \
        } \
        if (out->count == cap_ents) { \
            uint32_t _nc = cap_ents ? cap_ents * 2u : 256u; \
            DsSpriteMapEnt *_ne = (DsSpriteMapEnt *)realloc(out->entries, _nc * sizeof(DsSpriteMapEnt)); \
            if (!_ne) { rc = SRDC_ERR_NOMEM; break; } \
            out->entries = _ne; cap_ents = _nc; \
        } \
        out->entries[out->count].source = dup_str(SRC_STR); \
        out->entries[out->count].ident  = dup_str(IDENT_STR); \
        out->entries[out->count].canon  = dup_str(can); \
        out->count++; \
    } while (0)

    for (uint32_t i = 0; i < nbacs && rc == SRDC_OK; i++) {
        uint8_t *raw = NULL; uint32_t raw_len = 0;
        if (srdc_nds_read_file(rom, bacs[i], &raw, &raw_len) != SRDC_OK) continue;
        char base[256], ident[256];
        size_t lp = strlen(bacs[i]);
        memcpy(base, bacs[i], lp - 4); base[lp - 4] = '\0';
        build_slash_dunder(base, NULL, ident, sizeof(ident));
        ADD_SPR(bacs[i], ident, raw, raw_len);
        free(raw);
    }

    for (uint32_t i = 0; i < nnarcs && rc == SRDC_OK; i++) {
        DsNarc narc;
        if (ds_narc_open_rom(rom, narcs[i], 1, &narc) != SRDC_OK) continue;
        char nrel[256];
        size_t nl = strlen(narcs[i]);
        memcpy(nrel, narcs[i], nl - 5); nrel[nl - 5] = '\0';
        for (uint32_t j = 0; j < narc.count && rc == SRDC_OK; j++) {
            const char *mname = narc.entries[j].name;
            const uint8_t *mdata = narc.buf + narc.entries[j].offset;
            uint32_t msize = narc.entries[j].size;
            int is_bac = str_ends_with(mname, ".bac");
            uint8_t *dec = NULL; uint32_t dec_len = 0;
            const uint8_t *ptr = mdata; uint32_t plen = msize;
            if (is_bac && !(msize >= 4 && memcmp(mdata, "BAC\n", 4) == 0)) {
                if (ds_maybe_decompress(mdata, msize, &dec, &dec_len) == SRDC_OK) {
                    ptr = dec; plen = dec_len;
                }
            }
            if ((plen >= 4 && memcmp(ptr, "BAC\n", 4) == 0) || is_bac) {
                char src[512], mbase[256], ident[256];
                snprintf(src, sizeof(src), "%s:%s", narcs[i], mname);
                size_t ml = strlen(mname);
                if (ml >= 4 && ml - 4 < sizeof(mbase)) {
                    memcpy(mbase, mname, ml - 4); mbase[ml - 4] = '\0';
                } else {
                    snprintf(mbase, sizeof(mbase), "%s", mname);
                }
                build_slash_dunder(nrel, mbase, ident, sizeof(ident));
                ADD_SPR(src, ident, ptr, plen);
            }
            free(dec);
        }
        ds_narc_free(&narc);
    }
    #undef ADD_SPR

    for (uint32_t i = 0; i < nshas; i++) free(shas[i].canon);
    free(shas);
    free(bacs);
    free(narcs);
    if (rc != SRDC_OK) ds_sprite_map_free(out);
    return rc;
}

const char *ds_sprite_map_find(const DsSpriteMap *m, const char *source) {
    if (!m || !source) return NULL;
    for (uint32_t i = 0; i < m->count; i++) {
        if (strcmp(m->entries[i].source, source) == 0)
            return m->entries[i].canon;
    }
    return NULL;
}

void ds_sprite_map_free(DsSpriteMap *m) {
    if (!m) return;
    for (uint32_t i = 0; i < m->count; i++) {
        free(m->entries[i].source);
        free(m->entries[i].ident);
        free(m->entries[i].canon);
    }
    free(m->entries);
    memset(m, 0, sizeof(*m));
}

static int is_g3d_magic(const uint8_t *d, uint32_t len) {
    if (len < 4) return 0;
    return memcmp(d, "BMD0", 4) == 0 || memcmp(d, "BTX0", 4) == 0 ||
           memcmp(d, "BCA0", 4) == 0 || memcmp(d, "BVA0", 4) == 0 ||
           memcmp(d, "BTP0", 4) == 0 || memcmp(d, "BTA0", 4) == 0 ||
           memcmp(d, "BMA0", 4) == 0;
}

int ds_model_map_build(const SrdcNdsRom *rom, DsModelMap *out) {
    memset(out, 0, sizeof(*out));
    uint32_t nfiles = srdc_nds_file_count(rom);
    const char **paths = (const char **)malloc((nfiles ? nfiles : 1u) * sizeof(char *));
    if (!paths) return SRDC_ERR_NOMEM;
    for (uint32_t i = 0; i < nfiles; i++) {
        SrdcNdsFileEntry e;
        srdc_nds_get_file_entry(rom, i, &e);
        paths[i] = e.path;
    }
    qsort(paths, nfiles, sizeof(char *), cmp_cstr_ptr);

    typedef struct { uint8_t sha1[20]; uint32_t ent_idx; } ModSha;
    ModSha *shas = NULL;
    uint32_t nshas = 0, cap_shas = 0, cap_ents = 0;
    int rc = SRDC_OK;

    #define ADD_MOD(SRC_STR, STEM_STR, PTR, LEN) do { \
        uint8_t dig[20]; \
        SrdcSha1 sh; srdc_sha1_init(&sh); srdc_sha1_update(&sh, (PTR), (LEN)); srdc_sha1_final(&sh, dig); \
        int32_t dup = -1; \
        for (uint32_t _k = 0; _k < nshas; _k++) { \
            if (memcmp(shas[_k].sha1, dig, 20) == 0) { dup = (int32_t)shas[_k].ent_idx; break; } \
        } \
        if (out->count == cap_ents) { \
            uint32_t _nc = cap_ents ? cap_ents * 2u : 256u; \
            DsModelMapEnt *_ne = (DsModelMapEnt *)realloc(out->entries, _nc * sizeof(DsModelMapEnt)); \
            if (!_ne) { rc = SRDC_ERR_NOMEM; break; } \
            out->entries = _ne; cap_ents = _nc; \
        } \
        DsModelMapEnt *_e = &out->entries[out->count]; \
        memset(_e, 0, sizeof(*_e)); \
        _e->source = dup_str(SRC_STR); \
        if (dup >= 0) { \
            DsModelMapEnt *_c = &out->entries[dup]; \
            _e->noutputs = _c->noutputs; \
            if (_c->noutputs > 0) { \
                _e->outputs = (char **)malloc(_c->noutputs * sizeof(char *)); \
                for (uint32_t _o = 0; _o < _c->noutputs; _o++) _e->outputs[_o] = dup_str(_c->outputs[_o]); \
            } \
        } else { \
            if (nshas == cap_shas) { \
                uint32_t _nc = cap_shas ? cap_shas * 2u : 128u; \
                ModSha *_ns = (ModSha *)realloc(shas, _nc * sizeof(ModSha)); \
                if (!_ns) { rc = SRDC_ERR_NOMEM; break; } \
                shas = _ns; cap_shas = _nc; \
            } \
            memcpy(shas[nshas].sha1, dig, 20); \
            shas[nshas].ent_idx = out->count; \
            nshas++; \
            char _base[256]; \
            snprintf(_base, sizeof(_base), "%s", (STEM_STR)); \
            char *_dot = strrchr(_base, '.'); \
            if (_dot) *_dot = '\0'; \
            if (memcmp((PTR), "BMD0", 4) == 0 || memcmp((PTR), "BTX0", 4) == 0) { \
                DsG3dModelMeta *_mm = NULL; uint32_t _nm = 0; \
                if (ds_g3d_bmd_meta((PTR), (LEN), &_mm, &_nm) == SRDC_OK && _nm > 0) { \
                    _e->outputs = (char **)malloc(_nm * sizeof(char *)); \
                    _e->noutputs = _nm; \
                    for (uint32_t _m = 0; _m < _nm; _m++) { \
                        char _fn[320]; \
                        snprintf(_fn, sizeof(_fn), "%s__%s.dcm", _base, _mm[_m].name); \
                        _e->outputs[_m] = dup_str(_fn); \
                    } \
                    ds_g3d_bmd_meta_free(_mm, _nm); \
                } \
            } else { \
                const char *_ext = NULL; \
                if (memcmp((PTR), "BCA0", 4) == 0) _ext = ".dca"; \
                else if (memcmp((PTR), "BVA0", 4) == 0) _ext = ".dcv"; \
                else if (memcmp((PTR), "BTP0", 4) == 0) _ext = ".dcp"; \
                else if (memcmp((PTR), "BTA0", 4) == 0) _ext = ".dct"; \
                else if (memcmp((PTR), "BMA0", 4) == 0) _ext = ".dcc"; \
                if (_ext) { \
                    char _fn[320]; \
                    snprintf(_fn, sizeof(_fn), "%s%s", _base, _ext); \
                    _e->outputs = (char **)malloc(sizeof(char *)); \
                    _e->outputs[0] = dup_str(_fn); \
                    _e->noutputs = 1; \
                } \
            } \
        } \
        out->count++; \
    } while (0)

    for (uint32_t i = 0; i < nfiles && rc == SRDC_OK; i++) {
        const char *rel = paths[i];
        if (str_ends_with(rel, ".narc")) {
            DsNarc narc;
            if (ds_narc_open_rom(rom, rel, 1, &narc) != SRDC_OK) continue;
            char nrel[256];
            size_t nl = strlen(rel);
            memcpy(nrel, rel, nl - 5); nrel[nl - 5] = '\0';
            for (uint32_t j = 0; j < narc.count && rc == SRDC_OK; j++) {
                uint8_t *dec = NULL; uint32_t dlen = 0;
                if (ds_maybe_decompress(narc.buf + narc.entries[j].offset, narc.entries[j].size,
                                        &dec, &dlen) == SRDC_OK) {
                    if (is_g3d_magic(dec, dlen)) {
                        char src[512], stem[256];
                        snprintf(src, sizeof(src), "%s:%s", rel, narc.entries[j].name);
                        build_slash_dunder(nrel, narc.entries[j].name, stem, sizeof(stem));
                        ADD_MOD(src, stem, dec, dlen);
                    }
                    free(dec);
                }
            }
            ds_narc_free(&narc);
        } else {
            uint8_t *raw = NULL; uint32_t rlen = 0;
            if (srdc_nds_read_file(rom, rel, &raw, &rlen) != SRDC_OK) continue;
            uint8_t *dec = NULL; uint32_t dlen = 0;
            if (ds_maybe_decompress(raw, rlen, &dec, &dlen) == SRDC_OK) {
                if (is_g3d_magic(dec, dlen)) {
                    char stem[256];
                    build_slash_dunder(rel, NULL, stem, sizeof(stem));
                    ADD_MOD(rel, stem, dec, dlen);
                }
                free(dec);
            }
            free(raw);
        }
    }
    #undef ADD_MOD

    free(shas);
    free(paths);
    if (rc != SRDC_OK) ds_model_map_free(out);
    return rc;
}

const DsModelMapEnt *ds_model_map_find(const DsModelMap *m, const char *source) {
    if (!m || !source) return NULL;
    for (uint32_t i = 0; i < m->count; i++) {
        if (strcmp(m->entries[i].source, source) == 0)
            return &m->entries[i];
    }
    return NULL;
}

const char *ds_model_map_first_ext(const DsModelMap *m, const char *source, const char *ext) {
    const DsModelMapEnt *e = ds_model_map_find(m, source);
    if (!e) return NULL;
    for (uint32_t i = 0; i < e->noutputs; i++) {
        if (!ext || str_ends_with(e->outputs[i], ext))
            return e->outputs[i];
    }
    return NULL;
}

void ds_model_map_free(DsModelMap *m) {
    if (!m) return;
    for (uint32_t i = 0; i < m->count; i++) {
        free(m->entries[i].source);
        for (uint32_t j = 0; j < m->entries[i].noutputs; j++) free(m->entries[i].outputs[j]);
        free(m->entries[i].outputs);
    }
    free(m->entries);
    memset(m, 0, sizeof(*m));
}
