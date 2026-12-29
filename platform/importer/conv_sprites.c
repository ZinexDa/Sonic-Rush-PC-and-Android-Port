/* Pure-C Sonic Rush BAC sprite & PAL4 atlas converter.
 * Exact port of tools/dreamcast/sprites/{bac_format.py, bac2dc.py, atlas_pal4.py}. */
#include "ds_prim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TEX   1024u
#define GUTTER    1u
#define MAX_RATIO 8u
#define PAGE_COST 1024u

#define PAL_DIRECT 0xFFu
#define PAL_REMAP  0xFEu

static const uint8_t kObjSize[12][2] = {
    {8, 8}, {16, 16}, {32, 32}, {64, 64},
    {16, 8}, {32, 8}, {32, 16}, {64, 32},
    {8, 16}, {8, 32}, {16, 32}, {32, 64}
};
static const uint8_t kObjTiles[12] = {
    1, 4, 16, 64, 2, 4, 8, 32, 2, 4, 8, 32
};
static const uint8_t kFmtUnitShift[10] = {
    5, 6, 7, 4, 5, 6, 7, 6, 6, 4
};

static const char *const kSinglePageSubstr[] = {
    "ac_spst", "ac_ex_", "ac_itm_ring"
};

/* ============================================================================
 * 1. BAC parser (bac_format.py)
 * ============================================================================ */
typedef struct {
    uint16_t attr0, attr1, attr2, attr3;
} BacPiece;

typedef struct {
    uint16_t  count;
    uint16_t  flags;
    int16_t   left, top, right, bottom;
    int16_t   cx, cy;
    BacPiece *pieces;
} BacAssembly;

static int bac_read_assembly(const DsBac *b, int32_t asm_ofs, BacAssembly *out) {
    memset(out, 0, sizeof(*out));
    if (asm_ofs < 0) return SRDC_ERR_FORMAT;
    uint32_t off = b->ofs_frames + (uint32_t)asm_ofs;
    if (off + 16 > b->size) return SRDC_ERR_FORMAT;
    out->count  = ds_rd16(b->data + off + 0);
    out->flags  = ds_rd16(b->data + off + 2);
    out->left   = ds_rds16(b->data + off + 4);
    out->top    = ds_rds16(b->data + off + 6);
    out->right  = ds_rds16(b->data + off + 8);
    out->bottom = ds_rds16(b->data + off + 10);
    out->cx     = ds_rds16(b->data + off + 12);
    out->cy     = ds_rds16(b->data + off + 14);
    if (off + 16u + 8u * (uint32_t)out->count > b->size) return SRDC_ERR_FORMAT;
    if (out->count > 0) {
        out->pieces = (BacPiece *)malloc((size_t)out->count * sizeof(BacPiece));
        if (!out->pieces) return SRDC_ERR_NOMEM;
        for (uint32_t i = 0; i < out->count; i++) {
            const uint8_t *p = b->data + off + 16u + 8u * i;
            out->pieces[i].attr0 = ds_rd16(p + 0);
            out->pieces[i].attr1 = ds_rd16(p + 2);
            out->pieces[i].attr2 = ds_rd16(p + 4);
            out->pieces[i].attr3 = ds_rd16(p + 6);
        }
    }
    return SRDC_OK;
}

static void bac_free_assembly(BacAssembly *a) {
    free(a->pieces);
    a->pieces = NULL;
}

static void bac_frame_free(DsBacFrame *f) {
    free(f->tile_parts);
    free(f->palettes);
    free(f->hitboxes);
    memset(f, 0, sizeof(*f));
    f->assembly_ofs = -1;
}

void ds_bac_free(DsBac *b) {
    if (!b) return;
    if (b->anims) {
        for (uint32_t i = 0; i < b->num_anims; i++) {
            for (uint32_t j = 0; j < b->anims[i].num_frames; j++)
                bac_frame_free(&b->anims[i].frames[j]);
            free(b->anims[i].frames);
        }
        free(b->anims);
    }
    memset(b, 0, sizeof(*b));
}

typedef struct {
    uint32_t cmd_pos;
    uint32_t frame_idx;
} PosMapEntry;

static int bac_walk_anim(DsBac *b, DsBacAnim *anim) {
    const uint8_t *d = b->data;
    uint32_t base = b->ofs_cmds;
    uint32_t end = base + b->sz_cmds;
    if (end > b->size) end = b->size;
    uint32_t pos = anim->pos;

    DsBacFrame cur;
    memset(&cur, 0, sizeof(cur));
    cur.assembly_ofs = -1;
    cur.cmd_pos = pos;
    int has_cmd_pos = 1;

    uint32_t tp_cap = 0, pal_cap = 0, hb_cap = 0;
    uint32_t fr_cap = 0;

    PosMapEntry *pmap = NULL;
    uint32_t pmap_len = 0, pmap_cap = 0;

    int32_t state_assembly = -1;
    uint32_t steps = 0;
    int rc = SRDC_OK;

    for (;;) {
        steps++;
        if (steps > 100000u) { rc = SRDC_ERR_FORMAT; break; }
        uint32_t p = base + pos;
        if (p + 4 > end) { rc = SRDC_ERR_FORMAT; break; }
        uint16_t typ = ds_rd16(d + p);
        uint16_t ln  = ds_rd16(d + p + 2);
        if (ln < 4 || p + ln > end) { rc = SRDC_ERR_FORMAT; break; }
        if (!has_cmd_pos) { cur.cmd_pos = pos; has_cmd_pos = 1; }

        if (typ == 0) { /* CMD_END_FRAME */
            if (ln < 10) { rc = SRDC_ERR_FORMAT; break; }
            cur.frame_count = ds_rd16(d + p + 4);
            cur.frame_no    = ds_rd16(d + p + 6);
            cur.duration    = ds_rd16(d + p + 8);
            if (cur.assembly_ofs < 0) cur.assembly_ofs = state_assembly;

            if (pmap_len == pmap_cap) {
                uint32_t nc = pmap_cap ? pmap_cap * 2 : 16;
                PosMapEntry *np = (PosMapEntry *)realloc(pmap, (size_t)nc * sizeof(PosMapEntry));
                if (!np) { rc = SRDC_ERR_NOMEM; break; }
                pmap = np; pmap_cap = nc;
            }
            pmap[pmap_len].cmd_pos = cur.cmd_pos;
            pmap[pmap_len].frame_idx = anim->num_frames;
            pmap_len++;

            if (anim->num_frames == fr_cap) {
                uint32_t nc = fr_cap ? fr_cap * 2 : 16;
                DsBacFrame *nf = (DsBacFrame *)realloc(anim->frames, (size_t)nc * sizeof(DsBacFrame));
                if (!nf) { rc = SRDC_ERR_NOMEM; break; }
                anim->frames = nf; fr_cap = nc;
            }
            anim->frames[anim->num_frames++] = cur;
            memset(&cur, 0, sizeof(cur));
            cur.assembly_ofs = -1;
            tp_cap = pal_cap = hb_cap = 0;
            has_cmd_pos = 0;
        } else if (typ == 1) { /* CMD_FRAME_ASSEMBLY */
            if (ln < 8) { rc = SRDC_ERR_FORMAT; break; }
            state_assembly = (int32_t)ds_rd32(d + p + 4);
            cur.assembly_ofs = state_assembly;
        } else if (typ == 2) { /* CMD_SPRITE_PARTS */
            for (uint32_t k = 4; k + 6 <= ln; k += 8) {
                if (cur.num_tile_parts == tp_cap) {
                    uint32_t nc = tp_cap ? tp_cap * 2 : 8;
                    DsBacTilePart *nt = (DsBacTilePart *)realloc(cur.tile_parts, (size_t)nc * sizeof(DsBacTilePart));
                    if (!nt) { rc = SRDC_ERR_NOMEM; break; }
                    cur.tile_parts = nt; tp_cap = nc;
                }
                cur.tile_parts[cur.num_tile_parts].offset = ds_rd32(d + p + k);
                cur.tile_parts[cur.num_tile_parts].units  = ds_rd16(d + p + k + 4);
                cur.num_tile_parts++;
            }
            if (rc != SRDC_OK) break;
        } else if (typ == 3) { /* CMD_PALETTE */
            if (ln < 12) { rc = SRDC_ERR_FORMAT; break; }
            if (cur.num_palettes == pal_cap) {
                uint32_t nc = pal_cap ? pal_cap * 2 : 4;
                DsBacPalCmd *np = (DsBacPalCmd *)realloc(cur.palettes, (size_t)nc * sizeof(DsBacPalCmd));
                if (!np) { rc = SRDC_ERR_NOMEM; break; }
                cur.palettes = np; pal_cap = nc;
            }
            cur.palettes[cur.num_palettes].offset     = ds_rd32(d + p + 4);
            cur.palettes[cur.num_palettes].count_hint = ds_rd16(d + p + 8);
            cur.palettes[cur.num_palettes].slot       = ds_rd16(d + p + 10);
            cur.num_palettes++;
        } else if (typ == 4) { /* CMD_END_ANIMATION */
            if (ln < 8) { rc = SRDC_ERR_FORMAT; break; }
            uint32_t loop_pos = ds_rd32(d + p + 4);
            int found = 0;
            /* Search last-written or matching entry (Python dict overwrites same key) */
            for (uint32_t i = pmap_len; i > 0; i--) {
                if (pmap[i - 1].cmd_pos == loop_pos) {
                    anim->loop_frame = (int32_t)pmap[i - 1].frame_idx;
                    found = 1;
                    break;
                }
            }
            if (!found) {
                for (uint32_t i = 0; i < b->num_anims; i++) {
                    if (b->anims[i].pos == loop_pos) {
                        anim->loop_anim = (int32_t)b->anims[i].index;
                        break;
                    }
                }
            }
            break;
        } else if (typ == 9) { /* CMD_CHANGE_ANIMATION */
            if (ln < 6) { rc = SRDC_ERR_FORMAT; break; }
            anim->next_anim = (int32_t)ds_rd16(d + p + 4);
            break;
        } else if (typ == 6 || typ == 7 || typ == 8) {
            if (typ == 7 && ln == 16) {
                if (cur.num_hitboxes == hb_cap) {
                    uint32_t nc = hb_cap ? hb_cap * 2 : 4;
                    DsBacHitbox *nh = (DsBacHitbox *)realloc(cur.hitboxes, (size_t)nc * sizeof(DsBacHitbox));
                    if (!nh) { rc = SRDC_ERR_NOMEM; break; }
                    cur.hitboxes = nh; hb_cap = nc;
                }
                DsBacHitbox *hb = &cur.hitboxes[cur.num_hitboxes++];
                hb->slot    = ds_rd16(d + p + 4);
                hb->flags   = ds_rd16(d + p + 6);
                hb->rect[0] = ds_rds16(d + p + 8);
                hb->rect[1] = ds_rds16(d + p + 10);
                hb->rect[2] = ds_rds16(d + p + 12);
                hb->rect[3] = ds_rds16(d + p + 14);
            }
        } else if (typ == 5 || typ == 10 || typ == 11) {
            /* no-op */
        } else {
            rc = SRDC_ERR_FORMAT;
            break;
        }
        pos += ln;
    }

    bac_frame_free(&cur);
    free(pmap);
    return rc;
}

int ds_bac_parse(const uint8_t *data, uint32_t size, DsBac *out) {
    memset(out, 0, sizeof(*out));
    if (!data || size < 24 || memcmp(data, "BAC\n", 4) != 0)
        return SRDC_ERR_FORMAT;
    out->data       = data;
    out->size       = size;
    out->ofs_anims  = ds_rd32(data + 4);
    out->ofs_cmds   = ds_rd32(data + 8);
    out->ofs_frames = ds_rd32(data + 12);
    out->ofs_pal    = ds_rd32(data + 16);
    out->ofs_tiles  = ds_rd32(data + 20);
    if (out->ofs_anims + 4 > size || out->ofs_cmds + 4 > size ||
        out->ofs_frames + 4 > size || out->ofs_pal + 4 > size ||
        out->ofs_tiles + 4 > size) {
        return SRDC_ERR_FORMAT;
    }
    out->sz_anims  = ds_rd32(data + out->ofs_anims);
    out->sz_cmds   = ds_rd32(data + out->ofs_cmds);
    out->sz_frames = ds_rd32(data + out->ofs_frames);
    out->sz_pal    = ds_rd32(data + out->ofs_pal);
    out->sz_tiles  = ds_rd32(data + out->ofs_tiles);
    if (out->sz_anims < 4 || out->ofs_anims + out->sz_anims > size)
        return SRDC_ERR_FORMAT;

    out->num_anims = (out->sz_anims - 4u) / 8u;
    if (out->num_anims > 0) {
        out->anims = (DsBacAnim *)calloc(out->num_anims, sizeof(DsBacAnim));
        if (!out->anims) return SRDC_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < out->num_anims; i++) {
        const uint8_t *p = data + out->ofs_anims + 4u + 8u * i;
        out->anims[i].index      = i;
        out->anims[i].pos        = ds_rd32(p);
        out->anims[i].fmt        = ds_rd16(p + 4);
        out->anims[i].pad        = ds_rd16(p + 6);
        out->anims[i].loop_frame = -1;
        out->anims[i].loop_anim  = -1;
        out->anims[i].next_anim  = -1;
    }
    for (uint32_t i = 0; i < out->num_anims; i++) {
        int rc = bac_walk_anim(out, &out->anims[i]);
        if (rc != SRDC_OK) {
            ds_bac_free(out);
            return rc;
        }
    }
    return SRDC_OK;
}

/* ============================================================================
 * 2. BAC frame renderer (bac_format.py RenderState + render)
 * ============================================================================ */
typedef struct {
    const DsBac     *bac;
    const DsBacAnim *anim;
    int              shift;
    uint8_t         *vram;
    uint32_t         vram_len;
    uint32_t         vram_cap;
    uint16_t         pal[512];
    uint8_t          pal_set[512];
    int              has_tiles;
    int              has_palette;
} BacRenderState;

static void rs_init(BacRenderState *st, const DsBac *bac, const DsBacAnim *anim, int mapping_shift) {
    memset(st, 0, sizeof(*st));
    st->bac   = bac;
    st->anim  = anim;
    st->shift = (anim->fmt >= 2) ? 0 : mapping_shift;
}

static void rs_free(BacRenderState *st) {
    free(st->vram);
    st->vram = NULL;
    st->vram_len = st->vram_cap = 0;
}

static int rs_ensure_vram(BacRenderState *st, uint32_t need) {
    if (need <= st->vram_len) return SRDC_OK;
    if (need > st->vram_cap) {
        uint32_t nc = st->vram_cap ? st->vram_cap : 1024;
        while (nc < need) nc *= 2;
        uint8_t *nb = (uint8_t *)realloc(st->vram, nc);
        if (!nb) return SRDC_ERR_NOMEM;
        st->vram = nb;
        st->vram_cap = nc;
    }
    memset(st->vram + st->vram_len, 0, need - st->vram_len);
    st->vram_len = need;
    return SRDC_OK;
}

static int rs_apply(BacRenderState *st, const DsBacFrame *f) {
    uint32_t unit_shift = (st->anim->fmt < 10) ? kFmtUnitShift[st->anim->fmt] : 5u;
    if (f->num_tile_parts > 0) {
        uint32_t dst = 0;
        for (uint32_t i = 0; i < f->num_tile_parts; i++) {
            uint32_t off = st->bac->ofs_tiles + f->tile_parts[i].offset;
            if (off >= st->bac->size) return SRDC_ERR_FORMAT;
            uint8_t *raw = NULL;
            uint32_t raw_len = 0;
            int rc = ds_decompress(st->bac->data + off, st->bac->size - off, &raw, &raw_len);
            if (rc != SRDC_OK) return rc;
            rc = rs_ensure_vram(st, dst + raw_len);
            if (rc != SRDC_OK) { free(raw); return rc; }
            if (raw_len > 0) memcpy(st->vram + dst, raw, raw_len);
            free(raw);
            uint32_t units = f->tile_parts[i].units;
            dst += ((units + (1u << st->shift) - 1u) >> st->shift) << (st->shift + unit_shift);
        }
        int rc = rs_ensure_vram(st, dst);
        if (rc != SRDC_OK) return rc;
        st->has_tiles = 1;
    }
    for (uint32_t i = 0; i < f->num_palettes; i++) {
        uint32_t off = st->bac->ofs_pal + f->palettes[i].offset;
        if (off >= st->bac->size) return SRDC_ERR_FORMAT;
        uint8_t *raw = NULL;
        uint32_t raw_len = 0;
        int rc = ds_decompress(st->bac->data + off, st->bac->size - off, &raw, &raw_len);
        if (rc != SRDC_OK) return rc;
        uint32_t ncols = raw_len / 2u;
        uint32_t base = (uint32_t)f->palettes[i].slot * 16u;
        for (uint32_t c = 0; c < ncols; c++) {
            if (base + c < 512u) {
                st->pal[base + c] = ds_rd16(raw + c * 2u);
                st->pal_set[base + c] = 1;
            }
        }
        free(raw);
        st->has_palette = 1;
    }
    return SRDC_OK;
}

static inline void rs_color_rgba(const BacRenderState *st, uint32_t idx, uint8_t rgba[4]) {
    if (idx < 512u && st->pal_set[idx]) {
        ds_bgr555_to_rgba(st->pal[idx], rgba, 0);
    } else {
        uint8_t g = (idx < 16u) ? (uint8_t)((idx * 17u) & 0xFFu) : (uint8_t)(idx & 0xFFu);
        rgba[0] = g; rgba[1] = g; rgba[2] = g; rgba[3] = 255u;
    }
}

static inline uint8_t pixel_4bpp(const uint8_t *vram, uint32_t vram_len, uint32_t off) {
    uint32_t bi = off >> 1;
    uint8_t b = (bi < vram_len) ? vram[bi] : 0u;
    return (off & 1u) ? (uint8_t)(b >> 4) : (uint8_t)(b & 0x0Fu);
}

typedef struct {
    uint32_t w, h;
    int32_t  ox, oy;
    uint8_t *rgba;    /* w * h * 4 */
    uint8_t *idx;     /* w * h */
    uint8_t  pal[256][4];
} RenderedFrame;

static void rendered_free(RenderedFrame *rf) {
    free(rf->rgba);
    free(rf->idx);
    memset(rf, 0, sizeof(*rf));
}

static int bac_render_frame(const DsBac *bac, const DsBacAnim *anim, const BacRenderState *st,
                            const DsBacFrame *frame, int *out_empty, RenderedFrame *out) {
    memset(out, 0, sizeof(*out));
    *out_empty = 1;
    if (frame->assembly_ofs < 0) return SRDC_OK;
    BacAssembly as;
    int rc = bac_read_assembly(bac, frame->assembly_ofs, &as);
    if (rc != SRDC_OK) return rc;
    if (as.count == 0) { bac_free_assembly(&as); return SRDC_OK; }

    uint16_t fmt = anim->fmt;
    int linear = (fmt >= 3);
    if (fmt == 2 || fmt == 6 || fmt == 7 || fmt == 8 || fmt == 9) {
        bac_free_assembly(&as);
        return SRDC_ERR_FORMAT;
    }

    int32_t *rx = (int32_t *)malloc((size_t)as.count * sizeof(int32_t));
    int32_t *ry = (int32_t *)malloc((size_t)as.count * sizeof(int32_t));
    int32_t *rdw = (int32_t *)malloc((size_t)as.count * sizeof(int32_t));
    int32_t *rdh = (int32_t *)malloc((size_t)as.count * sizeof(int32_t));
    uint32_t *starts = (uint32_t *)malloc((size_t)as.count * sizeof(uint32_t));
    uint8_t *bpp8s = (uint8_t *)malloc((size_t)as.count);
    if (!rx || !ry || !rdw || !rdh || !starts || !bpp8s) {
        free(rx); free(ry); free(rdw); free(rdh); free(starts); free(bpp8s);
        bac_free_assembly(&as);
        return SRDC_ERR_NOMEM;
    }

    int32_t minx = as.left, miny = as.top, maxx = as.right, maxy = as.bottom;
    for (uint32_t i = 0; i < as.count; i++) {
        const BacPiece *pc = &as.pieces[i];
        uint32_t obj_mode = (pc->attr0 >> 10) & 3u;
        if (obj_mode == 3u) {
            free(rx); free(ry); free(rdw); free(rdh); free(starts); free(bpp8s);
            bac_free_assembly(&as);
            return SRDC_ERR_FORMAT;
        }
        uint32_t sidx = ((pc->attr0 >> 14) << 2) | (pc->attr1 >> 14);
        if (sidx >= 12u) {
            free(rx); free(ry); free(rdw); free(rdh); free(starts); free(bpp8s);
            bac_free_assembly(&as);
            return SRDC_ERR_FORMAT;
        }
        int32_t w = kObjSize[sidx][0], h = kObjSize[sidx][1];
        int affine = (pc->attr0 & 0x100u) != 0;
        int dsize  = affine && ((pc->attr0 & 0x200u) != 0);
        int32_t dw = dsize ? w * 2 : w;
        int32_t dh = dsize ? h * 2 : h;
        int32_t x0 = (int32_t)(pc->attr1 & 0x1FFu) - (int32_t)as.cx;
        int32_t y0 = (int32_t)(pc->attr0 & 0xFFu)  - (int32_t)as.cy;
        if ((x0 + dw > as.right || x0 < as.left) && as.left <= x0 - 512 && x0 - 512 + dw <= as.right)
            x0 -= 512;
        if ((y0 + dh > as.bottom || y0 < as.top) && as.top <= y0 - 256 && y0 - 256 + dh <= as.bottom)
            y0 -= 256;
        rx[i] = x0; ry[i] = y0; rdw[i] = dw; rdh[i] = dh;
        if (x0 < minx) minx = x0;
        if (y0 < miny) miny = y0;
        if (x0 + dw > maxx) maxx = x0 + dw;
        if (y0 + dh > maxy) maxy = y0 + dh;
    }

    int32_t W = maxx - minx, H = maxy - miny;
    if (W <= 0 || H <= 0) {
        free(rx); free(ry); free(rdw); free(rdh); free(starts); free(bpp8s);
        bac_free_assembly(&as);
        return SRDC_OK;
    }

    uint8_t *rgba = (uint8_t *)calloc((size_t)W * (size_t)H * 4u, 1);
    uint8_t *idxp = (uint8_t *)calloc((size_t)W * (size_t)H, 1);
    if (!rgba || !idxp) {
        free(rgba); free(idxp);
        free(rx); free(ry); free(rdw); free(rdh); free(starts); free(bpp8s);
        bac_free_assembly(&as);
        return SRDC_ERR_NOMEM;
    }

    uint32_t unit_bytes = 32u << st->shift;
    uint32_t seq_unit = 0;
    int explicit_tiles = (as.flags & 1u) != 0;
    for (uint32_t i = 0; i < as.count; i++) {
        const BacPiece *pc = &as.pieces[i];
        uint32_t sidx = ((pc->attr0 >> 14) << 2) | (pc->attr1 >> 14);
        uint32_t tiles = kObjTiles[sidx];
        uint8_t bpp8 = (uint8_t)((fmt == 1 || fmt == 5) || (!linear && (pc->attr0 & 0x2000u) != 0));
        uint32_t start;
        if (linear) {
            start = seq_unit * 32u;
            seq_unit += tiles << (kFmtUnitShift[fmt] - 5u);
        } else if (explicit_tiles) {
            start = (uint32_t)(pc->attr2 & 0x3FFu) * unit_bytes;
        } else {
            start = seq_unit * unit_bytes;
            seq_unit += ((tiles + (1u << st->shift) - 1u) >> st->shift) << ((fmt == 1) ? 1u : 0u);
        }
        starts[i] = start;
        bpp8s[i] = bpp8;
    }

    for (uint32_t ii = as.count; ii > 0; ii--) {
        uint32_t i = ii - 1u;
        const BacPiece *pc = &as.pieces[i];
        uint32_t sidx = ((pc->attr0 >> 14) << 2) | (pc->attr1 >> 14);
        int32_t w = kObjSize[sidx][0], h = kObjSize[sidx][1];
        int affine = (pc->attr0 & 0x100u) != 0;
        int dsize  = affine && ((pc->attr0 & 0x200u) != 0);
        int hflip  = !affine && ((pc->attr1 & 0x1000u) != 0);
        int vflip  = !affine && ((pc->attr1 & 0x2000u) != 0);
        int32_t offx = dsize ? (w / 2) : 0;
        int32_t offy = dsize ? (h / 2) : 0;
        uint8_t bpp8 = bpp8s[i];
        uint32_t start = starts[i];
        uint32_t palbase = (linear || bpp8) ? 0u : ((uint32_t)(pc->attr2 >> 12) * 16u);

        for (int32_t py = 0; py < h; py++) {
            int32_t sy = vflip ? (h - 1 - py) : py;
            for (int32_t px = 0; px < w; px++) {
                int32_t sx = hflip ? (w - 1 - px) : px;
                uint32_t idx = 0;
                if (linear) {
                    if (fmt == 4) {
                        idx = pixel_4bpp(st->vram, st->vram_len, start * 2u + (uint32_t)(sy * w + sx));
                    } else if (fmt == 3) {
                        uint32_t o = start * 4u + (uint32_t)(sy * w + sx);
                        uint8_t b = ((o >> 2) < st->vram_len) ? st->vram[o >> 2] : 0u;
                        idx = (b >> ((o & 3u) * 2u)) & 3u;
                    } else {
                        uint32_t o = start + (uint32_t)(sy * w + sx);
                        idx = (o < st->vram_len) ? st->vram[o] : 0u;
                    }
                } else {
                    uint32_t t = (uint32_t)((sy >> 3) * (w >> 3) + (sx >> 3));
                    if (bpp8) {
                        uint32_t o = start + t * 64u + (uint32_t)((sy & 7) * 8 + (sx & 7));
                        idx = (o < st->vram_len) ? st->vram[o] : 0u;
                    } else {
                        uint32_t o = (start + t * 32u) * 2u + (uint32_t)((sy & 7) * 8 + (sx & 7));
                        idx = pixel_4bpp(st->vram, st->vram_len, o);
                    }
                }
                if (idx == 0) continue;
                int32_t X = rx[i] - minx + offx + px;
                int32_t Y = ry[i] - miny + offy + py;
                uint8_t col[4];
                rs_color_rgba(st, palbase + idx, col);
                uint32_t q = (uint32_t)(Y * W + X) * 4u;
                rgba[q + 0] = col[0];
                rgba[q + 1] = col[1];
                rgba[q + 2] = col[2];
                rgba[q + 3] = col[3];
                idxp[Y * W + X] = (uint8_t)((palbase + idx) & 0xFFu);
            }
        }
    }

    for (uint32_t i = 0; i < 256u; i++) rs_color_rgba(st, i, out->pal[i]);
    out->w = (uint32_t)W;
    out->h = (uint32_t)H;
    out->ox = -minx;
    out->oy = -miny;
    out->rgba = rgba;
    out->idx = idxp;
    *out_empty = 0;

    free(rx); free(ry); free(rdw); free(rdh); free(starts); free(bpp8s);
    bac_free_assembly(&as);
    return SRDC_OK;
}

/* ============================================================================
 * 3. MaxRects atlas packer (exact match to bac2dc.py)
 * ============================================================================ */
typedef struct { uint32_t w, h; uint32_t orig_idx; } SizeOpt;
typedef struct { uint32_t x, y, w, h; } Rect;
typedef struct { uint32_t idx, w, h; } PackItem;
typedef struct { uint32_t idx, x, y; } PlacedPos;

typedef struct {
    uint32_t   w, h;
    PlacedPos *pos;
    uint32_t   count;
} PackPage;

typedef struct {
    PackPage *pages;
    uint32_t  count;
} PackResult;

static void pack_result_free(PackResult *pr) {
    if (!pr) return;
    for (uint32_t i = 0; i < pr->count; i++) free(pr->pages[i].pos);
    free(pr->pages);
    pr->pages = NULL;
    pr->count = 0;
}

static uint32_t gen_sizes(SizeOpt out[64]) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < 8; i++) {
        uint32_t w = 8u << i;
        for (uint32_t j = 0; j < 8; j++) {
            uint32_t h = 8u << j;
            if (w <= MAX_TEX && h <= MAX_TEX && w <= h * MAX_RATIO && h <= w * MAX_RATIO) {
                out[n].w = w;
                out[n].h = h;
                out[n].orig_idx = n;
                n++;
            }
        }
    }
    return n;
}

static int cmp_size_single(const void *a, const void *b) {
    const SizeOpt *x = (const SizeOpt *)a, *y = (const SizeOpt *)b;
    uint32_t ax = x->w * x->h, ay = y->w * y->h;
    if (ax != ay) return (ax < ay) ? -1 : 1;
    uint32_t dx = (x->w > x->h) ? (x->w - x->h) : (x->h - x->w);
    uint32_t dy = (y->w > y->h) ? (y->w - y->h) : (y->h - y->w);
    if (dx != dy) return (dx < dy) ? -1 : 1;
    if (x->w != y->w) return (x->w > y->w) ? -1 : 1;
    return (x->orig_idx < y->orig_idx) ? -1 : 1;
}

static int cmp_size_desc_stable(const void *a, const void *b) {
    const SizeOpt *x = (const SizeOpt *)a, *y = (const SizeOpt *)b;
    uint32_t ax = x->w * x->h, ay = y->w * y->h;
    if (ax != ay) return (ax > ay) ? -1 : 1;
    return (x->orig_idx < y->orig_idx) ? -1 : 1;
}

static int cmp_item_ord0(const void *a, const void *b) {
    const PackItem *x = (const PackItem *)a, *y = (const PackItem *)b;
    if (x->h != y->h) return (x->h > y->h) ? -1 : 1;
    if (x->w != y->w) return (x->w > y->w) ? -1 : 1;
    return (x->idx < y->idx) ? -1 : (x->idx > y->idx ? 1 : 0);
}
static int cmp_item_ord1(const void *a, const void *b) {
    const PackItem *x = (const PackItem *)a, *y = (const PackItem *)b;
    if (x->w != y->w) return (x->w > y->w) ? -1 : 1;
    if (x->h != y->h) return (x->h > y->h) ? -1 : 1;
    return (x->idx < y->idx) ? -1 : (x->idx > y->idx ? 1 : 0);
}
static int cmp_item_ord2(const void *a, const void *b) {
    const PackItem *x = (const PackItem *)a, *y = (const PackItem *)b;
    uint32_t ax = x->w * x->h, ay = y->w * y->h;
    if (ax != ay) return (ax > ay) ? -1 : 1;
    return (x->idx < y->idx) ? -1 : (x->idx > y->idx ? 1 : 0);
}

static int mr_place(Rect **free_p, uint32_t *free_len_p, uint32_t *free_cap_p,
                    uint32_t w, uint32_t h, uint32_t *out_x, uint32_t *out_y) {
    Rect *fl = *free_p;
    uint32_t flen = *free_len_p;
    int found = 0;
    uint32_t bk0 = 0, bk1 = 0, bk2 = 0, bk3 = 0;
    uint32_t bx = 0, by = 0;

    for (uint32_t i = 0; i < flen; i++) {
        uint32_t fx = fl[i].x, fy = fl[i].y, fw = fl[i].w, fh = fl[i].h;
        if (w <= fw && h <= fh) {
            uint32_t dw = fw - w, dh = fh - h;
            uint32_t k0 = (dw < dh) ? dw : dh;
            uint32_t k1 = (dw > dh) ? dw : dh;
            uint32_t k2 = fy, k3 = fx;
            if (!found ||
                k0 < bk0 ||
                (k0 == bk0 && k1 < bk1) ||
                (k0 == bk0 && k1 == bk1 && k2 < bk2) ||
                (k0 == bk0 && k1 == bk1 && k2 == bk2 && k3 < bk3)) {
                found = 1;
                bk0 = k0; bk1 = k1; bk2 = k2; bk3 = k3;
                bx = fx; by = fy;
            }
        }
    }
    if (!found) return 0;

    uint32_t x = bx, y = by;
    uint32_t nf_cap = flen * 4u + 8u;
    Rect *nf = (Rect *)malloc((size_t)nf_cap * sizeof(Rect));
    if (!nf) return -1;
    uint32_t nf_len = 0;

    for (uint32_t i = 0; i < flen; i++) {
        uint32_t fx = fl[i].x, fy = fl[i].y, fw = fl[i].w, fh = fl[i].h;
        if (x >= fx + fw || x + w <= fx || y >= fy + fh || y + h <= fy) {
            nf[nf_len++] = fl[i];
            continue;
        }
        if (x > fx)          nf[nf_len++] = (Rect){fx, fy, x - fx, fh};
        if (x + w < fx + fw) nf[nf_len++] = (Rect){x + w, fy, fx + fw - x - w, fh};
        if (y > fy)          nf[nf_len++] = (Rect){fx, fy, fw, y - fy};
        if (y + h < fy + fh) nf[nf_len++] = (Rect){fx, y + h, fw, fy + fh - y - h};
    }

    uint32_t out_len = 0;
    if (nf_len > *free_cap_p) {
        Rect *nb = (Rect *)realloc(fl, (size_t)nf_len * sizeof(Rect));
        if (!nb) { free(nf); return -1; }
        fl = nb; *free_p = nb; *free_cap_p = nf_len;
    }
    for (uint32_t i = 0; i < nf_len; i++) {
        Rect a = nf[i];
        int contained = 0;
        for (uint32_t j = 0; j < nf_len; j++) {
            if (j == i) continue;
            Rect b = nf[j];
            if (a.x >= b.x && a.y >= b.y &&
                a.x + a.w <= b.x + b.w && a.y + a.h <= b.y + b.h) {
                int eq = (a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h);
                if (!eq || j < i) { contained = 1; break; }
            }
        }
        if (!contained) fl[out_len++] = a;
    }
    free(nf);
    *free_len_p = out_len;
    *out_x = x;
    *out_y = y;
    return 1;
}

static int mr_fill(const PackItem *items, uint32_t n, uint32_t W, uint32_t H, int order_id,
                   PlacedPos **out_pos, uint32_t *out_npos,
                   PackItem **out_rest, uint32_t *out_nrest) {
    PackItem *sorted = (PackItem *)malloc((size_t)n * sizeof(PackItem));
    PlacedPos *pos = (PlacedPos *)malloc((size_t)n * sizeof(PlacedPos));
    PackItem *rest = (PackItem *)malloc((size_t)n * sizeof(PackItem));
    uint32_t fcap = 64u, flen = 1u;
    Rect *fl = (Rect *)malloc((size_t)fcap * sizeof(Rect));
    if (!sorted || !pos || !rest || !fl) {
        free(sorted); free(pos); free(rest); free(fl);
        return SRDC_ERR_NOMEM;
    }
    memcpy(sorted, items, (size_t)n * sizeof(PackItem));
    qsort(sorted, n, sizeof(PackItem),
          order_id == 0 ? cmp_item_ord0 : (order_id == 1 ? cmp_item_ord1 : cmp_item_ord2));
    fl[0] = (Rect){0, 0, W, H};

    uint32_t npos = 0, nrest = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t px = 0, py = 0;
        int r = mr_place(&fl, &flen, &fcap, sorted[i].w, sorted[i].h, &px, &py);
        if (r < 0) {
            free(sorted); free(pos); free(rest); free(fl);
            return SRDC_ERR_NOMEM;
        }
        if (r == 0) {
            rest[nrest++] = sorted[i];
        } else {
            pos[npos].idx = sorted[i].idx;
            pos[npos].x = px;
            pos[npos].y = py;
            npos++;
        }
    }
    free(sorted);
    free(fl);
    *out_pos = pos;
    *out_npos = npos;
    *out_rest = rest;
    *out_nrest = nrest;
    return SRDC_OK;
}

static int mr_single(const PackItem *items, uint32_t n, PackPage *out_page, int *found) {
    *found = 0;
    uint32_t area = 0, mw = 0, mh = 0;
    for (uint32_t i = 0; i < n; i++) {
        area += items[i].w * items[i].h;
        if (items[i].w > mw) mw = items[i].w;
        if (items[i].h > mh) mh = items[i].h;
    }
    SizeOpt all[64], cands[64];
    uint32_t nall = gen_sizes(all), nc = 0;
    for (uint32_t i = 0; i < nall; i++) {
        if (all[i].w * all[i].h >= area && all[i].w >= mw && all[i].h >= mh)
            cands[nc++] = all[i];
    }
    qsort(cands, nc, sizeof(SizeOpt), cmp_size_single);
    for (uint32_t ci = 0; ci < nc; ci++) {
        for (int ord = 0; ord < 3; ord++) {
            PlacedPos *pos = NULL; PackItem *rest = NULL;
            uint32_t npos = 0, nrest = 0;
            int rc = mr_fill(items, n, cands[ci].w, cands[ci].h, ord, &pos, &npos, &rest, &nrest);
            if (rc != SRDC_OK) return rc;
            free(rest);
            if (nrest == 0) {
                out_page->w = cands[ci].w;
                out_page->h = cands[ci].h;
                out_page->pos = pos;
                out_page->count = npos;
                *found = 1;
                return SRDC_OK;
            }
            free(pos);
        }
    }
    return SRDC_OK;
}

static uint64_t pack_cost(const PackResult *pr) {
    uint64_t c = 0;
    for (uint32_t i = 0; i < pr->count; i++)
        c += (uint64_t)pr->pages[i].w * (uint64_t)pr->pages[i].h;
    if (pr->count > 0) c += (uint64_t)PAGE_COST * (uint64_t)(pr->count - 1u);
    return c;
}

static int pack_solve(const PackItem *items, uint32_t n, int depth, PackResult *out) {
    memset(out, 0, sizeof(*out));
    PackPage one;
    memset(&one, 0, sizeof(one));
    int has_one = 0;
    int rc = mr_single(items, n, &one, &has_one);
    if (rc != SRDC_OK) return rc;

    PackResult best = {0};
    if (has_one) {
        best.pages = (PackPage *)malloc(sizeof(PackPage));
        if (!best.pages) { free(one.pos); return SRDC_ERR_NOMEM; }
        best.pages[0] = one;
        best.count = 1;
    }

    if (depth <= 1 || n < 2) {
        if (best.count == 0) {
            PlacedPos *pos = NULL; PackItem *rest = NULL;
            uint32_t npos = 0, nrest = 0;
            rc = mr_fill(items, n, MAX_TEX, MAX_TEX, 0, &pos, &npos, &rest, &nrest);
            if (rc != SRDC_OK) return rc;
            if (npos == 0) { free(pos); free(rest); return SRDC_ERR_FORMAT; }
            PackResult more = {0};
            if (nrest > 0) {
                rc = pack_solve(rest, nrest, 1, &more);
                if (rc != SRDC_OK) { free(pos); free(rest); return rc; }
            }
            free(rest);
            out->count = 1u + more.count;
            out->pages = (PackPage *)malloc((size_t)out->count * sizeof(PackPage));
            if (!out->pages) { free(pos); pack_result_free(&more); return SRDC_ERR_NOMEM; }
            out->pages[0] = (PackPage){MAX_TEX, MAX_TEX, pos, npos};
            for (uint32_t i = 0; i < more.count; i++) out->pages[1u + i] = more.pages[i];
            free(more.pages);
            return SRDC_OK;
        }
        *out = best;
        return SRDC_OK;
    }

    uint32_t limit = has_one ? (one.w * one.h) : (MAX_TEX * MAX_TEX * 4u);
    SizeOpt all[64], cands[64];
    uint32_t nall = gen_sizes(all), nc = 0;
    for (uint32_t i = 0; i < nall; i++) {
        if (!has_one || all[i].w * all[i].h < limit)
            cands[nc++] = all[i];
    }
    qsort(cands, nc, sizeof(SizeOpt), cmp_size_desc_stable);
    if (nc > 12u) nc = 12u;

    for (uint32_t ci = 0; ci < nc; ci++) {
        PlacedPos *pos = NULL; PackItem *rest = NULL;
        uint32_t npos = 0, nrest = 0;
        rc = mr_fill(items, n, cands[ci].w, cands[ci].h, 0, &pos, &npos, &rest, &nrest);
        if (rc != SRDC_OK) { pack_result_free(&best); return rc; }
        if (npos == 0 || nrest == 0) { free(pos); free(rest); continue; }

        PackResult sub = {0};
        rc = pack_solve(rest, nrest, depth - 1, &sub);
        free(rest);
        if (rc != SRDC_OK) { free(pos); pack_result_free(&best); return rc; }

        PackResult cand = {0};
        cand.count = 1u + sub.count;
        cand.pages = (PackPage *)malloc((size_t)cand.count * sizeof(PackPage));
        if (!cand.pages) { free(pos); pack_result_free(&sub); pack_result_free(&best); return SRDC_ERR_NOMEM; }
        cand.pages[0] = (PackPage){cands[ci].w, cands[ci].h, pos, npos};
        for (uint32_t i = 0; i < sub.count; i++) cand.pages[1u + i] = sub.pages[i];
        free(sub.pages);

        if (best.count == 0 || pack_cost(&cand) < pack_cost(&best)) {
            pack_result_free(&best);
            best = cand;
        } else {
            pack_result_free(&cand);
        }
    }

    if (best.count == 0) return pack_solve(items, n, 1, out);
    *out = best;
    return SRDC_OK;
}

static int pack_pages(const PackItem *items, uint32_t n, int max_pages, PackResult *out) {
    memset(out, 0, sizeof(*out));
    if (n == 0) return SRDC_OK;
    for (uint32_t i = 0; i < n; i++) {
        if (items[i].w > MAX_TEX || items[i].h > MAX_TEX) return SRDC_ERR_FORMAT;
    }
    return pack_solve(items, n, max_pages, out);
}

/* ============================================================================
 * 4. Palette classification, grouping, DCPL & DSPR serialization
 * ============================================================================ */
typedef struct {
    uint16_t c[16];
} Pal16;

typedef struct {
    Pal16   *pals;
    uint32_t count;
    uint32_t cap;
} PalList;

static int pal_list_get_or_add(PalList *pl, const Pal16 *p, int32_t *out_id) {
    for (uint32_t i = 0; i < pl->count; i++) {
        if (memcmp(pl->pals[i].c, p->c, sizeof(p->c)) == 0) {
            *out_id = (int32_t)i;
            return SRDC_OK;
        }
    }
    if (pl->count == pl->cap) {
        uint32_t nc = pl->cap ? pl->cap * 2u : 16u;
        Pal16 *np = (Pal16 *)realloc(pl->pals, (size_t)nc * sizeof(Pal16));
        if (!np) return SRDC_ERR_NOMEM;
        pl->pals = np; pl->cap = nc;
    }
    pl->pals[pl->count] = *p;
    *out_id = (int32_t)pl->count++;
    return SRDC_OK;
}

typedef struct {
    uint32_t w, h;
    int32_t  ox, oy;
    uint8_t *rgba;    /* w * h * 4 */
    uint8_t *idx;     /* w * h (raw DS index plane) */
    uint8_t  src_pal[256][4];
    uint64_t hash;
    /* Filled by assign_palettes */
    int32_t  pal_id;  /* -1 = direct */
    uint8_t  row;     /* 0..15 raw, 0xFE remap, 0xFF direct */
    uint8_t *idx4;    /* w * h (4-bit values) */
    /* Filled by atlas placement */
    uint8_t  page;
    uint16_t x, y;
} TrimmedImg;

static uint64_t hash_trimmed(uint32_t w, uint32_t h, int32_t ox, int32_t oy, const uint8_t *rgba) {
    uint64_t hv = 14695981039346656037ULL;
    uint32_t hdr[4] = {w, h, (uint32_t)ox, (uint32_t)oy};
    const uint8_t *hp = (const uint8_t *)hdr;
    for (size_t i = 0; i < sizeof(hdr); i++) { hv ^= hp[i]; hv *= 1099511628211ULL; }
    size_t nb = (size_t)w * (size_t)h * 4u;
    for (size_t i = 0; i < nb; i++) { hv ^= rgba[i]; hv *= 1099511628211ULL; }
    return hv;
}

typedef struct {
    uint16_t cols[16];
    uint32_t ncols;
    uint32_t *members;
    uint32_t  nmembers;
    uint32_t  cap_members;
} RemapGroup;

static int cmp_u16(const void *a, const void *b) {
    uint16_t x = *(const uint16_t *)a, y = *(const uint16_t *)b;
    return (x < y) ? -1 : (x > y ? 1 : 0);
}

static int color_set_add(uint16_t *arr, uint32_t *n, uint32_t maxn, uint16_t c) {
    for (uint32_t i = 0; i < *n; i++) {
        if (arr[i] == c) return 1;
    }
    if (*n >= maxn) return 0;
    arr[(*n)++] = c;
    return 1;
}

static int assign_palettes(TrimmedImg *imgs, uint32_t nimg, PalList *pl) {
    RemapGroup *groups = NULL;
    uint32_t ngroups = 0, cap_groups = 0;
    int rc = SRDC_OK;

    for (uint32_t i = 0; i < nimg; i++) {
        TrimmedImg *im = &imgs[i];
        uint32_t npx = im->w * im->h;
        int raw_row = -1;
        int raw_ok = 1;
        int any_nz = 0;
        for (uint32_t k = 0; k < npx; k++) {
            uint8_t v = im->idx[k];
            if (v == 0) continue;
            any_nz = 1;
            if ((v & 15u) == 0) { raw_ok = 0; break; }
            int r = v >> 4;
            if (raw_row < 0) raw_row = r;
            else if (raw_row != r) { raw_ok = 0; break; }
        }
        if (raw_ok && any_nz) {
            Pal16 p16;
            p16.c[0] = 0;
            for (uint32_t j = 1; j < 16u; j++) {
                const uint8_t *q = im->src_pal[(uint32_t)raw_row * 16u + j];
                p16.c[j] = ds_rgba_to_argb1555(q[0], q[1], q[2], q[3]);
            }
            rc = pal_list_get_or_add(pl, &p16, &im->pal_id);
            if (rc != SRDC_OK) goto done;
            im->row = (uint8_t)raw_row;
            im->idx4 = (uint8_t *)malloc(npx);
            if (!im->idx4) { rc = SRDC_ERR_NOMEM; goto done; }
            for (uint32_t k = 0; k < npx; k++) im->idx4[k] = (uint8_t)(im->idx[k] & 15u);
            continue;
        }

        /* Collect unique opaque ARGB1555 colors */
        uint16_t cols[16];
        uint32_t ncols = 0;
        int too_many = 0;
        for (uint32_t k = 0; k < npx; k++) {
            const uint8_t *q = im->rgba + (size_t)k * 4u;
            if (q[3] >= 128u) {
                uint16_t c = ds_rgba_to_argb1555(q[0], q[1], q[2], q[3]);
                if (!color_set_add(cols, &ncols, 15u, c)) { too_many = 1; break; }
            }
        }
        if (!too_many) {
            int placed = 0;
            for (uint32_t g = 0; g < ngroups; g++) {
                uint16_t uni[16];
                uint32_t nuni = groups[g].ncols;
                memcpy(uni, groups[g].cols, nuni * sizeof(uint16_t));
                int fits = 1;
                for (uint32_t ci = 0; ci < ncols; ci++) {
                    if (!color_set_add(uni, &nuni, 15u, cols[ci])) { fits = 0; break; }
                }
                if (fits) {
                    memcpy(groups[g].cols, uni, nuni * sizeof(uint16_t));
                    groups[g].ncols = nuni;
                    if (groups[g].nmembers == groups[g].cap_members) {
                        uint32_t nc = groups[g].cap_members ? groups[g].cap_members * 2u : 8u;
                        uint32_t *nm = (uint32_t *)realloc(groups[g].members, (size_t)nc * sizeof(uint32_t));
                        if (!nm) { rc = SRDC_ERR_NOMEM; goto done; }
                        groups[g].members = nm; groups[g].cap_members = nc;
                    }
                    groups[g].members[groups[g].nmembers++] = i;
                    placed = 1;
                    break;
                }
            }
            if (!placed) {
                if (ngroups == cap_groups) {
                    uint32_t nc = cap_groups ? cap_groups * 2u : 8u;
                    RemapGroup *ng = (RemapGroup *)realloc(groups, (size_t)nc * sizeof(RemapGroup));
                    if (!ng) { rc = SRDC_ERR_NOMEM; goto done; }
                    groups = ng; cap_groups = nc;
                }
                RemapGroup *gr = &groups[ngroups++];
                memset(gr, 0, sizeof(*gr));
                memcpy(gr->cols, cols, ncols * sizeof(uint16_t));
                gr->ncols = ncols;
                gr->cap_members = 8u;
                gr->members = (uint32_t *)malloc(gr->cap_members * sizeof(uint32_t));
                if (!gr->members) { rc = SRDC_ERR_NOMEM; goto done; }
                gr->members[gr->nmembers++] = i;
            }
        } else {
            im->pal_id = -1;
            im->row = PAL_DIRECT;
            im->idx4 = NULL;
        }
    }

    for (uint32_t g = 0; g < ngroups; g++) {
        RemapGroup *gr = &groups[g];
        qsort(gr->cols, gr->ncols, sizeof(uint16_t), cmp_u16);
        Pal16 p16;
        memset(&p16, 0, sizeof(p16));
        for (uint32_t j = 0; j < gr->ncols; j++) p16.c[1u + j] = gr->cols[j];
        int32_t pid = -1;
        rc = pal_list_get_or_add(pl, &p16, &pid);
        if (rc != SRDC_OK) goto done;

        for (uint32_t mi = 0; mi < gr->nmembers; mi++) {
            TrimmedImg *im = &imgs[gr->members[mi]];
            uint32_t npx = im->w * im->h;
            im->pal_id = pid;
            im->row = PAL_REMAP;
            im->idx4 = (uint8_t *)malloc(npx);
            if (!im->idx4) { rc = SRDC_ERR_NOMEM; goto done; }
            for (uint32_t k = 0; k < npx; k++) {
                const uint8_t *q = im->rgba + (size_t)k * 4u;
                if (q[3] < 128u) {
                    im->idx4[k] = 0;
                } else {
                    uint16_t c = ds_rgba_to_argb1555(q[0], q[1], q[2], q[3]);
                    uint8_t idx = 0;
                    for (uint32_t j = 0; j < gr->ncols; j++) {
                        if (gr->cols[j] == c) { idx = (uint8_t)(j + 1u); break; }
                    }
                    im->idx4[k] = idx;
                }
            }
        }
    }

done:
    for (uint32_t g = 0; g < ngroups; g++) free(groups[g].members);
    free(groups);
    return rc;
}

typedef struct {
    int32_t  image;
    uint16_t duration;
} FrameOut;

typedef struct {
    uint32_t  first;
    uint32_t  nframes;
    int16_t   loop_frame;
    int16_t   next_anim;
    uint8_t   fmt;
    FrameOut *frames;
} AnimOut;

static int is_single_page_ident(const char *ident) {
    if (!ident) return 0;
    for (size_t i = 0; i < sizeof(kSinglePageSubstr) / sizeof(kSinglePageSubstr[0]); i++) {
        if (strstr(ident, kSinglePageSubstr[i]) != NULL) return 1;
    }
    return 0;
}

int ds_bac_convert_mem(const uint8_t *data, uint32_t size, const char *ident,
                       const char *out_bac_dir, int mapping_shift,
                       int write_argb_for_pal4, DsBacConvertStats *stats_out) {
    DsBac bac;
    int rc = ds_bac_parse(data, size, &bac);
    if (rc != SRDC_OK) return rc;

    rc = ds_mkdir_p(out_bac_dir);
    if (rc != SRDC_OK) { ds_bac_free(&bac); return rc; }

    TrimmedImg *imgs = NULL;
    uint32_t nimg = 0, cap_img = 0;
    AnimOut *aout = (AnimOut *)calloc(bac.num_anims ? bac.num_anims : 1u, sizeof(AnimOut));
    Pal16 *anim_row0 = (Pal16 *)calloc(bac.num_anims ? bac.num_anims : 1u, sizeof(Pal16));
    uint8_t *anim_row0_has = (uint8_t *)calloc(bac.num_anims ? bac.num_anims : 1u, 1);
    uint32_t num_anim_row0 = 0;
    PalList pl = {0};
    int32_t *anim_pals = NULL;

    if (!aout || !anim_row0 || !anim_row0_has) { rc = SRDC_ERR_NOMEM; goto cleanup; }

    for (uint32_t ai = 0; ai < bac.num_anims; ai++) {
        const DsBacAnim *a = &bac.anims[ai];
        BacRenderState st;
        rs_init(&st, &bac, a, mapping_shift);

        aout[ai].nframes = a->num_frames;
        aout[ai].loop_frame = (int16_t)a->loop_frame;
        aout[ai].next_anim  = (a->next_anim >= 0) ? (int16_t)a->next_anim : (int16_t)a->loop_anim;
        aout[ai].fmt = (uint8_t)a->fmt;
        if (a->num_frames > 0) {
            aout[ai].frames = (FrameOut *)calloc(a->num_frames, sizeof(FrameOut));
            if (!aout[ai].frames) { rs_free(&st); rc = SRDC_ERR_NOMEM; goto cleanup; }
        }

        for (uint32_t fi = 0; fi < a->num_frames; fi++) {
            const DsBacFrame *f = &a->frames[fi];
            rc = rs_apply(&st, f);
            if (rc != SRDC_OK) { rs_free(&st); goto cleanup; }
            if (fi == 0) {
                uint32_t ri = num_anim_row0++;
                if (st.has_palette) {
                    anim_row0_has[ri] = 1;
                    anim_row0[ri].c[0] = 0;
                    for (uint32_t j = 1; j < 16u; j++) {
                        uint8_t q[4];
                        rs_color_rgba(&st, j, q);
                        anim_row0[ri].c[j] = ds_rgba_to_argb1555(q[0], q[1], q[2], q[3]);
                    }
                }
            }
            aout[ai].frames[fi].image = -1;
            aout[ai].frames[fi].duration = f->duration;

            if (f->assembly_ofs >= 0 && st.has_tiles) {
                RenderedFrame rf;
                int empty = 1;
                rc = bac_render_frame(&bac, a, &st, f, &empty, &rf);
                if (rc != SRDC_OK) { rs_free(&st); goto cleanup; }
                if (!empty) {
                    /* Trim to non-zero alpha bounding box */
                    uint32_t x0 = rf.w, y0 = rf.h, x1 = 0, y1 = 0;
                    for (uint32_t y = 0; y < rf.h; y++) {
                        for (uint32_t x = 0; x < rf.w; x++) {
                            if (rf.rgba[(y * rf.w + x) * 4u + 3u] != 0) {
                                if (x < x0) x0 = x;
                                if (y < y0) y0 = y;
                                if (x + 1u > x1) x1 = x + 1u;
                                if (y + 1u > y1) y1 = y + 1u;
                            }
                        }
                    }
                    if (x0 < x1 && y0 < y1) {
                        uint32_t tw = x1 - x0, th = y1 - y0;
                        int32_t tox = rf.ox - (int32_t)x0;
                        int32_t toy = rf.oy - (int32_t)y0;
                        uint8_t *trgba = (uint8_t *)malloc((size_t)tw * (size_t)th * 4u);
                        uint8_t *tidx  = (uint8_t *)malloc((size_t)tw * (size_t)th);
                        if (!trgba || !tidx) {
                            free(trgba); free(tidx); rendered_free(&rf); rs_free(&st);
                            rc = SRDC_ERR_NOMEM; goto cleanup;
                        }
                        for (uint32_t y = 0; y < th; y++) {
                            memcpy(trgba + (size_t)y * tw * 4u,
                                   rf.rgba + ((size_t)(y0 + y) * rf.w + x0) * 4u, (size_t)tw * 4u);
                            memcpy(tidx + (size_t)y * tw,
                                   rf.idx + (size_t)(y0 + y) * rf.w + x0, tw);
                        }
                        uint64_t hv = hash_trimmed(tw, th, tox, toy, trgba);
                        int32_t found_idx = -1;
                        for (uint32_t k = 0; k < nimg; k++) {
                            if (imgs[k].hash == hv && imgs[k].w == tw && imgs[k].h == th &&
                                imgs[k].ox == tox && imgs[k].oy == toy &&
                                memcmp(imgs[k].rgba, trgba, (size_t)tw * (size_t)th * 4u) == 0) {
                                found_idx = (int32_t)k;
                                break;
                            }
                        }
                        if (found_idx >= 0) {
                            free(trgba); free(tidx);
                            aout[ai].frames[fi].image = found_idx;
                        } else {
                            if (nimg == cap_img) {
                                uint32_t nc = cap_img ? cap_img * 2u : 16u;
                                TrimmedImg *ni = (TrimmedImg *)realloc(imgs, (size_t)nc * sizeof(TrimmedImg));
                                if (!ni) {
                                    free(trgba); free(tidx); rendered_free(&rf); rs_free(&st);
                                    rc = SRDC_ERR_NOMEM; goto cleanup;
                                }
                                imgs = ni; cap_img = nc;
                            }
                            TrimmedImg *im = &imgs[nimg];
                            memset(im, 0, sizeof(*im));
                            im->w = tw; im->h = th;
                            im->ox = tox; im->oy = toy;
                            im->rgba = trgba; im->idx = tidx;
                            memcpy(im->src_pal, rf.pal, sizeof(rf.pal));
                            im->hash = hv;
                            im->pal_id = -1;
                            aout[ai].frames[fi].image = (int32_t)nimg;
                            nimg++;
                        }
                    }
                    rendered_free(&rf);
                }
            }
        }
        rs_free(&st);
    }

    rc = assign_palettes(imgs, nimg, &pl);
    if (rc != SRDC_OK) goto cleanup;

    anim_pals = (int32_t *)malloc((num_anim_row0 ? num_anim_row0 : 1u) * sizeof(int32_t));
    if (!anim_pals) { rc = SRDC_ERR_NOMEM; goto cleanup; }
    for (uint32_t i = 0; i < num_anim_row0; i++) {
        if (!anim_row0_has[i]) {
            anim_pals[i] = -1;
        } else {
            rc = pal_list_get_or_add(&pl, &anim_row0[i], &anim_pals[i]);
            if (rc != SRDC_OK) goto cleanup;
        }
    }

    /* Pack PAL4 images first, then direct images, on separate pages */
    int has_direct = 0;
    for (uint32_t i = 0; i < nimg; i++) {
        if (imgs[i].pal_id < 0) { has_direct = 1; break; }
    }
    int force_single = is_single_page_ident(ident);

    PackPage pages[4];
    uint8_t  page_pal4[4];
    uint32_t npages = 0;
    memset(pages, 0, sizeof(pages));

    for (int cls = 1; cls >= 0; cls--) {
        PackItem *sel = NULL;
        uint32_t nsel = 0;
        if (nimg > 0) {
            sel = (PackItem *)malloc((size_t)nimg * sizeof(PackItem));
            if (!sel) { rc = SRDC_ERR_NOMEM; goto cleanup_pages; }
            for (uint32_t i = 0; i < nimg; i++) {
                int is_p4 = (imgs[i].pal_id >= 0) ? 1 : 0;
                if (is_p4 == cls) {
                    sel[nsel].idx = i;
                    sel[nsel].w = imgs[i].w + 2u * GUTTER;
                    sel[nsel].h = imgs[i].h + 2u * GUTTER;
                    nsel++;
                }
            }
        }
        if (nsel > 0) {
            int npg = 4 - (int)npages - ((cls && has_direct) ? 1 : 0);
            if (force_single) npg = 1;
            PackResult pr = {0};
            rc = pack_pages(sel, nsel, npg, &pr);
            free(sel);
            if (rc != SRDC_OK) goto cleanup_pages;
            if (npages + pr.count > 4u) {
                pack_result_free(&pr);
                rc = SRDC_ERR_FORMAT;
                goto cleanup_pages;
            }
            for (uint32_t k = 0; k < pr.count; k++) {
                pages[npages] = pr.pages[k];
                page_pal4[npages] = (uint8_t)cls;
                npages++;
            }
            free(pr.pages);
        } else {
            free(sel);
        }
    }

    /* Emit atlas pages */
    for (uint32_t pn = 0; pn < npages; pn++) {
        uint32_t W = pages[pn].w, H = pages[pn].h;
        for (uint32_t k = 0; k < pages[pn].count; k++) {
            uint32_t idx = pages[pn].pos[k].idx;
            imgs[idx].page = (uint8_t)pn;
            imgs[idx].x = (uint16_t)(pages[pn].pos[k].x + GUTTER);
            imgs[idx].y = (uint16_t)(pages[pn].pos[k].y + GUTTER);
        }
        char fpath[1024];
        if (!page_pal4[pn] || write_argb_for_pal4) {
            uint8_t *argb = (uint8_t *)calloc((size_t)W * (size_t)H * 2u, 1);
            if (!argb) { rc = SRDC_ERR_NOMEM; goto cleanup_pages; }
            for (uint32_t k = 0; k < pages[pn].count; k++) {
                const TrimmedImg *im = &imgs[pages[pn].pos[k].idx];
                for (uint32_t y = 0; y < im->h; y++) {
                    for (uint32_t x = 0; x < im->w; x++) {
                        const uint8_t *q = im->rgba + ((size_t)y * im->w + x) * 4u;
                        uint16_t v = ds_rgba_to_argb1555(q[0], q[1], q[2], q[3]);
                        ds_wr16(argb + ((size_t)(im->y + y) * W + (im->x + x)) * 2u, v);
                    }
                }
            }
            snprintf(fpath, sizeof(fpath), "%s/atlas%u.argb1555", out_bac_dir, pn);
            rc = ds_write_file(fpath, argb, (size_t)W * (size_t)H * 2u);
            free(argb);
            if (rc != SRDC_OK) goto cleanup_pages;
        }
        if (page_pal4[pn]) {
            size_t pt4_len = ((size_t)W * (size_t)H) / 2u;
            uint8_t *pt4 = (uint8_t *)calloc(pt4_len, 1);
            if (!pt4) { rc = SRDC_ERR_NOMEM; goto cleanup_pages; }
            for (uint32_t k = 0; k < pages[pn].count; k++) {
                const TrimmedImg *im = &imgs[pages[pn].pos[k].idx];
                for (uint32_t y = 0; y < im->h; y++) {
                    const uint8_t *row = im->idx4 + (size_t)y * im->w;
                    for (uint32_t x = 0; x < im->w; x++) {
                        uint8_t v = row[x];
                        if (v) {
                            uint32_t m = ds_twiddle_index(im->x + x, im->y + y, W, H);
                            pt4[m >> 1] |= (uint8_t)(v << ((m & 1u) * 4u));
                        }
                    }
                }
            }
            snprintf(fpath, sizeof(fpath), "%s/atlas%u.pt4", out_bac_dir, pn);
            rc = ds_write_file(fpath, pt4, pt4_len);
            free(pt4);
            if (rc != SRDC_OK) goto cleanup_pages;
        }
    }

    /* Emit frames.bin (DSPR v1) */
    {
        DsBuf fb = {0};
        uint32_t nframes = 0;
        for (uint32_t ai = 0; ai < bac.num_anims; ai++) nframes += aout[ai].nframes;
        ds_buf_append(&fb, "DSPR", 4);
        ds_buf_u16(&fb, 1);
        ds_buf_u16(&fb, (uint16_t)npages);
        ds_buf_u16(&fb, (uint16_t)nimg);
        ds_buf_u16(&fb, (uint16_t)bac.num_anims);
        ds_buf_u16(&fb, (uint16_t)nframes);
        ds_buf_u16(&fb, 0);
        for (uint32_t pn = 0; pn < npages; pn++) {
            ds_buf_u16(&fb, (uint16_t)pages[pn].w);
            ds_buf_u16(&fb, (uint16_t)pages[pn].h);
        }
        for (uint32_t i = 0; i < nimg; i++) {
            ds_buf_u8(&fb, imgs[i].page);
            ds_buf_u8(&fb, 0);
            ds_buf_u16(&fb, imgs[i].x);
            ds_buf_u16(&fb, imgs[i].y);
            ds_buf_u16(&fb, (uint16_t)imgs[i].w);
            ds_buf_u16(&fb, (uint16_t)imgs[i].h);
            ds_buf_u16(&fb, (uint16_t)(int16_t)imgs[i].ox);
            ds_buf_u16(&fb, (uint16_t)(int16_t)imgs[i].oy);
            ds_buf_u16(&fb, 0);
        }
        uint32_t first = 0;
        for (uint32_t ai = 0; ai < bac.num_anims; ai++) {
            ds_buf_u16(&fb, (uint16_t)first);
            ds_buf_u16(&fb, (uint16_t)aout[ai].nframes);
            ds_buf_u16(&fb, (uint16_t)aout[ai].loop_frame);
            ds_buf_u16(&fb, (uint16_t)aout[ai].next_anim);
            ds_buf_u8(&fb, aout[ai].fmt);
            ds_buf_u8(&fb, 0);
            ds_buf_u16(&fb, 0);
            first += aout[ai].nframes;
        }
        for (uint32_t ai = 0; ai < bac.num_anims; ai++) {
            for (uint32_t fi = 0; fi < aout[ai].nframes; fi++) {
                ds_buf_u16(&fb, (uint16_t)(aout[ai].frames[fi].image & 0xFFFF));
                ds_buf_u16(&fb, aout[ai].frames[fi].duration);
            }
        }
        char fpath[1024];
        snprintf(fpath, sizeof(fpath), "%s/frames.bin", out_bac_dir);
        rc = ds_write_file(fpath, fb.data, fb.len);
        ds_buf_free(&fb);
        if (rc != SRDC_OK) goto cleanup_pages;
    }

    /* Emit palettes.bin (DCPL v1) */
    {
        DsBuf pb = {0};
        ds_buf_append(&pb, "DCPL", 4);
        ds_buf_u16(&pb, 1);
        ds_buf_u16(&pb, (uint16_t)npages);
        ds_buf_u16(&pb, (uint16_t)nimg);
        ds_buf_u16(&pb, (uint16_t)num_anim_row0);
        ds_buf_u16(&pb, (uint16_t)pl.count);
        ds_buf_u16(&pb, 0);

        for (uint32_t pn = 0; pn < npages; pn++) ds_buf_u8(&pb, page_pal4[pn] ? 1u : 0u);
        ds_buf_align(&pb, 4);

        for (uint32_t i = 0; i < pl.count; i++) {
            for (uint32_t j = 0; j < 16u; j++) ds_buf_u16(&pb, pl.pals[i].c[j]);
        }

        uint16_t *masks = (uint16_t *)calloc(pl.count ? pl.count : 1u, sizeof(uint16_t));
        if (!masks) { ds_buf_free(&pb); rc = SRDC_ERR_NOMEM; goto cleanup_pages; }
        for (uint32_t i = 0; i < nimg; i++) {
            if (imgs[i].pal_id >= 0 && imgs[i].idx4) {
                uint32_t npx = imgs[i].w * imgs[i].h;
                uint16_t m = 0;
                for (uint32_t k = 0; k < npx; k++) {
                    uint8_t v = imgs[i].idx4[k];
                    if (v) m |= (uint16_t)(1u << v);
                }
                masks[imgs[i].pal_id] |= m;
            }
        }
        for (uint32_t i = 0; i < pl.count; i++) ds_buf_u16(&pb, masks[i]);
        free(masks);

        for (uint32_t i = 0; i < nimg; i++)
            ds_buf_u16(&pb, (imgs[i].pal_id < 0) ? 0xFFFFu : (uint16_t)imgs[i].pal_id);
        for (uint32_t i = 0; i < num_anim_row0; i++)
            ds_buf_u16(&pb, (anim_pals[i] < 0) ? 0xFFFFu : (uint16_t)anim_pals[i]);
        for (uint32_t i = 0; i < nimg; i++) ds_buf_u8(&pb, imgs[i].row);
        ds_buf_align(&pb, 4);

        char fpath[1024];
        snprintf(fpath, sizeof(fpath), "%s/palettes.bin", out_bac_dir);
        rc = ds_write_file(fpath, pb.data, pb.len);
        ds_buf_free(&pb);
        if (rc != SRDC_OK) goto cleanup_pages;
    }

    if (stats_out) {
        stats_out->num_anims = bac.num_anims;
        stats_out->num_images = nimg;
        stats_out->num_pages = npages;
        stats_out->num_palettes = pl.count;
    }

cleanup_pages:
    for (uint32_t pn = 0; pn < npages; pn++) free(pages[pn].pos);
cleanup:
    free(anim_pals);
    free(pl.pals);
    free(anim_row0);
    free(anim_row0_has);
    if (aout) {
        for (uint32_t ai = 0; ai < bac.num_anims; ai++) free(aout[ai].frames);
        free(aout);
    }
    for (uint32_t i = 0; i < nimg; i++) {
        free(imgs[i].rgba);
        free(imgs[i].idx);
        free(imgs[i].idx4);
    }
    free(imgs);
    ds_bac_free(&bac);
    return rc;
}

/* ============================================================================
 * 5. atlas_pal4.py exact C port (ds_atlas_dir_to_pal4)
 * ============================================================================ */
int ds_atlas_dir_to_pal4(const char *dir) {
    char fpath[1024];
    snprintf(fpath, sizeof(fpath), "%s/frames.bin", dir);
    uint8_t *fb = NULL;
    uint32_t fb_len = 0;
    int rc = ds_read_file(fpath, &fb, &fb_len);
    if (rc != SRDC_OK) return rc;
    if (fb_len < 16 || memcmp(fb, "DSPR", 4) != 0) {
        free(fb);
        return SRDC_ERR_FORMAT;
    }
    uint16_t npages = ds_rd16(fb + 6);
    uint16_t nimg   = ds_rd16(fb + 8);
    uint16_t nanim  = ds_rd16(fb + 10);
    if (fb_len < 16u + 4u * npages + 16u * nimg) { free(fb); return SRDC_ERR_FORMAT; }

    PalList pl = {0};
    int32_t *image_pal = (int32_t *)malloc((nimg ? nimg : 1u) * sizeof(int32_t));
    uint8_t *page_fmt  = (uint8_t *)calloc(npages ? npages : 1u, 1);
    if (!image_pal || !page_fmt) {
        free(image_pal); free(page_fmt); free(fb);
        return SRDC_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < nimg; i++) image_pal[i] = -1;

    for (uint32_t pn = 0; pn < npages; pn++) {
        uint16_t W = ds_rd16(fb + 16u + 4u * pn);
        uint16_t H = ds_rd16(fb + 16u + 4u * pn + 2u);
        snprintf(fpath, sizeof(fpath), "%s/atlas%u.argb1555", dir, pn);
        uint8_t *raw = NULL;
        uint32_t raw_len = 0;
        if (ds_read_file(fpath, &raw, &raw_len) != SRDC_OK || raw_len != (uint32_t)W * (uint32_t)H * 2u) {
            free(raw);
            page_fmt[pn] = 0;
            continue;
        }

        /* Collect images on this page */
        uint16_t (*img_cols)[16] = (uint16_t (*)[16])calloc(nimg ? nimg : 1u, sizeof(uint16_t[16]));
        uint32_t *img_ncols = (uint32_t *)calloc(nimg ? nimg : 1u, sizeof(uint32_t));
        uint32_t *on = (uint32_t *)malloc((nimg ? nimg : 1u) * sizeof(uint32_t));
        uint32_t non = 0;
        if (!img_cols || !img_ncols || !on) {
            free(img_cols); free(img_ncols); free(on); free(raw);
            rc = SRDC_ERR_NOMEM; goto done;
        }

        int any_over15 = 0;
        for (uint32_t i = 0; i < nimg; i++) {
            const uint8_t *im = fb + 16u + 4u * npages + 16u * i;
            if (im[0] != pn) continue;
            on[non++] = i;
            uint16_t x = ds_rd16(im + 2), y = ds_rd16(im + 4);
            uint16_t w = ds_rd16(im + 6), h = ds_rd16(im + 8);
            for (uint32_t yy = 0; yy < h && !any_over15; yy++) {
                for (uint32_t xx = 0; xx < w; xx++) {
                    uint16_t c = ds_rd16(raw + ((size_t)(y + yy) * W + (x + xx)) * 2u);
                    if (c & 0x8000u) {
                        if (!color_set_add(img_cols[i], &img_ncols[i], 15u, c)) {
                            any_over15 = 1;
                            break;
                        }
                    }
                }
            }
            if (any_over15) break;
        }

        if (any_over15) {
            page_fmt[pn] = 0;
            free(img_cols); free(img_ncols); free(on); free(raw);
            continue;
        }

        RemapGroup *groups = NULL;
        uint32_t ngroups = 0, cap_groups = 0;
        for (uint32_t oi = 0; oi < non; oi++) {
            uint32_t i = on[oi];
            int placed = 0;
            for (uint32_t g = 0; g < ngroups; g++) {
                uint16_t uni[16];
                uint32_t nuni = groups[g].ncols;
                memcpy(uni, groups[g].cols, nuni * sizeof(uint16_t));
                int fits = 1;
                for (uint32_t ci = 0; ci < img_ncols[i]; ci++) {
                    if (!color_set_add(uni, &nuni, 15u, img_cols[i][ci])) { fits = 0; break; }
                }
                if (fits) {
                    memcpy(groups[g].cols, uni, nuni * sizeof(uint16_t));
                    groups[g].ncols = nuni;
                    if (groups[g].nmembers == groups[g].cap_members) {
                        uint32_t nc = groups[g].cap_members ? groups[g].cap_members * 2u : 8u;
                        uint32_t *nm = (uint32_t *)realloc(groups[g].members, (size_t)nc * sizeof(uint32_t));
                        if (!nm) { rc = SRDC_ERR_NOMEM; break; }
                        groups[g].members = nm; groups[g].cap_members = nc;
                    }
                    groups[g].members[groups[g].nmembers++] = i;
                    placed = 1;
                    break;
                }
            }
            if (rc != SRDC_OK) break;
            if (!placed) {
                if (ngroups == cap_groups) {
                    uint32_t nc = cap_groups ? cap_groups * 2u : 8u;
                    RemapGroup *ng = (RemapGroup *)realloc(groups, (size_t)nc * sizeof(RemapGroup));
                    if (!ng) { rc = SRDC_ERR_NOMEM; break; }
                    groups = ng; cap_groups = nc;
                }
                RemapGroup *gr = &groups[ngroups++];
                memset(gr, 0, sizeof(*gr));
                memcpy(gr->cols, img_cols[i], img_ncols[i] * sizeof(uint16_t));
                gr->ncols = img_ncols[i];
                gr->cap_members = 8u;
                gr->members = (uint32_t *)malloc(gr->cap_members * sizeof(uint32_t));
                if (!gr->members) { rc = SRDC_ERR_NOMEM; break; }
                gr->members[gr->nmembers++] = i;
            }
        }

        size_t pt4_len = ((size_t)W * (size_t)H) / 2u;
        uint8_t *pt4 = (rc == SRDC_OK) ? (uint8_t *)calloc(pt4_len, 1) : NULL;
        if (rc == SRDC_OK && !pt4) rc = SRDC_ERR_NOMEM;

        for (uint32_t g = 0; g < ngroups && rc == SRDC_OK; g++) {
            RemapGroup *gr = &groups[g];
            qsort(gr->cols, gr->ncols, sizeof(uint16_t), cmp_u16);
            Pal16 p16;
            memset(&p16, 0, sizeof(p16));
            for (uint32_t j = 0; j < gr->ncols; j++) p16.c[1u + j] = gr->cols[j];
            int32_t pid = -1;
            rc = pal_list_get_or_add(&pl, &p16, &pid);
            if (rc != SRDC_OK) break;
            for (uint32_t mi = 0; mi < gr->nmembers; mi++) {
                uint32_t i = gr->members[mi];
                image_pal[i] = pid;
                const uint8_t *im = fb + 16u + 4u * npages + 16u * i;
                uint16_t x = ds_rd16(im + 2), y = ds_rd16(im + 4);
                uint16_t w = ds_rd16(im + 6), h = ds_rd16(im + 8);
                for (uint32_t yy = 0; yy < h; yy++) {
                    for (uint32_t xx = 0; xx < w; xx++) {
                        uint16_t c = ds_rd16(raw + ((size_t)(y + yy) * W + (x + xx)) * 2u);
                        if (c & 0x8000u) {
                            uint8_t idx = 0;
                            for (uint32_t j = 0; j < gr->ncols; j++) {
                                if (gr->cols[j] == c) { idx = (uint8_t)(j + 1u); break; }
                            }
                            uint32_t m = ds_twiddle_index(x + xx, y + yy, W, H);
                            pt4[m >> 1] |= (uint8_t)(idx << ((m & 1u) * 4u));
                        }
                    }
                }
            }
        }

        if (rc == SRDC_OK) {
            snprintf(fpath, sizeof(fpath), "%s/atlas%u.pt4", dir, pn);
            rc = ds_write_file(fpath, pt4, pt4_len);
            if (rc == SRDC_OK) page_fmt[pn] = 1;
        }
        free(pt4);
        for (uint32_t g = 0; g < ngroups; g++) free(groups[g].members);
        free(groups);
        free(img_cols); free(img_ncols); free(on); free(raw);
        if (rc != SRDC_OK) goto done;
    }

    /* Emit palettes.bin (DCPL v1) */
    {
        DsBuf pb = {0};
        ds_buf_append(&pb, "DCPL", 4);
        ds_buf_u16(&pb, 1);
        ds_buf_u16(&pb, npages);
        ds_buf_u16(&pb, nimg);
        ds_buf_u16(&pb, nanim);
        ds_buf_u16(&pb, (uint16_t)pl.count);
        ds_buf_u16(&pb, 0);
        for (uint32_t pn = 0; pn < npages; pn++) ds_buf_u8(&pb, page_fmt[pn]);
        ds_buf_align(&pb, 4);
        for (uint32_t i = 0; i < pl.count; i++) {
            for (uint32_t j = 0; j < 16u; j++) ds_buf_u16(&pb, pl.pals[i].c[j]);
        }
        for (uint32_t i = 0; i < pl.count; i++) {
            uint16_t m = 0;
            for (uint32_t j = 1; j < 16u; j++) {
                if (pl.pals[i].c[j]) m |= (uint16_t)(1u << j);
            }
            ds_buf_u16(&pb, m);
        }
        for (uint32_t i = 0; i < nimg; i++)
            ds_buf_u16(&pb, (image_pal[i] < 0) ? 0xFFFFu : (uint16_t)image_pal[i]);
        for (uint32_t i = 0; i < nanim; i++) ds_buf_u16(&pb, 0xFFFFu);
        for (uint32_t i = 0; i < nimg; i++)
            ds_buf_u8(&pb, (image_pal[i] < 0) ? PAL_DIRECT : PAL_REMAP);
        ds_buf_align(&pb, 4);
        snprintf(fpath, sizeof(fpath), "%s/palettes.bin", dir);
        rc = ds_write_file(fpath, pb.data, pb.len);
        ds_buf_free(&pb);
    }

done:
    free(pl.pals);
    free(image_pal);
    free(page_fmt);
    free(fb);
    return rc;
}

/* ============================================================================
 * 6. Helper for writing ARGB1555 sprite atlases from raw frames (uibg/optart/padart)
 * ============================================================================ */
int ds_write_argb_atlas_and_pal4(const char *out_dir, const DsAtlasFrameIn *frames,
                                 uint32_t num_frames, int single_page, int convert_pal4) {
    int rc = ds_mkdir_p(out_dir);
    if (rc != SRDC_OK) return rc;

    PackItem *items = (PackItem *)calloc(num_frames ? num_frames : 1u, sizeof(PackItem));
    int32_t  *fr_img = (int32_t *)malloc((num_frames ? num_frames : 1u) * sizeof(int32_t));
    uint32_t *img_fr = (uint32_t *)malloc((num_frames ? num_frames : 1u) * sizeof(uint32_t));
    uint8_t  *img_pg = (uint8_t *)calloc(num_frames ? num_frames : 1u, 1);
    uint16_t *img_x  = (uint16_t *)calloc(num_frames ? num_frames : 1u, sizeof(uint16_t));
    uint16_t *img_y  = (uint16_t *)calloc(num_frames ? num_frames : 1u, sizeof(uint16_t));
    if (!items || !fr_img || !img_fr || !img_pg || !img_x || !img_y) {
        free(items); free(fr_img); free(img_fr); free(img_pg); free(img_x); free(img_y);
        return SRDC_ERR_NOMEM;
    }

    uint32_t nimg = 0;
    for (uint32_t i = 0; i < num_frames; i++) {
        if (!frames[i].argb1555 || frames[i].w == 0 || frames[i].h == 0) {
            fr_img[i] = -1;
        } else {
            fr_img[i] = (int32_t)nimg;
            img_fr[nimg] = i;
            items[nimg].idx = nimg;
            items[nimg].w = frames[i].w + 2u * GUTTER;
            items[nimg].h = frames[i].h + 2u * GUTTER;
            nimg++;
        }
    }

    PackResult pr = {0};
    rc = pack_pages(items, nimg, single_page ? 1 : 4, &pr);
    if (rc != SRDC_OK) goto cleanup;

    for (uint32_t pn = 0; pn < pr.count; pn++) {
        uint32_t W = pr.pages[pn].w, H = pr.pages[pn].h;
        uint8_t *argb = (uint8_t *)calloc((size_t)W * (size_t)H * 2u, 1);
        if (!argb) { rc = SRDC_ERR_NOMEM; goto cleanup; }
        for (uint32_t k = 0; k < pr.pages[pn].count; k++) {
            uint32_t ii = pr.pages[pn].pos[k].idx;
            uint16_t x0 = (uint16_t)(pr.pages[pn].pos[k].x + GUTTER);
            uint16_t y0 = (uint16_t)(pr.pages[pn].pos[k].y + GUTTER);
            img_pg[ii] = (uint8_t)pn;
            img_x[ii] = x0;
            img_y[ii] = y0;
            const DsAtlasFrameIn *fr = &frames[img_fr[ii]];
            for (uint32_t y = 0; y < fr->h; y++) {
                for (uint32_t x = 0; x < fr->w; x++) {
                    ds_wr16(argb + ((size_t)(y0 + y) * W + (x0 + x)) * 2u,
                            fr->argb1555[(size_t)y * fr->w + x]);
                }
            }
        }
        char fpath[1024];
        snprintf(fpath, sizeof(fpath), "%s/atlas%u.argb1555", out_dir, pn);
        rc = ds_write_file(fpath, argb, (size_t)W * (size_t)H * 2u);
        free(argb);
        if (rc != SRDC_OK) goto cleanup;
    }

    {
        DsBuf fb = {0};
        ds_buf_append(&fb, "DSPR", 4);
        ds_buf_u16(&fb, 1);
        ds_buf_u16(&fb, (uint16_t)pr.count);
        ds_buf_u16(&fb, (uint16_t)nimg);
        ds_buf_u16(&fb, (uint16_t)num_frames); /* 1 anim per frame */
        ds_buf_u16(&fb, (uint16_t)num_frames);
        ds_buf_u16(&fb, 0);
        for (uint32_t pn = 0; pn < pr.count; pn++) {
            ds_buf_u16(&fb, (uint16_t)pr.pages[pn].w);
            ds_buf_u16(&fb, (uint16_t)pr.pages[pn].h);
        }
        for (uint32_t ii = 0; ii < nimg; ii++) {
            const DsAtlasFrameIn *fr = &frames[img_fr[ii]];
            ds_buf_u8(&fb, img_pg[ii]);
            ds_buf_u8(&fb, 0);
            ds_buf_u16(&fb, img_x[ii]);
            ds_buf_u16(&fb, img_y[ii]);
            ds_buf_u16(&fb, fr->w);
            ds_buf_u16(&fb, fr->h);
            ds_buf_u16(&fb, (uint16_t)fr->ox);
            ds_buf_u16(&fb, (uint16_t)fr->oy);
            ds_buf_u16(&fb, 0);
        }
        for (uint32_t i = 0; i < num_frames; i++) {
            ds_buf_u16(&fb, (uint16_t)i);
            ds_buf_u16(&fb, 1);
            ds_buf_u16(&fb, 0xFFFFu);
            ds_buf_u16(&fb, 0xFFFFu);
            ds_buf_u8(&fb, 0);
            ds_buf_u8(&fb, 0);
            ds_buf_u16(&fb, 0);
        }
        for (uint32_t i = 0; i < num_frames; i++) {
            ds_buf_u16(&fb, (uint16_t)(fr_img[i] & 0xFFFF));
            ds_buf_u16(&fb, frames[i].duration ? frames[i].duration : 1u);
        }
        char fpath[1024];
        snprintf(fpath, sizeof(fpath), "%s/frames.bin", out_dir);
        rc = ds_write_file(fpath, fb.data, fb.len);
        ds_buf_free(&fb);
        if (rc != SRDC_OK) goto cleanup;
    }

    if (convert_pal4) {
        rc = ds_atlas_dir_to_pal4(out_dir);
    }

cleanup:
    pack_result_free(&pr);
    free(items); free(fr_img); free(img_fr); free(img_pg); free(img_x); free(img_y);
    return rc;
}

/* ============================================================================
 * 7. Full ROM sprite discovery & conversion (srdc_convert_sprites)
 * ============================================================================ */
static int ends_with(const char *s, const char *suf) {
    size_t ls = strlen(s), lf = strlen(suf);
    return (ls >= lf && strcmp(s + ls - lf, suf) == 0);
}

static void make_ident(const char *rel_no_ext, const char *member_no_ext, char *out, size_t cap) {
    size_t p = 0;
    for (const char *s = rel_no_ext; *s && p + 2 < cap; s++) {
        if (*s == '/') { out[p++] = '_'; out[p++] = '_'; }
        else out[p++] = *s;
    }
    if (member_no_ext && p + 2 < cap) {
        out[p++] = '_'; out[p++] = '_';
        for (const char *s = member_no_ext; *s && p + 2 < cap; s++) {
            if (*s == '/') { out[p++] = '_'; out[p++] = '_'; }
            else out[p++] = *s;
        }
    }
    out[p] = '\0';
}

static int cmp_str_ptr(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

typedef struct {
    char     ident[256];
    uint8_t  sha1[20];
    uint8_t *data;
    uint32_t size;
    int32_t  canon_idx; /* -1 if canonical itself, else index of canonical */
} BacSource;

static int copy_file_if_exists(const char *src_path, const char *dst_path) {
    uint8_t *buf = NULL;
    uint32_t len = 0;
    int rc = ds_read_file(src_path, &buf, &len);
    if (rc == SRDC_ERR_IO) return SRDC_OK; /* file not present */
    if (rc != SRDC_OK) return rc;
    rc = ds_write_file(dst_path, buf, len);
    free(buf);
    return rc;
}

static int copy_bac_dir(const char *src_dir, const char *dst_dir) {
    int rc = ds_mkdir_p(dst_dir);
    if (rc != SRDC_OK) return rc;
    static const char *const kFiles[] = {
        "frames.bin", "palettes.bin",
        "atlas0.pt4", "atlas1.pt4", "atlas2.pt4", "atlas3.pt4",
        "atlas0.argb1555", "atlas1.argb1555", "atlas2.argb1555", "atlas3.argb1555"
    };
    for (size_t i = 0; i < sizeof(kFiles) / sizeof(kFiles[0]); i++) {
        char sp[1024], dp[1024];
        ds_path_join(sp, sizeof(sp), src_dir, kFiles[i]);
        ds_path_join(dp, sizeof(dp), dst_dir, kFiles[i]);
        rc = copy_file_if_exists(sp, dp);
        if (rc != SRDC_OK) return rc;
    }
    return SRDC_OK;
}

int srdc_convert_sprites(const SrdcNdsRom *rom, const char *out_dir,
                         int write_argb_for_pal4,
                         uint32_t *out_unique, uint32_t *out_total,
                         SrdcProgressFn cb, void *userdata) {
    if (!rom || !out_dir) return SRDC_ERR_ARG;

    uint32_t nfiles = srdc_nds_file_count(rom);
    const char **loose_bacs = (const char **)malloc((nfiles ? nfiles : 1u) * sizeof(char *));
    const char **narcs      = (const char **)malloc((nfiles ? nfiles : 1u) * sizeof(char *));
    if (!loose_bacs || !narcs) { free(loose_bacs); free(narcs); return SRDC_ERR_NOMEM; }

    uint32_t nloose = 0, nnarcs = 0;
    for (uint32_t i = 0; i < nfiles; i++) {
        SrdcNdsFileEntry e;
        if (srdc_nds_get_file_entry(rom, i, &e) == SRDC_OK) {
            if (ends_with(e.path, ".bac"))       loose_bacs[nloose++] = e.path;
            else if (ends_with(e.path, ".narc")) narcs[nnarcs++] = e.path;
        }
    }
    qsort(loose_bacs, nloose, sizeof(char *), cmp_str_ptr);
    qsort(narcs, nnarcs, sizeof(char *), cmp_str_ptr);

    BacSource *srcs = NULL;
    uint32_t nsrcs = 0, cap_srcs = 0;
    int rc = SRDC_OK;

    /* 1. Loose .bac files */
    for (uint32_t i = 0; i < nloose; i++) {
        uint8_t *raw = NULL;
        uint32_t raw_len = 0;
        rc = srdc_nds_read_file(rom, loose_bacs[i], &raw, &raw_len);
        if (rc != SRDC_OK) goto cleanup;

        if (nsrcs == cap_srcs) {
            uint32_t nc = cap_srcs ? cap_srcs * 2u : 128u;
            BacSource *ns = (BacSource *)realloc(srcs, (size_t)nc * sizeof(BacSource));
            if (!ns) { free(raw); rc = SRDC_ERR_NOMEM; goto cleanup; }
            srcs = ns; cap_srcs = nc;
        }
        BacSource *s = &srcs[nsrcs];
        memset(s, 0, sizeof(*s));
        char tmp[256];
        size_t lp = strlen(loose_bacs[i]);
        if (lp >= 4 && lp - 4 < sizeof(tmp)) {
            memcpy(tmp, loose_bacs[i], lp - 4);
            tmp[lp - 4] = '\0';
        } else {
            tmp[0] = '\0';
        }
        make_ident(tmp, NULL, s->ident, sizeof(s->ident));

        SrdcSha1 sha;
        srdc_sha1_init(&sha);
        srdc_sha1_update(&sha, raw, raw_len);
        srdc_sha1_final(&sha, s->sha1);

        s->canon_idx = -1;
        for (uint32_t k = 0; k < nsrcs; k++) {
            if (srcs[k].canon_idx < 0 && memcmp(srcs[k].sha1, s->sha1, 20) == 0) {
                s->canon_idx = (int32_t)k;
                break;
            }
        }
        if (s->canon_idx < 0) { s->data = raw; s->size = raw_len; }
        else { free(raw); }
        nsrcs++;
    }

    /* 2. NARC-embedded .bac members */
    for (uint32_t i = 0; i < nnarcs; i++) {
        DsNarc narc;
        if (ds_narc_open_rom(rom, narcs[i], 1, &narc) != SRDC_OK) continue;
        char nrel[256];
        size_t nl = strlen(narcs[i]);
        if (nl >= 5 && nl - 5 < sizeof(nrel)) {
            memcpy(nrel, narcs[i], nl - 5);
            nrel[nl - 5] = '\0';
        } else {
            nrel[0] = '\0';
        }
        for (uint32_t j = 0; j < narc.count; j++) {
            const char *mname = narc.entries[j].name;
            const uint8_t *mdata = narc.buf + narc.entries[j].offset;
            uint32_t msize = narc.entries[j].size;
            int is_bac_name = ends_with(mname, ".bac");
            uint8_t *dec = NULL;
            uint32_t dec_len = 0;
            const uint8_t *use_ptr = mdata;
            uint32_t use_len = msize;
            if (is_bac_name && !(msize >= 4 && memcmp(mdata, "BAC\n", 4) == 0)) {
                if (ds_maybe_decompress(mdata, msize, &dec, &dec_len) == SRDC_OK) {
                    use_ptr = dec;
                    use_len = dec_len;
                }
            }
            if ((use_len >= 4 && memcmp(use_ptr, "BAC\n", 4) == 0) || is_bac_name) {
                if (nsrcs == cap_srcs) {
                    uint32_t nc = cap_srcs ? cap_srcs * 2u : 256u;
                    BacSource *ns = (BacSource *)realloc(srcs, (size_t)nc * sizeof(BacSource));
                    if (!ns) { free(dec); ds_narc_free(&narc); rc = SRDC_ERR_NOMEM; goto cleanup; }
                    srcs = ns; cap_srcs = nc;
                }
                BacSource *s = &srcs[nsrcs];
                memset(s, 0, sizeof(*s));
                char mbase[256];
                size_t ml = strlen(mname);
                if (ml >= 4 && ml - 4 < sizeof(mbase)) {
                    memcpy(mbase, mname, ml - 4);
                    mbase[ml - 4] = '\0';
                } else {
                    snprintf(mbase, sizeof(mbase), "%s", mname);
                }
                make_ident(nrel, mbase, s->ident, sizeof(s->ident));

                SrdcSha1 sha;
                srdc_sha1_init(&sha);
                srdc_sha1_update(&sha, use_ptr, use_len);
                srdc_sha1_final(&sha, s->sha1);

                s->canon_idx = -1;
                for (uint32_t k = 0; k < nsrcs; k++) {
                    if (srcs[k].canon_idx < 0 && memcmp(srcs[k].sha1, s->sha1, 20) == 0) {
                        s->canon_idx = (int32_t)k;
                        break;
                    }
                }
                if (s->canon_idx < 0) {
                    if (dec) {
                        s->data = dec; s->size = dec_len;
                        dec = NULL;
                    } else {
                        s->data = (uint8_t *)malloc(use_len ? use_len : 1u);
                        if (!s->data) { ds_narc_free(&narc); rc = SRDC_ERR_NOMEM; goto cleanup; }
                        memcpy(s->data, use_ptr, use_len);
                        s->size = use_len;
                    }
                }
                nsrcs++;
            }
            free(dec);
        }
        ds_narc_free(&narc);
    }

    uint32_t nunique = 0;
    for (uint32_t i = 0; i < nsrcs; i++) if (srcs[i].canon_idx < 0) nunique++;

    /* Convert all canonical BACs */
    uint32_t done_u = 0;
    for (uint32_t i = 0; i < nsrcs; i++) {
        if (srcs[i].canon_idx >= 0) continue;
        if (cb && cb("sprites", done_u, nunique, srcs[i].ident, userdata) != 0) {
            rc = SRDC_ERR_CANCELLED;
            goto cleanup;
        }
        char bdir[1024];
        snprintf(bdir, sizeof(bdir), "%s/sprites/bac/%s", out_dir, srcs[i].ident);
        rc = ds_bac_convert_mem(srcs[i].data, srcs[i].size, srcs[i].ident, bdir, 1,
                                write_argb_for_pal4, NULL);
        if (rc != SRDC_OK) goto cleanup;
        done_u++;
    }

    /* Copy duplicates */
    for (uint32_t i = 0; i < nsrcs; i++) {
        if (srcs[i].canon_idx < 0) continue;
        if (strcmp(srcs[i].ident, srcs[srcs[i].canon_idx].ident) == 0) continue;
        char sdir[1024], ddir[1024];
        snprintf(sdir, sizeof(sdir), "%s/sprites/bac/%s", out_dir, srcs[srcs[i].canon_idx].ident);
        snprintf(ddir, sizeof(ddir), "%s/sprites/bac/%s", out_dir, srcs[i].ident);
        rc = copy_bac_dir(sdir, ddir);
        if (rc != SRDC_OK) goto cleanup;
    }

    if (cb) cb("sprites", nunique, nunique, "done", userdata);
    if (out_unique) *out_unique = nunique;
    if (out_total)  *out_total  = nsrcs;

cleanup:
    for (uint32_t i = 0; i < nsrcs; i++) free(srcs[i].data);
    free(srcs);
    free(loose_bacs);
    free(narcs);
    return rc;
}
