/* Pure-C11 Sonic Rush 3D model & animation converter.
 * Exact port of:
 *   - tools/dreamcast/models/nsbmd2dc.py (DCM1 v2, DCA1 v1 joint/vis, full ROM batch)
 *   - dreamcast/game/boss/tools/bossdata.py (write_zone5_models, write_boss_palette_models, BPL1)
 *   - dreamcast/game/special/tools/spdata.py (convert_models -> special/models/) */
#include "g3d_conv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DCM_VERSION 2
#define DCA_VERSION 1
#define DCM_HEADER_SIZE 148u

enum {
    PAL_JOINT    = 0,
    PAL_MIX      = 1,
    PAL_BB       = 2,
    PAL_BBY      = 3,
    PAL_IDENTITY = 4
};

enum {
    TEX_ARGB1555 = 0,
    TEX_RGB565   = 1,
    TEX_ARGB4444 = 2
};

enum {
    MF_REPEAT_S    = 0x001,
    MF_REPEAT_T    = 0x002,
    MF_FLIP_S      = 0x004,
    MF_FLIP_T      = 0x008,
    MF_TRANSLUCENT = 0x010,
    MF_VTXCOLOR    = 0x020,
    MF_ENVMAP      = 0x040,
    MF_WIREFRAME   = 0x080,
    MF_CULL_BACK   = 0x100,
    MF_CULL_FRONT  = 0x200,
    MF_TEXMTX      = 0x400,
    MF_DECAL       = 0x800
};

static void buf_f32(DsBuf *b, float f) {
    uint32_t u = 0;
    memcpy(&u, &f, 4);
    ds_buf_u32(b, u);
}

static void wr32_at(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void wr16_at(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void wrf32_at(uint8_t *p, float f) {
    uint32_t u = 0;
    memcpy(&u, &f, 4);
    wr32_at(p, u);
}

static void buf_name16(DsBuf *b, const char *s) {
    uint8_t tmp[16];
    memset(tmp, 0, sizeof(tmp));
    if (s) {
        size_t l = strlen(s);
        if (l > 15u) l = 15u;
        memcpy(tmp, s, l);
    }
    ds_buf_append(b, tmp, 16);
}

/* ============================================================================
 * Symbolic SBC execution (port of nsbmd2dc.py:run_sbc)
 * ============================================================================ */
enum {
    SYM_ROOT = 0,
    SYM_J,
    SYM_MIX,
    SYM_BB,
    SYM_BBY,
    SYM_PS,
    SYM_PSI
};

typedef struct {
    uint16_t j;
    uint16_t node;
    float    w;
} MixItem;

typedef struct {
    uint8_t  kind;
    uint16_t val; /* node id for SYM_J; inner sym index for BB/BBY/PS/PSI */
    uint8_t  nmix;
    MixItem  mix[32];
} SymMtx;

typedef struct {
    SymMtx  *items;
    uint32_t n;
    uint32_t cap;
} SymArena;

static int32_t sym_push(SymArena *a, const SymMtx *m) {
    if (a->n == a->cap) {
        uint32_t nc = a->cap ? a->cap * 2u : 64u;
        SymMtx *ni = (SymMtx *)realloc(a->items, nc * sizeof(SymMtx));
        if (!ni) return -1;
        a->items = ni;
        a->cap = nc;
    }
    a->items[a->n] = *m;
    return (int32_t)(a->n++);
}

#define SBC_MAX_STACK 64

typedef struct {
    uint16_t vis_node;
    uint8_t  vis_default;
    uint16_t material;
    uint16_t shape;
    int32_t  cur;
    int32_t  stack[SBC_MAX_STACK];
} SbcDraw;

typedef struct {
    int16_t  *parent;
    uint8_t  *ssc;
    uint16_t *order;
    uint32_t  norder;
    SbcDraw  *draws;
    uint32_t  ndraws;
    SymArena  arena;
} SbcResult;

static void sbc_result_free(SbcResult *r) {
    free(r->parent);
    free(r->ssc);
    free(r->order);
    free(r->draws);
    free(r->arena.items);
    memset(r, 0, sizeof(*r));
}

static int run_sbc(const G3dModel *model, SbcResult *out) {
    memset(out, 0, sizeof(*out));
    uint32_t nn = model->num_node;
    out->parent = (int16_t *)malloc((nn ? nn : 1u) * sizeof(int16_t));
    out->ssc    = (uint8_t *)calloc(nn ? nn : 1u, 1u);
    out->order  = (uint16_t *)malloc((nn ? nn : 1u) * sizeof(uint16_t));
    uint8_t *has_parent = (uint8_t *)calloc(nn ? nn : 1u, 1u);
    if (!out->parent || !out->ssc || !out->order || !has_parent) {
        free(has_parent);
        sbc_result_free(out);
        return SRDC_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < nn; i++) out->parent[i] = -1;

    SymMtx root = {0};
    root.kind = SYM_ROOT;
    int32_t cur = sym_push(&out->arena, &root);
    if (cur < 0) { free(has_parent); sbc_result_free(out); return SRDC_ERR_NOMEM; }

    int32_t stack[SBC_MAX_STACK];
    for (int i = 0; i < SBC_MAX_STACK; i++) stack[i] = -1;

    uint16_t vis_node = 0xFFFFu;
    uint8_t vis_def = 1;
    uint16_t mat = 0;
    uint32_t dcap = 0;

    for (uint32_t si = 0; si < model->nsbc; si++) {
        const G3dSbcOp *op = &model->sbc[si];
        if (op->op == 6) { /* NODEDESC */
            uint8_t node = op->a[0], flags = op->a[2];
            if (op->has_src) {
                if (op->src >= SBC_MAX_STACK || stack[op->src] < 0) {
                    free(has_parent); sbc_result_free(out); return SRDC_ERR_FORMAT;
                }
                cur = stack[op->src];
            }
            int16_t p;
            if (out->arena.items[cur].kind == SYM_ROOT) p = -1;
            else if (out->arena.items[cur].kind == SYM_J) p = (int16_t)out->arena.items[cur].val;
            else { free(has_parent); sbc_result_free(out); return SRDC_ERR_FORMAT; }

            if (node < nn && !has_parent[node]) {
                has_parent[node] = 1;
                out->parent[node] = p;
                out->ssc[node] = flags;
                out->order[out->norder++] = node;
            }
            SymMtx jm = {0};
            jm.kind = SYM_J;
            jm.val = node;
            cur = sym_push(&out->arena, &jm);
            if (cur < 0) { free(has_parent); sbc_result_free(out); return SRDC_ERR_NOMEM; }
            if (op->has_dst && op->dst < SBC_MAX_STACK) stack[op->dst] = cur;
        } else if (op->op == 3) { /* MTX */
            uint8_t slot = op->a[0];
            if (slot >= SBC_MAX_STACK || stack[slot] < 0) {
                free(has_parent); sbc_result_free(out); return SRDC_ERR_FORMAT;
            }
            cur = stack[slot];
        } else if (op->op == 9) { /* NODEMIX */
            SymMtx mm = {0};
            mm.kind = SYM_MIX;
            mm.nmix = op->mix_num;
            for (uint32_t i = 0; i < op->mix_num && i < 32u; i++) {
                uint8_t src = op->mix[i].src;
                if (src >= SBC_MAX_STACK || stack[src] < 0 ||
                    out->arena.items[stack[src]].kind != SYM_J) {
                    free(has_parent); sbc_result_free(out); return SRDC_ERR_FORMAT;
                }
                mm.mix[i].j    = out->arena.items[stack[src]].val;
                mm.mix[i].node = op->mix[i].node;
                mm.mix[i].w    = (float)((double)op->mix[i].ratio / 256.0);
            }
            cur = sym_push(&out->arena, &mm);
            if (cur < 0) { free(has_parent); sbc_result_free(out); return SRDC_ERR_NOMEM; }
            if (op->dst < SBC_MAX_STACK) stack[op->dst] = cur;
        } else if (op->op == 7 || op->op == 8) { /* BB / BBY */
            if (op->has_src) {
                if (op->src >= SBC_MAX_STACK || stack[op->src] < 0) {
                    free(has_parent); sbc_result_free(out); return SRDC_ERR_FORMAT;
                }
                cur = stack[op->src];
            }
            SymMtx bm = {0};
            bm.kind = (op->op == 7) ? SYM_BB : SYM_BBY;
            bm.val = (uint16_t)cur;
            cur = sym_push(&out->arena, &bm);
            if (cur < 0) { free(has_parent); sbc_result_free(out); return SRDC_ERR_NOMEM; }
            if (op->has_dst && op->dst < SBC_MAX_STACK) stack[op->dst] = cur;
        } else if (op->op == 11) { /* POSSCALE */
            if (op->opt == 0x20u) {
                if (out->arena.items[cur].kind == SYM_PS) {
                    cur = (int32_t)out->arena.items[cur].val;
                } else {
                    SymMtx pm = {0};
                    pm.kind = SYM_PSI;
                    pm.val = (uint16_t)cur;
                    cur = sym_push(&out->arena, &pm);
                    if (cur < 0) { free(has_parent); sbc_result_free(out); return SRDC_ERR_NOMEM; }
                }
            } else {
                SymMtx pm = {0};
                pm.kind = SYM_PS;
                pm.val = (uint16_t)cur;
                cur = sym_push(&out->arena, &pm);
                if (cur < 0) { free(has_parent); sbc_result_free(out); return SRDC_ERR_NOMEM; }
            }
        } else if (op->op == 2) { /* NODE */
            vis_node = op->a[0];
            vis_def  = (uint8_t)(op->a[1] & 1u);
        } else if (op->op == 4) { /* MAT */
            mat = op->a[0];
        } else if (op->op == 5) { /* SHP */
            if (out->ndraws == dcap) {
                uint32_t nc = dcap ? dcap * 2u : 16u;
                SbcDraw *nd = (SbcDraw *)realloc(out->draws, nc * sizeof(SbcDraw));
                if (!nd) { free(has_parent); sbc_result_free(out); return SRDC_ERR_NOMEM; }
                out->draws = nd;
                dcap = nc;
            }
            SbcDraw *dr = &out->draws[out->ndraws++];
            dr->vis_node    = vis_node;
            dr->vis_default = vis_def;
            dr->material    = mat;
            dr->shape       = op->a[0];
            dr->cur         = cur;
            memcpy(dr->stack, stack, sizeof(stack));
        }
    }

    for (uint32_t i = 0; i < nn; i++) {
        if (!has_parent[i]) {
            out->parent[i] = -1;
            out->order[out->norder++] = (uint16_t)i;
        }
    }
    free(has_parent);
    return SRDC_OK;
}

/* ============================================================================
 * Texture PVR16 encoding & material UV affine
 * ============================================================================ */
static int to_pvr16(const uint8_t *rgba, uint32_t npix,
                    uint16_t *out_fmt, uint16_t *out_flags,
                    uint8_t **out_data, uint32_t *out_len) {
    int all_0_255 = 1;
    int any_lt128 = 0;
    int any_mid   = 0;
    for (uint32_t i = 0; i < npix; i++) {
        uint8_t a = rgba[4u * i + 3u];
        if (a != 0u && a != 255u) all_0_255 = 0;
        if (a < 128u) any_lt128 = 1;
        if (a > 0u && a < 255u) any_mid = 1;
    }
    uint32_t blen = npix * 2u;
    uint8_t *data = (uint8_t *)malloc(blen ? blen : 1u);
    if (!data) return SRDC_ERR_NOMEM;

    if (all_0_255) {
        *out_fmt = TEX_ARGB1555;
        for (uint32_t i = 0; i < npix; i++) {
            uint16_t r = rgba[4u * i + 0u];
            uint16_t g = rgba[4u * i + 1u];
            uint16_t b = rgba[4u * i + 2u];
            uint16_t a = rgba[4u * i + 3u];
            uint16_t v = (uint16_t)(((a >= 128u ? 1u : 0u) << 15) | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
            wr16_at(data + 2u * i, v);
        }
    } else {
        *out_fmt = TEX_ARGB4444;
        for (uint32_t i = 0; i < npix; i++) {
            uint16_t r = rgba[4u * i + 0u];
            uint16_t g = rgba[4u * i + 1u];
            uint16_t b = rgba[4u * i + 2u];
            uint16_t a = rgba[4u * i + 3u];
            uint16_t v = (uint16_t)(((a >> 4) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4));
            wr16_at(data + 2u * i, v);
        }
    }
    *out_flags = (uint16_t)((any_lt128 ? 1u : 0u) | (any_mid ? 2u : 0u));
    *out_data = data;
    *out_len = blen;
    return SRDC_OK;
}

static void material_uv_affine(const G3dMaterial *mat, const G3dTex *tex, double out[4]) {
    if (!(mat->flag & 1u) || (mat->tex_param >> 30) != 1u || !tex) {
        out[0] = 1.0; out[1] = 1.0; out[2] = 0.0; out[3] = 0.0;
        return;
    }
    double ss = (double)mat->srt_scale[0];
    double st = (double)mat->srt_scale[1];
    double ts = (double)mat->srt_trans[0];
    double tt = (double)mat->srt_trans[1];
    double ow = (double)(mat->orig_w ? mat->orig_w : tex->width);
    double oh = (double)(mat->orig_h ? mat->orig_h : tex->height);
    double a = ss / 4096.0;
    double d = st / 4096.0;
    double e = -(ss / 4096.0) * (ts / 4096.0) * ow / (double)tex->width;
    double f = -(st / 4096.0) * (tt / 4096.0) * oh / (double)tex->height;
    if (mat->mag[0] != 4096) {
        a *= (double)mat->mag[0] / 4096.0;
        e *= (double)mat->mag[0] / 4096.0;
    }
    if (mat->mag[1] != 4096) {
        d *= (double)mat->mag[1] / 4096.0;
        f *= (double)mat->mag[1] / 4096.0;
    }
    out[0] = a; out[1] = d; out[2] = e; out[3] = f;
}

static void prim_polygons(uint8_t ptype, uint32_t nverts, uint32_t *out_tri, uint32_t *out_quad) {
    if (ptype == 0)      { *out_tri = nverts / 3u; *out_quad = 0; }
    else if (ptype == 1) { *out_tri = 0; *out_quad = nverts / 4u; }
    else if (ptype == 2) { *out_tri = (nverts >= 2u) ? (nverts - 2u) : 0u; *out_quad = 0; }
    else                 { *out_tri = 0; *out_quad = (nverts >= 2u) ? ((nverts - 2u) / 2u) : 0u; }
}

/* ============================================================================
 * Model conversion & DCM1 v2 serialization
 * ============================================================================ */
typedef struct {
    uint8_t  kind;
    uint16_t idx;  /* joint id for PAL_JOINT, inner pal index for BB/BBY, 0 for IDENTITY/MIX */
    uint8_t  nmix;
    MixItem  mix[32];
} DcmPalEnt;

typedef struct {
    char     name[17];
    char     palette[17];
    uint16_t w, h;
    uint16_t orig_w, orig_h;
    uint16_t format;
    uint16_t flags;
    uint8_t *data;
    uint32_t data_len;
} DcmTexEnt;

typedef struct {
    char     name[17];
    uint16_t texture;
    uint16_t flags;
    uint8_t  alpha;
    uint8_t  light_mask;
    uint8_t  poly_mode;
    uint8_t  poly_id;
    uint32_t diffuse, ambient, specular, emission;
    float    uv[4];
    /* matx */
    uint8_t  srt_flags;
    uint8_t  texgen;
    uint16_t orig_w, orig_h, base_w, base_h;
    int32_t  scale[2], trans[2], mag[2];
} DcmMatEnt;

typedef struct {
    uint16_t vis_node;
    uint8_t  vis_default;
    uint16_t material;
    uint16_t shape;
    uint32_t first_strip;
    uint32_t num_strips;
} DcmDrawEnt;

typedef struct {
    uint32_t first;
    uint16_t count;
    uint16_t prim;
} DcmStripEnt;

typedef struct {
    float    p[3];
    float    uv[2];
    int16_t  n[3];
    uint8_t  pal;
    uint8_t  fl;
    uint32_t col;
} DcmVtxEnt;

typedef struct {
    DcmPalEnt *items;
    uint32_t   n;
    uint32_t   cap;
} PalList;

static int pal_eq(const DcmPalEnt *a, const DcmPalEnt *b) {
    if (a->kind != b->kind) return 0;
    if (a->kind == PAL_MIX) {
        if (a->nmix != b->nmix) return 0;
        for (uint8_t i = 0; i < a->nmix; i++) {
            if (a->mix[i].j != b->mix[i].j || a->mix[i].node != b->mix[i].node ||
                a->mix[i].w != b->mix[i].w) return 0;
        }
        return 1;
    }
    return a->idx == b->idx;
}

static int pal_of_sym(const SymArena *arena, int32_t sym_idx,
                      double pos_scale, double inv_pos_scale,
                      PalList *pl, uint32_t *out_idx, double *out_ps) {
    double ps = 1.0;
    while (arena->items[sym_idx].kind == SYM_PS || arena->items[sym_idx].kind == SYM_PSI) {
        ps *= (arena->items[sym_idx].kind == SYM_PS) ? pos_scale : inv_pos_scale;
        sym_idx = (int32_t)arena->items[sym_idx].val;
    }
    const SymMtx *s = &arena->items[sym_idx];
    DcmPalEnt ent;
    memset(&ent, 0, sizeof(ent));
    if (s->kind == SYM_ROOT) {
        ent.kind = PAL_IDENTITY;
        ent.idx = 0;
    } else if (s->kind == SYM_J) {
        ent.kind = PAL_JOINT;
        ent.idx = s->val;
    } else if (s->kind == SYM_MIX) {
        ent.kind = PAL_MIX;
        ent.nmix = s->nmix;
        memcpy(ent.mix, s->mix, s->nmix * sizeof(MixItem));
    } else if (s->kind == SYM_BB || s->kind == SYM_BBY) {
        uint32_t inner = 0;
        double ips = 1.0;
        int rc = pal_of_sym(arena, (int32_t)s->val, pos_scale, inv_pos_scale, pl, &inner, &ips);
        if (rc != SRDC_OK) return rc;
        if (ips != 1.0) return SRDC_ERR_FORMAT;
        ent.kind = (s->kind == SYM_BB) ? PAL_BB : PAL_BBY;
        ent.idx = (uint16_t)inner;
    } else {
        return SRDC_ERR_FORMAT;
    }
    for (uint32_t i = 0; i < pl->n; i++) {
        if (pal_eq(&pl->items[i], &ent)) {
            *out_idx = i;
            *out_ps = ps;
            return SRDC_OK;
        }
    }
    if (pl->n == pl->cap) {
        uint32_t nc = pl->cap ? pl->cap * 2u : 32u;
        DcmPalEnt *ni = (DcmPalEnt *)realloc(pl->items, nc * sizeof(DcmPalEnt));
        if (!ni) return SRDC_ERR_NOMEM;
        pl->items = ni;
        pl->cap = nc;
    }
    pl->items[pl->n] = ent;
    *out_idx = pl->n++;
    *out_ps = ps;
    return SRDC_OK;
}

typedef struct {
    DcmTexEnt *items;
    uint32_t   n;
    uint32_t   cap;
} TexList;

static void tex_list_free(TexList *tl) {
    for (uint32_t i = 0; i < tl->n; i++) free(tl->items[i].data);
    free(tl->items);
    memset(tl, 0, sizeof(*tl));
}

static int tex_of_pair(const G3dTexBlk *tb, const char *tname, const char *pname,
                       TexList *tl, int32_t *out_idx, const G3dTex **out_tex) {
    *out_idx = -1;
    *out_tex = NULL;
    if (!tb || !tname || !tname[0]) return SRDC_OK;
    const G3dTex *t = g3d_find_tex(tb, tname);
    if (!t) return SRDC_OK;
    const char *pn = pname ? pname : "";
    for (uint32_t i = 0; i < tl->n; i++) {
        if (strcmp(tl->items[i].name, tname) == 0 && strcmp(tl->items[i].palette, pn) == 0) {
            *out_idx = (int32_t)i;
            *out_tex = t;
            return SRDC_OK;
        }
    }
    uint32_t pal_off = 0;
    if (t->format != 7) {
        const G3dPal *pl = g3d_find_pal(tb, pn);
        if (pl) pal_off = pl->offset;
    }
    uint8_t *rgba = NULL;
    int rc = g3d_decode_texture(t, tb->palette_data, tb->palette_size, pal_off, &rgba);
    if (rc != SRDC_OK) return rc;
    uint16_t fmt = 0, tflags = 0;
    uint8_t *pdata = NULL;
    uint32_t plen = 0;
    rc = to_pvr16(rgba, (uint32_t)t->width * (uint32_t)t->height, &fmt, &tflags, &pdata, &plen);
    free(rgba);
    if (rc != SRDC_OK) return rc;

    if (tl->n == tl->cap) {
        uint32_t nc = tl->cap ? tl->cap * 2u : 16u;
        DcmTexEnt *ni = (DcmTexEnt *)realloc(tl->items, nc * sizeof(DcmTexEnt));
        if (!ni) { free(pdata); return SRDC_ERR_NOMEM; }
        tl->items = ni;
        tl->cap = nc;
    }
    DcmTexEnt *te = &tl->items[tl->n];
    memset(te, 0, sizeof(*te));
    snprintf(te->name, sizeof(te->name), "%s", tname);
    snprintf(te->palette, sizeof(te->palette), "%s", pn);
    te->w = t->width;
    te->h = t->height;
    te->orig_w = t->orig_w;
    te->orig_h = t->orig_h;
    te->format = fmt;
    te->flags = tflags;
    te->data = pdata;
    te->data_len = plen;
    *out_idx = (int32_t)(tl->n++);
    *out_tex = t;
    return SRDC_OK;
}

static int convert_model_to_dcm(const G3dModel *model, const G3dTexBlk *tb,
                                const G3dTexPalPair *extra_pairs, uint32_t npairs,
                                DsBuf *out_dcm, TexList *out_texlist_opt) {
    SbcResult sb;
    int rc = run_sbc(model, &sb);
    if (rc != SRDC_OK) return rc;

    double pos_scale     = (double)model->pos_scale / 4096.0;
    double inv_pos_scale = (double)model->inv_pos_scale / 4096.0;

    PalList pal = {0};
    TexList texs = {0};
    DcmMatEnt *mats = NULL;
    const G3dTex **mat_tex = NULL;
    DcmVtxEnt *verts = NULL;
    uint32_t nverts = 0, vcap = 0;
    DcmStripEnt *strips = NULL;
    uint32_t nstrips = 0, scap = 0;
    DcmDrawEnt *draws = NULL;
    uint32_t ndraws = 0;
    uint8_t *shape_seen = NULL;
    uint32_t *tex_hdr_pos = NULL;

    mats = (DcmMatEnt *)calloc(model->nmats ? model->nmats : 1u, sizeof(DcmMatEnt));
    mat_tex = (const G3dTex **)calloc(model->nmats ? model->nmats : 1u, sizeof(const G3dTex *));
    draws = (DcmDrawEnt *)calloc(sb.ndraws ? sb.ndraws : 1u, sizeof(DcmDrawEnt));
    shape_seen = (uint8_t *)calloc(model->nshapes ? model->nshapes : 1u, 1u);
    if (!mats || !mat_tex || !draws || !shape_seen) { rc = SRDC_ERR_NOMEM; goto cleanup; }

    /* Materials */
    for (uint32_t mi = 0; mi < model->nmats; mi++) {
        const G3dMaterial *m = &model->mats[mi];
        int32_t ti = -1;
        const G3dTex *t = NULL;
        rc = tex_of_pair(tb, m->texture, m->palette, &texs, &ti, &t);
        if (rc != SRDC_OK) goto cleanup;
        mat_tex[mi] = t;

        uint32_t pa = m->poly_attr;
        uint32_t tp = m->tex_param | (t ? t->param : 0u);
        uint16_t flags = 0;
        if (tp & (1u << 16)) flags |= MF_REPEAT_S;
        if (tp & (1u << 17)) flags |= MF_REPEAT_T;
        if (tp & (1u << 18)) flags |= MF_FLIP_S;
        if (tp & (1u << 19)) flags |= MF_FLIP_T;
        uint8_t alpha = (uint8_t)((pa >> 16) & 31u);
        if (alpha == 0u) flags |= MF_WIREFRAME;
        else if (alpha < 31u) flags |= MF_TRANSLUCENT;
        if (t && (t->format == 1 || t->format == 6)) flags |= MF_TRANSLUCENT;
        if (m->flag & 0x100u) flags |= MF_VTXCOLOR;
        if ((m->tex_param >> 30) == 2u) flags |= MF_ENVMAP;
        if (!(pa & 0x40u)) flags |= MF_CULL_BACK;
        if (!(pa & 0x80u)) flags |= MF_CULL_FRONT;
        if (((pa >> 4) & 3u) == 1u) flags |= MF_DECAL;

        double uv[4];
        material_uv_affine(m, t, uv);
        if (uv[0] != 1.0 || uv[1] != 1.0 || uv[2] != 0.0 || uv[3] != 0.0) flags |= MF_TEXMTX;

        uint8_t srt_flags = 0;
        if (m->flag & 1u) {
            srt_flags = (uint8_t)(8u | ((m->flag & 2u) ? 1u : 0u) |
                                  ((m->flag & 4u) ? 2u : 0u) | ((m->flag & 8u) ? 4u : 0u));
        }

        DcmMatEnt *mo = &mats[mi];
        snprintf(mo->name, sizeof(mo->name), "%s", m->name);
        mo->texture    = (ti < 0) ? 0xFFFFu : (uint16_t)ti;
        mo->flags      = flags;
        mo->alpha      = alpha;
        mo->light_mask = (uint8_t)(pa & 0xFu);
        mo->poly_mode  = (uint8_t)((pa >> 4) & 3u);
        mo->poly_id    = (uint8_t)((pa >> 24) & 63u);
        mo->diffuse    = g3d_rgb555_argb((uint16_t)(m->diff_amb & 0x7FFFu), 255);
        mo->ambient    = g3d_rgb555_argb((uint16_t)((m->diff_amb >> 16) & 0x7FFFu), 255);
        mo->specular   = g3d_rgb555_argb((uint16_t)(m->spec_emi & 0x7FFFu), 255);
        mo->emission   = g3d_rgb555_argb((uint16_t)((m->spec_emi >> 16) & 0x7FFFu), 255);
        mo->uv[0] = (float)uv[0]; mo->uv[1] = (float)uv[1];
        mo->uv[2] = (float)uv[2]; mo->uv[3] = (float)uv[3];
        mo->srt_flags = srt_flags;
        mo->texgen    = (uint8_t)(m->tex_param >> 30);
        mo->orig_w    = m->orig_w;
        mo->orig_h    = m->orig_h;
        mo->base_w    = t ? t->width : 0u;
        mo->base_h    = t ? t->height : 0u;
        mo->scale[0]  = m->srt_scale[0]; mo->scale[1] = m->srt_scale[1];
        mo->trans[0]  = m->srt_trans[0]; mo->trans[1] = m->srt_trans[1];
        mo->mag[0]    = m->mag[0];       mo->mag[1]   = m->mag[1];
    }

    /* Extra pattern textures */
    for (uint32_t pi = 0; pi < npairs; pi++) {
        int32_t dummy_i = -1;
        const G3dTex *dummy_t = NULL;
        rc = tex_of_pair(tb, extra_pairs[pi].tex, extra_pairs[pi].pal, &texs, &dummy_i, &dummy_t);
        if (rc != SRDC_OK) goto cleanup;
    }

    /* Geometry */
    uint32_t cnt_vtx = 0, cnt_tri = 0, cnt_quad = 0, cnt_pvr_tri = 0;

    for (uint32_t di = 0; di < sb.ndraws; di++) {
        const SbcDraw *dr = &sb.draws[di];
        if (dr->shape >= model->nshapes) { rc = SRDC_ERR_FORMAT; goto cleanup; }
        const G3dShape *shp = &model->shapes[dr->shape];
        G3dDlPrim *prims = NULL;
        uint32_t nprims = 0;
        rc = g3d_decode_dl(shp->dl, shp->dl_len, -1, &prims, &nprims);
        if (rc != SRDC_OK) goto cleanup;

        const G3dTex *t = (dr->material < model->nmats) ? mat_tex[dr->material] : NULL;
        double tw = t ? (double)t->width : 1.0;
        double th = t ? (double)t->height : 1.0;

        uint32_t init_pal = 0;
        double init_ps = 1.0;
        rc = pal_of_sym(&sb.arena, dr->cur, pos_scale, inv_pos_scale, &pal, &init_pal, &init_ps);
        if (rc != SRDC_OK) { g3d_dl_free(prims, nprims); goto cleanup; }

        uint8_t  slot_has[SBC_MAX_STACK];
        uint32_t slot_pal[SBC_MAX_STACK];
        double   slot_ps[SBC_MAX_STACK];
        memset(slot_has, 0, sizeof(slot_has));
        for (int sl = 0; sl < SBC_MAX_STACK; sl++) {
            if (dr->stack[sl] >= 0) {
                rc = pal_of_sym(&sb.arena, dr->stack[sl], pos_scale, inv_pos_scale,
                                &pal, &slot_pal[sl], &slot_ps[sl]);
                if (rc != SRDC_OK) { g3d_dl_free(prims, nprims); goto cleanup; }
                slot_has[sl] = 1;
            }
        }

        uint32_t first_strip = nstrips;
        for (uint32_t pi = 0; pi < nprims; pi++) {
            const G3dDlPrim *pr = &prims[pi];
            uint32_t n = pr->nverts;
            uint32_t tri = 0, quad = 0;
            prim_polygons(pr->type, n, &tri, &quad);
            if (!shape_seen[dr->shape]) {
                cnt_vtx  += n;
                cnt_tri  += tri;
                cnt_quad += quad;
            }

            uint32_t ngroups = 0;
            if (pr->type == 0)      ngroups = n / 3u;
            else if (pr->type == 1) ngroups = n / 4u;
            else                    ngroups = 1u;

            for (uint32_t gi = 0; gi < ngroups; gi++) {
                uint32_t gidx_fixed[4];
                uint32_t gcount = 0;
                if (pr->type == 0) {
                    gcount = 3u;
                    gidx_fixed[0] = gi * 3u;
                    gidx_fixed[1] = gi * 3u + 1u;
                    gidx_fixed[2] = gi * 3u + 2u;
                } else if (pr->type == 1) {
                    gcount = 4u;
                    gidx_fixed[0] = gi * 4u;
                    gidx_fixed[1] = gi * 4u + 1u;
                    gidx_fixed[2] = gi * 4u + 3u;
                    gidx_fixed[3] = gi * 4u + 2u;
                } else {
                    gcount = n;
                }

                uint32_t first_v = nverts;
                if (nverts + gcount > vcap) {
                    uint32_t nc = vcap ? vcap * 2u : 128u;
                    while (nc < nverts + gcount) nc *= 2u;
                    DcmVtxEnt *nv = (DcmVtxEnt *)realloc(verts, nc * sizeof(DcmVtxEnt));
                    if (!nv) { g3d_dl_free(prims, nprims); rc = SRDC_ERR_NOMEM; goto cleanup; }
                    verts = nv;
                    vcap = nc;
                }
                for (uint32_t k = 0; k < gcount; k++) {
                    uint32_t vi = (pr->type <= 1) ? gidx_fixed[k] : k;
                    const G3dDlVert *v = &pr->verts[vi];
                    uint32_t pal_i;
                    double ps;
                    if (v->mtx < 0) {
                        pal_i = init_pal;
                        ps = init_ps;
                    } else {
                        if (v->mtx >= SBC_MAX_STACK || !slot_has[v->mtx]) {
                            g3d_dl_free(prims, nprims); rc = SRDC_ERR_FORMAT; goto cleanup;
                        }
                        pal_i = slot_pal[v->mtx];
                        ps = slot_ps[v->mtx];
                    }
                    DcmVtxEnt *vo = &verts[nverts++];
                    vo->p[0] = (float)(((double)v->pos[0] / 4096.0) * ps);
                    vo->p[1] = (float)(((double)v->pos[1] / 4096.0) * ps);
                    vo->p[2] = (float)(((double)v->pos[2] / 4096.0) * ps);
                    vo->uv[0] = (float)(((double)v->uv[0] / 16.0) / tw);
                    vo->uv[1] = (float)(((double)v->uv[1] / 16.0) / th);
                    uint8_t vf = 0;
                    if (v->has_nrm) {
                        vf |= 2u;
                        vo->n[0] = (int16_t)(v->nrm[0] * 32);
                        vo->n[1] = (int16_t)(v->nrm[1] * 32);
                        vo->n[2] = (int16_t)(v->nrm[2] * 32);
                    } else {
                        vo->n[0] = vo->n[1] = vo->n[2] = 0;
                    }
                    if (v->has_col) {
                        vf |= 1u;
                        vo->col = g3d_rgb555_argb(v->col, 255);
                    } else {
                        vo->col = 0xFFFFFFFFu;
                    }
                    vo->pal = (uint8_t)pal_i;
                    vo->fl  = vf;
                }
                if (nstrips == scap) {
                    uint32_t nc = scap ? scap * 2u : 64u;
                    DcmStripEnt *ns = (DcmStripEnt *)realloc(strips, nc * sizeof(DcmStripEnt));
                    if (!ns) { g3d_dl_free(prims, nprims); rc = SRDC_ERR_NOMEM; goto cleanup; }
                    strips = ns;
                    scap = nc;
                }
                strips[nstrips].first = first_v;
                strips[nstrips].count = (uint16_t)gcount;
                strips[nstrips].prim  = pr->type;
                nstrips++;
                if (gcount >= 2u) cnt_pvr_tri += gcount - 2u;
            }
        }
        g3d_dl_free(prims, nprims);
        shape_seen[dr->shape] = 1;
        draws[ndraws].vis_node    = dr->vis_node;
        draws[ndraws].vis_default = dr->vis_default;
        draws[ndraws].material    = dr->material;
        draws[ndraws].shape       = dr->shape;
        draws[ndraws].first_strip = first_strip;
        draws[ndraws].num_strips  = nstrips - first_strip;
        ndraws++;
    }

    /* Count unreferenced shapes */
    for (uint32_t si = 0; si < model->nshapes; si++) {
        if (!shape_seen[si]) {
            G3dDlPrim *prims = NULL;
            uint32_t nprims = 0;
            rc = g3d_decode_dl(model->shapes[si].dl, model->shapes[si].dl_len, 0, &prims, &nprims);
            if (rc == SRDC_OK) {
                for (uint32_t pi = 0; pi < nprims; pi++) {
                    uint32_t tri = 0, quad = 0;
                    prim_polygons(prims[pi].type, prims[pi].nverts, &tri, &quad);
                    cnt_vtx  += prims[pi].nverts;
                    cnt_tri  += tri;
                    cnt_quad += quad;
                }
                g3d_dl_free(prims, nprims);
            }
        }
    }
    uint32_t cnt_poly = cnt_tri + cnt_quad;
    if (pal.n > 255u) { rc = SRDC_ERR_FORMAT; goto cleanup; }

    /* Serialize DCM1 v2 */
    if (out_dcm) {
        DsBuf b = {0};
        uint8_t zero_hdr[DCM_HEADER_SIZE];
        memset(zero_hdr, 0, sizeof(zero_hdr));
        ds_buf_append(&b, zero_hdr, sizeof(zero_hdr));

        uint32_t ofs_joints = b.len;
        for (uint32_t j = 0; j < model->nnodes; j++) {
            const G3dNode *nd = &model->nodes[j];
            uint8_t jflags = (uint8_t)((nd->has_trans ? 1u : 0u) | (nd->has_rot ? 2u : 0u) | (nd->has_scale ? 4u : 0u));
            ds_buf_u16(&b, (uint16_t)sb.parent[j]);
            ds_buf_u8(&b, sb.ssc[j]);
            ds_buf_u8(&b, jflags);
            for (int k = 0; k < 3; k++)
                buf_f32(&b, nd->has_trans ? (float)((double)nd->trans[k] / 4096.0) : 0.0f);
            for (int k = 0; k < 9; k++)
                buf_f32(&b, nd->has_rot ? (float)((double)nd->rot[k] / 4096.0) : ((k % 4 == 0) ? 1.0f : 0.0f));
            for (int k = 0; k < 3; k++)
                buf_f32(&b, nd->has_scale ? (float)((double)nd->scale[k] / 4096.0) : 1.0f);
        }

        uint32_t ofs_order = b.len;
        for (uint32_t i = 0; i < sb.norder; i++) ds_buf_u16(&b, sb.order[i]);
        ds_buf_align(&b, 4);

        uint32_t ofs_palette = b.len;
        MixItem *mix_all = NULL;
        uint32_t nmix_all = 0, mcap = 0;
        for (uint32_t i = 0; i < pal.n; i++) {
            const DcmPalEnt *e = &pal.items[i];
            if (e->kind == PAL_IDENTITY) {
                ds_buf_u8(&b, e->kind); ds_buf_u8(&b, 0); ds_buf_u16(&b, 0); ds_buf_u32(&b, 0);
            } else if (e->kind == PAL_JOINT) {
                ds_buf_u8(&b, e->kind); ds_buf_u8(&b, 0); ds_buf_u16(&b, e->idx); ds_buf_u32(&b, 0);
            } else if (e->kind == PAL_MIX) {
                uint32_t first_mix = nmix_all;
                ds_buf_u8(&b, e->kind); ds_buf_u8(&b, e->nmix); ds_buf_u16(&b, 0); ds_buf_u32(&b, first_mix);
                if (nmix_all + e->nmix > mcap) {
                    uint32_t nc = mcap ? mcap * 2u : 32u;
                    while (nc < nmix_all + e->nmix) nc *= 2u;
                    MixItem *nm = (MixItem *)realloc(mix_all, nc * sizeof(MixItem));
                    if (!nm) { free(mix_all); ds_buf_free(&b); rc = SRDC_ERR_NOMEM; goto cleanup; }
                    mix_all = nm; mcap = nc;
                }
                memcpy(mix_all + nmix_all, e->mix, e->nmix * sizeof(MixItem));
                nmix_all += e->nmix;
            } else {
                ds_buf_u8(&b, e->kind); ds_buf_u8(&b, 0); ds_buf_u16(&b, e->idx); ds_buf_u32(&b, 0);
            }
        }
        uint32_t ofs_mix = b.len;
        for (uint32_t i = 0; i < nmix_all; i++) {
            ds_buf_u16(&b, mix_all[i].j);
            ds_buf_u16(&b, mix_all[i].node);
            buf_f32(&b, mix_all[i].w);
        }
        free(mix_all);

        uint32_t ofs_evp = 0;
        if (nmix_all && model->nevp) {
            ofs_evp = b.len;
            for (uint32_t i = 0; i < model->nevp; i++) {
                for (int k = 0; k < 12; k++)
                    buf_f32(&b, (float)((double)model->evp[i].m[k] / 4096.0));
            }
        }

        uint32_t ofs_mat = b.len;
        for (uint32_t i = 0; i < model->nmats; i++) {
            const DcmMatEnt *m = &mats[i];
            ds_buf_u16(&b, m->texture);
            ds_buf_u16(&b, m->flags);
            ds_buf_u8(&b, m->alpha);
            ds_buf_u8(&b, m->light_mask);
            ds_buf_u8(&b, m->poly_mode);
            ds_buf_u8(&b, m->poly_id);
            ds_buf_u32(&b, m->diffuse);
            ds_buf_u32(&b, m->ambient);
            ds_buf_u32(&b, m->specular);
            ds_buf_u32(&b, m->emission);
            for (int k = 0; k < 4; k++) buf_f32(&b, m->uv[k]);
        }

        uint32_t ofs_tex = b.len;
        tex_hdr_pos = (uint32_t *)malloc((texs.n ? texs.n : 1u) * sizeof(uint32_t));
        if (!tex_hdr_pos) { ds_buf_free(&b); rc = SRDC_ERR_NOMEM; goto cleanup; }
        for (uint32_t i = 0; i < texs.n; i++) {
            tex_hdr_pos[i] = b.len;
            ds_buf_u16(&b, texs.items[i].w);
            ds_buf_u16(&b, texs.items[i].h);
            ds_buf_u16(&b, texs.items[i].format);
            ds_buf_u16(&b, texs.items[i].flags);
            ds_buf_u32(&b, 0);
            ds_buf_u32(&b, texs.items[i].data_len);
        }

        uint32_t ofs_draw = b.len;
        for (uint32_t i = 0; i < ndraws; i++) {
            ds_buf_u16(&b, draws[i].vis_node);
            ds_buf_u8(&b, draws[i].vis_default);
            ds_buf_u8(&b, (uint8_t)draws[i].material);
            ds_buf_u16(&b, draws[i].shape);
            ds_buf_u16(&b, 0);
            ds_buf_u32(&b, draws[i].first_strip);
            ds_buf_u32(&b, draws[i].num_strips);
        }

        uint32_t ofs_strip = b.len;
        for (uint32_t i = 0; i < nstrips; i++) {
            ds_buf_u32(&b, strips[i].first);
            ds_buf_u16(&b, strips[i].count);
            ds_buf_u16(&b, strips[i].prim);
        }
        ds_buf_align(&b, 4);

        uint32_t ofs_vtx = b.len;
        for (uint32_t i = 0; i < nverts; i++) {
            const DcmVtxEnt *v = &verts[i];
            buf_f32(&b, v->p[0]); buf_f32(&b, v->p[1]); buf_f32(&b, v->p[2]);
            buf_f32(&b, v->uv[0]); buf_f32(&b, v->uv[1]);
            ds_buf_u16(&b, (uint16_t)v->n[0]);
            ds_buf_u16(&b, (uint16_t)v->n[1]);
            ds_buf_u16(&b, (uint16_t)v->n[2]);
            ds_buf_u8(&b, v->pal);
            ds_buf_u8(&b, v->fl);
            ds_buf_u32(&b, v->col);
        }

        ds_buf_align(&b, 32);
        uint32_t ofs_texdata = b.len;
        for (uint32_t i = 0; i < texs.n; i++) {
            uint32_t pos = b.len;
            ds_buf_append(&b, texs.items[i].data, texs.items[i].data_len);
            ds_buf_align(&b, 32);
            wr32_at(b.data + tex_hdr_pos[i] + 8, pos);
        }
        ds_buf_align(&b, 4);

        uint32_t ofs_matx = b.len;
        for (uint32_t i = 0; i < model->nmats; i++) {
            const DcmMatEnt *m = &mats[i];
            buf_name16(&b, m->name);
            ds_buf_u8(&b, m->srt_flags);
            ds_buf_u8(&b, m->texgen);
            ds_buf_u16(&b, 0);
            ds_buf_u16(&b, m->orig_w);
            ds_buf_u16(&b, m->orig_h);
            ds_buf_u16(&b, m->base_w);
            ds_buf_u16(&b, m->base_h);
            ds_buf_u32(&b, (uint32_t)m->scale[0]);
            ds_buf_u32(&b, (uint32_t)m->scale[1]);
            ds_buf_u32(&b, (uint32_t)m->trans[0]);
            ds_buf_u32(&b, (uint32_t)m->trans[1]);
            ds_buf_u32(&b, (uint32_t)m->mag[0]);
            ds_buf_u32(&b, (uint32_t)m->mag[1]);
        }

        uint32_t ofs_texx = b.len;
        for (uint32_t i = 0; i < texs.n; i++) {
            const DcmTexEnt *te = &texs.items[i];
            buf_name16(&b, te->name);
            buf_name16(&b, te->palette);
            ds_buf_u16(&b, te->w);
            ds_buf_u16(&b, te->h);
            ds_buf_u16(&b, te->orig_w);
            ds_buf_u16(&b, te->orig_h);
        }

        float bmin[3] = {0, 0, 0}, bmax[3] = {0, 0, 0};
        if (nverts > 0) {
            for (int k = 0; k < 3; k++) bmin[k] = bmax[k] = verts[0].p[k];
            for (uint32_t i = 1; i < nverts; i++) {
                for (int k = 0; k < 3; k++) {
                    if (verts[i].p[k] < bmin[k]) bmin[k] = verts[i].p[k];
                    if (verts[i].p[k] > bmax[k]) bmax[k] = verts[i].p[k];
                }
            }
        }

        /* Pack 148-byte DCM1 header */
        uint8_t *h = b.data;
        memcpy(h + 0, "DCM1", 4);
        wr16_at(h + 4, DCM_VERSION);
        wr16_at(h + 6, (uint16_t)DCM_HEADER_SIZE);
        wr32_at(h + 8, b.len);
        {
            size_t nl = strlen(model->name);
            if (nl > 15u) nl = 15u;
            memcpy(h + 12, model->name, nl);
        }
        h[28] = model->scaling_rule;
        h[29] = model->texmtx_mode;
        wr16_at(h + 30, 0);
        wr16_at(h + 32, (uint16_t)model->nnodes);
        wr16_at(h + 34, (uint16_t)pal.n);
        wr16_at(h + 36, (uint16_t)nmix_all);
        wr16_at(h + 38, (uint16_t)model->nmats);
        wr16_at(h + 40, (uint16_t)texs.n);
        wr16_at(h + 42, (uint16_t)ndraws);
        wr32_at(h + 44, nstrips);
        wr32_at(h + 48, nverts);
        wr32_at(h + 52, ofs_joints);
        wr32_at(h + 56, ofs_order);
        wr32_at(h + 60, ofs_palette);
        wr32_at(h + 64, ofs_mix);
        wr32_at(h + 68, ofs_evp);
        wr32_at(h + 72, ofs_mat);
        wr32_at(h + 76, ofs_tex);
        wr32_at(h + 80, ofs_draw);
        wr32_at(h + 84, ofs_strip);
        wr32_at(h + 88, ofs_vtx);
        wr32_at(h + 92, ofs_texdata);
        wr16_at(h + 96,  model->num_vertex);
        wr16_at(h + 98,  model->num_polygon);
        wr16_at(h + 100, model->num_triangle);
        wr16_at(h + 102, model->num_quad);
        wr32_at(h + 104, cnt_vtx);
        wr32_at(h + 108, cnt_poly);
        wr32_at(h + 112, cnt_pvr_tri);
        wrf32_at(h + 116, bmin[0]);
        wrf32_at(h + 120, bmin[1]);
        wrf32_at(h + 124, bmin[2]);
        wrf32_at(h + 128, bmax[0]);
        wrf32_at(h + 132, bmax[1]);
        wrf32_at(h + 136, bmax[2]);
        wr32_at(h + 140, ofs_matx);
        wr32_at(h + 144, ofs_texx);

        *out_dcm = b;
    }

    if (out_texlist_opt) {
        *out_texlist_opt = texs;
        memset(&texs, 0, sizeof(texs));
    }
    rc = SRDC_OK;

cleanup:
    free(tex_hdr_pos);
    free(shape_seen);
    free(draws);
    free(strips);
    free(verts);
    free(mat_tex);
    free(mats);
    tex_list_free(&texs);
    free(pal.items);
    sbc_result_free(&sb);
    return rc;
}

/* ============================================================================
 * Joint animation (.dca, kind 1) & visibility animation (.dcv, kind 2)
 * ============================================================================ */
static void mat_to_quat(const double r[9], double q[4]) {
    /* m = R^T */
    double m[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            m[i][j] = r[j * 3 + i];

    double tr = m[0][0] + m[1][1] + m[2][2];
    double w, x, y, z;
    if (tr > 0.0) {
        double s = sqrt(tr + 1.0) * 2.0;
        w = 0.25 * s;
        x = (m[2][1] - m[1][2]) / s;
        y = (m[0][2] - m[2][0]) / s;
        z = (m[1][0] - m[0][1]) / s;
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        double s = sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2.0;
        w = (m[2][1] - m[1][2]) / s;
        x = 0.25 * s;
        y = (m[0][1] + m[1][0]) / s;
        z = (m[0][2] + m[2][0]) / s;
    } else if (m[1][1] > m[2][2]) {
        double s = sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2.0;
        w = (m[0][2] - m[2][0]) / s;
        x = (m[0][1] + m[1][0]) / s;
        y = 0.25 * s;
        z = (m[1][2] + m[2][1]) / s;
    } else {
        double s = sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2.0;
        w = (m[1][0] - m[0][1]) / s;
        x = (m[0][2] + m[2][0]) / s;
        y = (m[1][2] + m[2][1]) / s;
        z = 0.25 * s;
    }
    double nrm = sqrt(w * w + x * x + y * y + z * z);
    q[0] = w / nrm; q[1] = x / nrm; q[2] = y / nrm; q[3] = z / nrm;
}

static double mat3_det(const double m[9]) {
    return m[0] * (m[4] * m[8] - m[5] * m[7])
         - m[1] * (m[3] * m[8] - m[5] * m[6])
         + m[2] * (m[3] * m[7] - m[4] * m[6]);
}

static double mat3_skew(const double m[9]) {
    double mx = 0.0;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            double v = m[i * 3 + 0] * m[j * 3 + 0]
                     + m[i * 3 + 1] * m[j * 3 + 1]
                     + m[i * 3 + 2] * m[j * 3 + 2]
                     - (i == j ? 1.0 : 0.0);
            double av = fabs(v);
            if (av > mx) mx = av;
        }
    }
    return mx;
}

static int write_dca_joint(const G3dJointAnim *anims, uint32_t nanims, DsBuf *out) {
    memset(out, 0, sizeof(*out));
    DsBuf body = {0}, data = {0};
    DsBuf *chan_blobs = (DsBuf *)calloc(nanims ? nanims : 1u, sizeof(DsBuf));
    uint32_t *chan_ofs = (uint32_t *)calloc(nanims ? nanims : 1u, sizeof(uint32_t));
    if (!chan_blobs || !chan_ofs) {
        free(chan_blobs); free(chan_ofs);
        return SRDC_ERR_NOMEM;
    }

    uint16_t max_j = 0;
    int rc = SRDC_OK;

    static const int32_t kIdentT[3] = {0, 0, 0};
    static const int32_t kIdentR[9] = {4096, 0, 0, 0, 4096, 0, 0, 0, 4096};
    static const int32_t kIdentS[3] = {4096, 4096, 4096};

    for (uint32_t ai = 0; ai < nanims; ai++) {
        const G3dJointAnim *a = &anims[ai];
        uint32_t nf = a->num_frame, nj = a->num_node;
        if (nj > max_j) max_j = (uint16_t)nj;

        G3dNodePose *poses = (G3dNodePose *)malloc((nf ? nf : 1u) * sizeof(G3dNodePose));
        int32_t *vals = (int32_t *)malloc((nf ? nf : 1u) * 9u * sizeof(int32_t));
        if (!poses || !vals) { free(poses); free(vals); rc = SRDC_ERR_NOMEM; goto cleanup; }

        DsBuf *cb = &chan_blobs[ai];
        for (uint32_t j = 0; j < nj; j++) {
            for (uint32_t f = 0; f < nf; f++) g3d_bca_node_frame(a, j, f, &poses[f]);

            uint8_t modes[3] = {0, 0, 0};
            uint32_t ofs[3]  = {0, 0, 0};
            uint8_t flags = 0;

            for (int k = 0; k < 3; k++) {
                int all_bind = 1, all_ident = 1, any_bind = 0;
                for (uint32_t f = 0; f < nf; f++) {
                    int kd = poses[f].identity ? 1 : (k == 0 ? poses[f].t_kind : (k == 1 ? poses[f].r_kind : poses[f].s_kind));
                    if (kd == 0) any_bind = 1;
                    else all_bind = 0;
                    if (kd != 1) all_ident = 0;
                }
                if (all_bind)  { modes[k] = 0; ofs[k] = 0; continue; }
                if (all_ident) { modes[k] = 1; ofs[k] = 0; continue; }
                if (any_bind)  { free(poses); free(vals); rc = SRDC_ERR_FORMAT; goto cleanup; }

                int nc = (k == 1) ? 9 : 3;
                const int32_t *ident = (k == 0) ? kIdentT : ((k == 1) ? kIdentR : kIdentS);
                for (uint32_t f = 0; f < nf; f++) {
                    int kd = poses[f].identity ? 1 : (k == 0 ? poses[f].t_kind : (k == 1 ? poses[f].r_kind : poses[f].s_kind));
                    const int32_t *src = (kd == 1) ? ident : (k == 0 ? poses[f].trans : (k == 1 ? poses[f].rot : poses[f].scale));
                    memcpy(vals + f * 9u, src, (size_t)nc * sizeof(int32_t));
                }
                int is_const = 1;
                for (uint32_t f = 1; f < nf; f++) {
                    if (memcmp(vals + f * 9u, vals, (size_t)nc * sizeof(int32_t)) != 0) {
                        is_const = 0;
                        break;
                    }
                }
                uint32_t nsamp = is_const ? 1u : nf;
                modes[k] = is_const ? 2u : 3u;
                ds_buf_align(&data, 4);
                ofs[k] = data.len;

                if (k == 1) {
                    double max_skew = 0.0;
                    double min_det  = 1e30;
                    for (uint32_t si = 0; si < nsamp; si++) {
                        double mm[9];
                        for (int c = 0; c < 9; c++) mm[c] = (double)vals[si * 9u + c] / 4096.0;
                        double sk = mat3_skew(mm);
                        double dt = mat3_det(mm);
                        if (sk > max_skew) max_skew = sk;
                        if (dt < min_det) min_det = dt;
                    }
                    if (min_det < 0.0 || max_skew > 0.005) {
                        flags |= 1u;
                        for (uint32_t si = 0; si < nsamp; si++) {
                            for (int c = 0; c < 9; c++) {
                                int v = vals[si * 9u + c] * 4;
                                if (v < -32768) v = -32768;
                                if (v > 32767) v = 32767;
                                ds_buf_u16(&data, (uint16_t)(int16_t)v);
                            }
                        }
                    } else {
                        int has_prev = 0;
                        double prev[4] = {0, 0, 0, 0};
                        for (uint32_t si = 0; si < nsamp; si++) {
                            double mm[9], q[4];
                            for (int c = 0; c < 9; c++) mm[c] = (double)vals[si * 9u + c] / 4096.0;
                            mat_to_quat(mm, q);
                            if (has_prev) {
                                double dot = prev[0]*q[0] + prev[1]*q[1] + prev[2]*q[2] + prev[3]*q[3];
                                if (dot < 0.0) { q[0]=-q[0]; q[1]=-q[1]; q[2]=-q[2]; q[3]=-q[3]; }
                            }
                            memcpy(prev, q, sizeof(prev));
                            has_prev = 1;
                            for (int c = 0; c < 4; c++)
                                ds_buf_u16(&data, (uint16_t)(int16_t)g3d_py_round(q[c] * 16384.0));
                        }
                    }
                } else {
                    for (uint32_t si = 0; si < nsamp; si++) {
                        for (int c = 0; c < 3; c++)
                            buf_f32(&data, (float)((double)vals[si * 9u + c] / 4096.0));
                    }
                }
            }
            ds_buf_u8(cb, modes[0]);
            ds_buf_u8(cb, modes[1]);
            ds_buf_u8(cb, modes[2]);
            ds_buf_u8(cb, flags);
            ds_buf_u32(cb, ofs[0]);
            ds_buf_u32(cb, ofs[1]);
            ds_buf_u32(cb, ofs[2]);
        }
        free(poses);
        free(vals);

        buf_name16(&body, a->name);
        ds_buf_u16(&body, (uint16_t)nf);
        ds_buf_u16(&body, (uint16_t)nj);
        ds_buf_u32(&body, 0);
        ds_buf_u32(&body, 0);
        ds_buf_u32(&body, 0);
    }

    ds_buf_append(out, "DCA1", 4);
    ds_buf_u16(out, DCA_VERSION);
    ds_buf_u16(out, 1);
    ds_buf_u32(out, 0);
    ds_buf_u16(out, (uint16_t)nanims);
    ds_buf_u16(out, max_j);
    ds_buf_u32(out, 20u);

    uint32_t table_pos = out->len; /* 20 */
    ds_buf_append(out, body.data, body.len);
    for (uint32_t ai = 0; ai < nanims; ai++) {
        chan_ofs[ai] = out->len;
        if (chan_blobs[ai].len) ds_buf_append(out, chan_blobs[ai].data, chan_blobs[ai].len);
    }
    ds_buf_align(out, 4);
    uint32_t data_base = out->len;
    if (data.len) ds_buf_append(out, data.data, data.len);

    for (uint32_t ai = 0; ai < nanims; ai++) {
        wr32_at(out->data + table_pos + 32u * ai + 20u, chan_ofs[ai]);
        wr32_at(out->data + table_pos + 32u * ai + 24u, data_base);
    }
    wr32_at(out->data + 8u, out->len);
    wr16_at(out->data + 12u, (uint16_t)nanims);
    wr16_at(out->data + 14u, max_j);
    wr32_at(out->data + 16u, table_pos);

cleanup:
    for (uint32_t ai = 0; ai < nanims; ai++) ds_buf_free(&chan_blobs[ai]);
    free(chan_blobs);
    free(chan_ofs);
    ds_buf_free(&body);
    ds_buf_free(&data);
    return rc;
}

static int write_dca_vis(const G3dVisAnim *vanims, uint32_t nanims, DsBuf *out) {
    memset(out, 0, sizeof(*out));
    ds_buf_append(out, "DCA1", 4);
    ds_buf_u16(out, DCA_VERSION);
    ds_buf_u16(out, 2);
    ds_buf_u32(out, 0);
    ds_buf_u16(out, (uint16_t)nanims);
    ds_buf_u16(out, 0);
    ds_buf_u32(out, 20u);
    uint32_t table_pos = out->len;

    uint32_t tbl_bytes = 32u * nanims;
    if (tbl_bytes) {
        uint8_t *z = (uint8_t *)calloc(tbl_bytes, 1u);
        if (!z) { ds_buf_free(out); return SRDC_ERR_NOMEM; }
        ds_buf_append(out, z, tbl_bytes);
        free(z);
    }

    uint16_t max_j = 0;
    for (uint32_t ai = 0; ai < nanims; ai++) {
        const G3dVisAnim *va = &vanims[ai];
        uint32_t nf = va->num_frame, nn = va->num_node;
        if (nn > max_j) max_j = (uint16_t)nn;
        uint32_t bsz = ((nf * nn + 31u) / 32u) * 4u;
        uint8_t *bits = (uint8_t *)calloc(bsz ? bsz : 1u, 1u);
        if (!bits) { ds_buf_free(out); return SRDC_ERR_NOMEM; }
        for (uint32_t f = 0; f < nf; f++) {
            for (uint32_t n = 0; n < nn; n++) {
                if (va->vis[f * nn + n]) {
                    uint32_t b = f * nn + n;
                    bits[b >> 3] |= (uint8_t)(1u << (b & 7u));
                }
            }
        }
        uint32_t pos = out->len;
        if (bsz) ds_buf_append(out, bits, bsz);
        free(bits);

        uint8_t *te = out->data + table_pos + 32u * ai;
        size_t nl = strlen(va->name);
        if (nl > 15u) nl = 15u;
        memcpy(te, va->name, nl);
        wr16_at(te + 16, (uint16_t)nf);
        wr16_at(te + 18, (uint16_t)nn);
        wr32_at(te + 20, 0);
        wr32_at(te + 24, pos);
    }
    wr32_at(out->data + 8u, out->len);
    wr16_at(out->data + 12u, (uint16_t)nanims);
    wr16_at(out->data + 14u, max_j);
    wr32_at(out->data + 16u, table_pos);
    return SRDC_OK;
}

/* ============================================================================
 * Helpers for G3D magic detection, path sorting, stem formatting & conversion
 * ============================================================================ */
static int is_g3d_magic(const uint8_t *b, uint32_t len) {
    if (len < 4u) return 0;
    return memcmp(b, "BMD0", 4) == 0 || memcmp(b, "BTX0", 4) == 0 ||
           memcmp(b, "BCA0", 4) == 0 || memcmp(b, "BVA0", 4) == 0 ||
           memcmp(b, "BTP0", 4) == 0 || memcmp(b, "BTA0", 4) == 0 ||
           memcmp(b, "BMA0", 4) == 0;
}

/* Compare two NitroFS paths by path components (matches Python Path.parts ordering) */
static int cmp_path_parts(const char *a, const char *b) {
    while (*a || *b) {
        const char *sa = strchr(a, '/');
        const char *sb = strchr(b, '/');
        size_t la = sa ? (size_t)(sa - a) : strlen(a);
        size_t lb = sb ? (size_t)(sb - b) : strlen(b);
        size_t lm = la < lb ? la : lb;
        int c = memcmp(a, b, lm);
        if (c != 0) return c;
        if (la != lb) return (la < lb) ? -1 : 1;
        if (!sa && !sb) return 0;
        if (!sa) return -1;
        if (!sb) return 1;
        a = sa + 1;
        b = sb + 1;
    }
    return 0;
}

typedef struct {
    SrdcNdsFileEntry ent;
} RomFileRec;

static int cmp_rom_file_rec(const void *pa, const void *pb) {
    const RomFileRec *a = (const RomFileRec *)pa;
    const RomFileRec *b = (const RomFileRec *)pb;
    return cmp_path_parts(a->ent.path, b->ent.path);
}

static void make_base_stem(const char *stem, char *out, size_t cap) {
    const char *dot = strrchr(stem, '.');
    size_t n = dot ? (size_t)(dot - stem) : strlen(stem);
    if (n >= cap) n = cap - 1u;
    memcpy(out, stem, n);
    out[n] = '\0';
}

static void replace_slashes_dd(const char *in, char *out, size_t cap) {
    size_t p = 0;
    for (; *in && p + 2u < cap; in++) {
        if (*in == '/') { out[p++] = '_'; out[p++] = '_'; }
        else out[p++] = *in;
    }
    out[p] = '\0';
}

static int convert_one_resource(const char *stem, const uint8_t *data, uint32_t len,
                                const char *outdir,
                                const G3dMatAnimSet *btps, uint32_t nbtps) {
    char base[512], fn[600], fpath[1024];
    make_base_stem(stem, base, sizeof(base));
    if (len < 4u) return SRDC_OK;

    if (memcmp(data, "BMD0", 4) == 0 || memcmp(data, "BTX0", 4) == 0) {
        G3dBmd bmd;
        int rc = g3d_parse_bmd(data, len, &bmd);
        if (rc != SRDC_OK) return rc;
        for (uint32_t mi = 0; mi < bmd.nmodels; mi++) {
            G3dTexPalPair *pairs = NULL;
            uint32_t npairs = 0;
            if (bmd.has_tex && nbtps > 0) {
                rc = g3d_collect_pattern_pairs(&bmd.models[mi], &bmd.tex, btps, nbtps, &pairs, &npairs);
                if (rc != SRDC_OK) { g3d_bmd_free(&bmd); return rc; }
            }
            DsBuf dcm = {0};
            rc = convert_model_to_dcm(&bmd.models[mi], bmd.has_tex ? &bmd.tex : NULL,
                                      pairs, npairs, &dcm, NULL);
            free(pairs);
            if (rc != SRDC_OK) { ds_buf_free(&dcm); g3d_bmd_free(&bmd); return rc; }
            snprintf(fn, sizeof(fn), "%s__%s.dcm", base, bmd.models[mi].name);
            ds_path_join(fpath, sizeof(fpath), outdir, fn);
            rc = ds_write_file(fpath, dcm.data, dcm.len);
            ds_buf_free(&dcm);
            if (rc != SRDC_OK) { g3d_bmd_free(&bmd); return rc; }
        }
        g3d_bmd_free(&bmd);
        return SRDC_OK;
    }

    if (memcmp(data, "BCA0", 4) == 0) {
        G3dJointAnim *anims = NULL;
        uint32_t nanims = 0;
        int rc = g3d_parse_bca(data, len, &anims, &nanims);
        if (rc != SRDC_OK) return rc;
        DsBuf dca = {0};
        rc = write_dca_joint(anims, nanims, &dca);
        g3d_bca_free(anims, nanims);
        if (rc != SRDC_OK) { ds_buf_free(&dca); return rc; }
        snprintf(fn, sizeof(fn), "%s.dca", base);
        ds_path_join(fpath, sizeof(fpath), outdir, fn);
        rc = ds_write_file(fpath, dca.data, dca.len);
        ds_buf_free(&dca);
        return rc;
    }

    if (memcmp(data, "BVA0", 4) == 0) {
        G3dVisAnim *va = NULL;
        uint32_t nva = 0;
        int rc = g3d_parse_bva(data, len, &va, &nva);
        if (rc != SRDC_OK) return rc;
        DsBuf dcv = {0};
        rc = write_dca_vis(va, nva, &dcv);
        g3d_bva_free(va, nva);
        if (rc != SRDC_OK) { ds_buf_free(&dcv); return rc; }
        snprintf(fn, sizeof(fn), "%s.dcv", base);
        ds_path_join(fpath, sizeof(fpath), outdir, fn);
        rc = ds_write_file(fpath, dcv.data, dcv.len);
        ds_buf_free(&dcv);
        return rc;
    }

    if (memcmp(data, "BTP0", 4) == 0 || memcmp(data, "BTA0", 4) == 0 || memcmp(data, "BMA0", 4) == 0) {
        G3dMatAnimSet set = {0};
        uint16_t kind = 0;
        const char *ext = "";
        int rc = SRDC_OK;
        if (memcmp(data, "BMA0", 4) == 0)      { kind = 3; ext = ".dcc"; rc = g3d_parse_bma(data, len, &set); }
        else if (memcmp(data, "BTP0", 4) == 0) { kind = 4; ext = ".dcp"; rc = g3d_parse_btp(data, len, &set); }
        else                                   { kind = 5; ext = ".dct"; rc = g3d_parse_bta(data, len, &set); }
        if (rc != SRDC_OK) return rc;
        DsBuf out = {0};
        rc = g3d_write_matanim_set(kind, &set, &out);
        g3d_matanim_free(&set);
        if (rc != SRDC_OK) { ds_buf_free(&out); return rc; }
        snprintf(fn, sizeof(fn), "%s%s", base, ext);
        ds_path_join(fpath, sizeof(fpath), outdir, fn);
        rc = ds_write_file(fpath, out.data, out.len);
        ds_buf_free(&out);
        return rc;
    }
    return SRDC_OK;
}

/* ============================================================================
 * Stage 1: Full ROM batch (port of nsbmd2dc.py:cmd_batch)
 * ============================================================================ */
typedef struct {
    char     stem[384];
    uint8_t *data;
    uint32_t len;
} RomG3dRes;

typedef struct {
    uint8_t  magic[4];
    uint32_t len;
    uint8_t  sha1[20];
} SeenKey;

static int batch_convert_rom_models(const SrdcNdsRom *rom, const char *models_dir,
                                    SrdcProgressFn cb, void *userdata) {
    uint32_t nfiles = srdc_nds_file_count(rom);
    RomFileRec *files = (RomFileRec *)malloc((nfiles ? nfiles : 1u) * sizeof(RomFileRec));
    if (!files) return SRDC_ERR_NOMEM;
    for (uint32_t i = 0; i < nfiles; i++) srdc_nds_get_file_entry(rom, i, &files[i].ent);
    qsort(files, nfiles, sizeof(RomFileRec), cmp_rom_file_rec);

    RomG3dRes *res = NULL;
    uint32_t nres = 0, rcap = 0;
    G3dMatAnimSet *btps = NULL;
    uint32_t nbtps = 0, bcap = 0;
    SeenKey *seen = NULL;
    uint32_t nseen = 0, scap = 0;
    int rc = SRDC_OK;

    for (uint32_t fi = 0; fi < nfiles; fi++) {
        const char *rel = files[fi].ent.path;
        size_t rl = strlen(rel);
        uint8_t *raw = NULL;
        uint32_t raw_len = 0;
        rc = srdc_nds_read_file_id(rom, files[fi].ent.file_id, &raw, &raw_len);
        if (rc != SRDC_OK) goto cleanup;

        if (rl >= 5u && strcmp(rel + rl - 5u, ".narc") == 0) {
            DsNarc narc;
            int nrc = ds_narc_open_mem(raw, raw_len, 1, &narc);
            srdc_free(raw);
            if (nrc == SRDC_OK) {
                char rel_no_ext[320];
                size_t nl = rl - 5u;
                if (nl >= sizeof(rel_no_ext)) nl = sizeof(rel_no_ext) - 1u;
                memcpy(rel_no_ext, rel, nl);
                rel_no_ext[nl] = '\0';

                for (uint32_t mi = 0; mi < narc.count; mi++) {
                    uint8_t *dec = NULL;
                    uint32_t dec_len = 0;
                    if (ds_maybe_decompress(narc.buf + narc.entries[mi].offset,
                                            narc.entries[mi].size, &dec, &dec_len) != SRDC_OK)
                        continue;
                    if (is_g3d_magic(dec, dec_len)) {
                        if (nres == rcap) {
                            uint32_t nc = rcap ? rcap * 2u : 256u;
                            RomG3dRes *nr = (RomG3dRes *)realloc(res, nc * sizeof(RomG3dRes));
                            if (!nr) { free(dec); ds_narc_free(&narc); rc = SRDC_ERR_NOMEM; goto cleanup; }
                            res = nr; rcap = nc;
                        }
                        char comb[384];
                        snprintf(comb, sizeof(comb), "%s/%s", rel_no_ext, narc.entries[mi].name);
                        replace_slashes_dd(comb, res[nres].stem, sizeof(res[nres].stem));
                        res[nres].data = dec;
                        res[nres].len  = dec_len;
                        nres++;
                    } else {
                        free(dec);
                    }
                }
                ds_narc_free(&narc);
            }
        } else {
            uint8_t *dec = NULL;
            uint32_t dec_len = 0;
            if (ds_maybe_decompress(raw, raw_len, &dec, &dec_len) == SRDC_OK) {
                if (is_g3d_magic(dec, dec_len)) {
                    if (nres == rcap) {
                        uint32_t nc = rcap ? rcap * 2u : 256u;
                        RomG3dRes *nr = (RomG3dRes *)realloc(res, nc * sizeof(RomG3dRes));
                        if (!nr) { free(dec); srdc_free(raw); rc = SRDC_ERR_NOMEM; goto cleanup; }
                        res = nr; rcap = nc;
                    }
                    replace_slashes_dd(rel, res[nres].stem, sizeof(res[nres].stem));
                    res[nres].data = dec;
                    res[nres].len  = dec_len;
                    nres++;
                } else {
                    free(dec);
                }
            }
            srdc_free(raw);
        }
    }

    /* Pre-scan all BTP0 resources */
    for (uint32_t i = 0; i < nres; i++) {
        if (memcmp(res[i].data, "BTP0", 4) == 0) {
            G3dMatAnimSet set = {0};
            if (g3d_parse_btp(res[i].data, res[i].len, &set) == SRDC_OK) {
                if (nbtps == bcap) {
                    uint32_t nc = bcap ? bcap * 2u : 64u;
                    G3dMatAnimSet *nb = (G3dMatAnimSet *)realloc(btps, nc * sizeof(G3dMatAnimSet));
                    if (!nb) { g3d_matanim_free(&set); rc = SRDC_ERR_NOMEM; goto cleanup; }
                    btps = nb; bcap = nc;
                }
                btps[nbtps++] = set;
            }
        }
    }

    /* Convert all unique resources */
    for (uint32_t i = 0; i < nres; i++) {
        if (cb && cb("models", i, nres, res[i].stem, userdata) != 0) {
            rc = SRDC_ERR_CANCELLED;
            goto cleanup;
        }
        SeenKey k;
        memcpy(k.magic, res[i].data, 4);
        k.len = res[i].len;
        SrdcSha1 sh;
        srdc_sha1_init(&sh);
        srdc_sha1_update(&sh, res[i].data, res[i].len);
        srdc_sha1_final(&sh, k.sha1);

        int dup = 0;
        for (uint32_t s = 0; s < nseen; s++) {
            if (seen[s].len == k.len && memcmp(seen[s].magic, k.magic, 4) == 0 &&
                memcmp(seen[s].sha1, k.sha1, 20) == 0) {
                dup = 1;
                break;
            }
        }
        if (dup) continue;

        if (nseen == scap) {
            uint32_t nc = scap ? scap * 2u : 256u;
            SeenKey *ns = (SeenKey *)realloc(seen, nc * sizeof(SeenKey));
            if (!ns) { rc = SRDC_ERR_NOMEM; goto cleanup; }
            seen = ns; scap = nc;
        }
        seen[nseen++] = k;

        rc = convert_one_resource(res[i].stem, res[i].data, res[i].len, models_dir, btps, nbtps);
        if (rc != SRDC_OK) goto cleanup;
    }
    if (cb) cb("models", nres, nres, "done", userdata);

cleanup:
    free(seen);
    for (uint32_t i = 0; i < nbtps; i++) g3d_matanim_free(&btps[i]);
    free(btps);
    for (uint32_t i = 0; i < nres; i++) free(res[i].data);
    free(res);
    free(files);
    return rc;
}

/* ============================================================================
 * Stage 2: Boss zone-5 models, Blaze _p1.dcm models & BPL1 flash texture packs
 * (exact port of bossdata.py:write_zone5_models + write_boss_palette_models)
 * ============================================================================ */
typedef struct {
    const char *src;
    const char *dst;
    const char *names[4];
    const char *members[4];
} Zone5PalSpec;

static const Zone5PalSpec kZone5Palettes[2] = {
    { "bs1_neck", "bs5_neck",
      { "boss01_01_pl", "boss01_02_pl", "boss01_03_pl", "boss01_04_pl" },
      { "bs5_neck_00_1p.nbfp", "bs5_neck_01_1p.nbfp", "bs5_neck_02_1p.nbfp", "bs5_neck_03_1p.nbfp" } },
    { "bs1_hammer", "bs5_hammer",
      { "boss01_00_pl", "boss01_01_pl", "boss01_05_pl", "boss01_06_pl" },
      { "bs5_ham_00_1p.nbfp", "bs5_ham_01_1p.nbfp", "bs5_ham_02_1p.nbfp", "bs5_ham_03_1p.nbfp" } }
};

static int write_zone5_models(const SrdcNdsRom *rom, const char *models_dir) {
    DsNarc z53;
    int rc = ds_narc_open_rom(rom, "narc/z53_act_lz7.narc", 1, &z53);
    if (rc != SRDC_OK) return rc;

    for (int i = 0; i < 2; i++) {
        char mpath[128];
        snprintf(mpath, sizeof(mpath), "mod/%s.nsbmd", kZone5Palettes[i].src);
        uint8_t *raw = NULL;
        uint32_t rlen = 0;
        rc = srdc_nds_read_file(rom, mpath, &raw, &rlen);
        if (rc != SRDC_OK) { ds_narc_free(&z53); return rc; }

        G3dBmd bmd;
        rc = g3d_parse_bmd(raw, rlen, &bmd);
        if (rc != SRDC_OK || !bmd.nmodels || !bmd.has_tex) {
            g3d_bmd_free(&bmd); free(raw); ds_narc_free(&z53);
            return rc != SRDC_OK ? rc : SRDC_ERR_FORMAT;
        }
        for (int k = 0; k < 4; k++) {
            int idx = ds_narc_find(&z53, kZone5Palettes[i].members[k]);
            if (idx < 0) { g3d_bmd_free(&bmd); free(raw); ds_narc_free(&z53); return SRDC_ERR_NOT_FOUND; }
            uint8_t *pal = NULL;
            uint32_t plen = 0;
            rc = ds_maybe_decompress(z53.buf + z53.entries[idx].offset, z53.entries[idx].size, &pal, &plen);
            if (rc != SRDC_OK) { g3d_bmd_free(&bmd); free(raw); ds_narc_free(&z53); return rc; }
            const G3dPal *gp = g3d_find_pal(&bmd.tex, kZone5Palettes[i].names[k]);
            if (gp && gp->offset < bmd.tex.palette_size) {
                uint32_t avail = bmd.tex.palette_size - gp->offset;
                if (plen > avail) plen = avail;
                memcpy(bmd.tex.palette_data + gp->offset, pal, plen);
            }
            free(pal);
        }
        DsBuf dcm = {0};
        rc = convert_model_to_dcm(&bmd.models[0], &bmd.tex, NULL, 0, &dcm, NULL);
        g3d_bmd_free(&bmd);
        free(raw);
        if (rc != SRDC_OK) { ds_buf_free(&dcm); ds_narc_free(&z53); return rc; }

        char fn[256], fpath[1024];
        snprintf(fn, sizeof(fn), "mod__%s__%s.dcm", kZone5Palettes[i].src, kZone5Palettes[i].dst);
        ds_path_join(fpath, sizeof(fpath), models_dir, fn);
        rc = ds_write_file(fpath, dcm.data, dcm.len);
        ds_buf_free(&dcm);
        if (rc != SRDC_OK) { ds_narc_free(&z53); return rc; }
    }
    ds_narc_free(&z53);
    return SRDC_OK;
}

typedef struct {
    uint32_t names_addr;
    uint8_t  count;
    uint8_t  is_row;   /* 1 = ("row", addr, row_len), 0 = ("one", addr) */
    uint32_t files_addr;
    uint8_t  row_len;
} PalCallSpec;

typedef struct {
    const char  *arc;
    const char  *model;
    const char  *stem;
    uint8_t      ncalls;
    PalCallSpec  calls[3];
    uint8_t      nflash;
    PalCallSpec  flash[5];
} BossPalModelSpec;

static const BossPalModelSpec kBossPalModels[] = {
    { "z13", "bs1_neck", "mod__bs1_neck__bs1_neck",
      1, { {0x02364F9Cu, 4, 1, 0x02362BD4u, 4} },
      1, { {0x02364F9Cu, 4, 1, 0x02362BF4u, 4} } },
    { "z13", "bs1_hammer", "mod__bs1_hammer__bs1_hammer",
      1, { {0x02364FACu, 4, 1, 0x02362C24u, 4} },
      3, { {0x02364FACu, 4, 1, 0x02362C34u, 4},
           {0x02364F08u, 1, 0, 0x02362B6Cu, 0},
           {0x02364F08u, 1, 0, 0x02362B60u, 0} } },
    { "z53", "bs1_neck", "mod__bs1_neck__bs5_neck",
      1, { {0x02364F9Cu, 4, 1, 0x02362C04u, 4} },
      1, { {0x02364F9Cu, 4, 1, 0x02362C14u, 4} } },
    { "z53", "bs1_hammer", "mod__bs1_hammer__bs5_hammer",
      1, { {0x02364FACu, 4, 1, 0x02362C44u, 4} },
      3, { {0x02364FACu, 4, 1, 0x02362BA4u, 4},
           {0x02364F08u, 1, 0, 0x02362B5Cu, 0},
           {0x02364F08u, 1, 0, 0x02362B70u, 0} } },
    { "z23", "bs2_body", "mod__bs2_body__bs2_body",
      1, { {0x02365110u, 3, 1, 0x02362E28u, 3} },
      1, { {0x02365110u, 3, 1, 0x02362E1Cu, 3} } },
    { "z23", "bs2_head", "mod__bs2_head__bs2_head",
      1, { {0x023651C8u, 4, 1, 0x02362E70u, 4} },
      3, { {0x023651C8u, 4, 1, 0x02362E90u, 4},
           {0x0236510Cu, 1, 0, 0x02362DD0u, 0},
           {0x0236510Cu, 1, 0, 0x02362DE0u, 0} } },
    { "z23", "bs2_neck", "mod__bs2_neck__bs2_neck",
      1, { {0x023650FCu, 1, 0, 0x02362DD8u, 0} },
      1, { {0x023650FCu, 1, 0, 0x02362DE8u, 0} } },
    { "z23", "bs2_prop", "mod__bs2_prop__bs2_prop",
      1, { {0x02365108u, 1, 0, 0x02362DD4u, 0} },
      1, { {0x02365108u, 1, 0, 0x02362DE4u, 0} } },
    { "z33", "bs3_body", "mod__bs3_body__bs3_body",
      1, { {0x02365488u, 6, 1, 0x02363148u, 6} },
      1, { {0x02365488u, 6, 1, 0x02363160u, 6} } },
    { "z33", "bs3_ball", "mod__bs3_ball__bs3_ball",
      1, { {0x02365414u, 1, 0, 0x02363074u, 0} },
      1, { {0x02365414u, 1, 0, 0x02363070u, 0} } },
    { "z43", "bs4_body", "mod__bs4_body__bs4_body",
      1, { {0x02365710u, 6, 1, 0x02363620u, 6} },
      3, { {0x02365710u, 6, 1, 0x02363638u, 6},
           {0x023655ECu, 1, 1, 0x02363620u, 6},
           {0x023655ECu, 1, 1, 0x02363650u, 6} } },
    { "z43", "bs4_arm", "mod__bs4_arm__bs4_arm",
      1, { {0x02365700u, 4, 1, 0x023635D0u, 4} },
      2, { {0x02365700u, 4, 1, 0x023635E0u, 4},
           {0x02365700u, 4, 1, 0x02363600u, 4} } },
    { "z43", "bs4_ele", "mod__bs4_ele__bs4_ele",
      1, { {0x023655F8u, 2, 1, 0x02363518u, 2} },
      1, { {0x023655F8u, 2, 1, 0x02363530u, 2} } },
    { "z43", "bs4_rod", "mod__bs4_rod__bs4_rod",
      1, { {0x023655F0u, 2, 1, 0x02363520u, 2} },
      1, { {0x023655F0u, 2, 1, 0x02363528u, 2} } },
    { "z43", "bs4_enemy", "mod__bs4_enemy__bs4_enemy",
      1, { {0x023655E8u, 1, 0, 0x0236350Cu, 0} },
      1, { {0x023655E8u, 1, 0, 0x02363514u, 0} } },
    { "z63", "bs6_body", "mod__bs6_body__bs6_body",
      2, { {0x023658E4u, 8, 1, 0x02363884u, 8},
           {0x023657E0u, 1, 0, 0x02363704u, 0} },
      2, { {0x023658E4u, 8, 1, 0x023638A4u, 8},
           {0x023657E0u, 1, 0, 0x023636FCu, 0} } },
    { "z63", "bs6_prop01", "mod__bs6_prop01__bs6_prop01",
      1, { {0x023657E8u, 1, 0, 0x02363714u, 0} },
      1, { {0x023657E8u, 1, 0, 0x023636F8u, 0} } },
    { "z63", "bs6_prop02", "mod__bs6_prop02__bs6_prop02",
      1, { {0x023657ECu, 1, 0, 0x02363708u, 0} },
      1, { {0x023657ECu, 1, 0, 0x02363700u, 0} } },
    { "z63", "bs6_bult", "mod__bs6_bult__bs6_bult",
      1, { {0x023657E4u, 1, 0, 0x0236370Cu, 0} },
      0, { {0} } },
    { "zf3", "bsf_body", "mod__bsf_body__bsf_body",
      3, { {0x02365D6Cu, 13, 1, 0x023640B8u, 13},
           {0x02365D54u, 3,  1, 0x02363E6Cu, 3},
           {0x02365D60u, 3,  1, 0x02363E84u, 3} },
      5, { {0x02365D6Cu, 13, 1, 0x023640ECu, 13},
           {0x02365D54u, 3,  1, 0x02363E78u, 3},
           {0x02365D60u, 3,  1, 0x02363E90u, 3},
           {0x02365C58u, 1,  0, 0x02363DD0u, 0},
           {0x02365C58u, 1,  0, 0x02363DDCu, 0} } }
};

static int read_rom_cstr(const uint8_t *arm9, uint32_t a9len,
                         const uint8_t *ov0, uint32_t ov0len,
                         uint32_t addr, char *out, size_t cap) {
    size_t i = 0;
    while (i + 1u < cap) {
        const uint8_t *p = ds_rom_mem(arm9, a9len, ov0, ov0len, addr + (uint32_t)i, 1);
        if (!p) return SRDC_ERR_FORMAT;
        out[i] = (char)*p;
        if (*p == 0) return SRDC_OK;
        i++;
    }
    out[cap - 1u] = '\0';
    return SRDC_OK;
}

static int apply_pal_call(const uint8_t *arm9, uint32_t a9len,
                          const uint8_t *ov0, uint32_t ov0len,
                          const DsNarc *arc, const G3dTexBlk *tb,
                          uint8_t *pdata, uint32_t plen_total,
                          int chara_k, const PalCallSpec *call,
                          uint16_t *out_first, char out_names[16][32]) {
    uint16_t idxs[16];
    for (uint32_t i = 0; i < call->count && i < 16u; i++) {
        uint32_t a = call->is_row
            ? call->files_addr + ((uint32_t)chara_k * call->row_len + i) * 2u
            : call->files_addr + 2u * (uint32_t)chara_k;
        const uint8_t *p = ds_rom_mem(arm9, a9len, ov0, ov0len, a, 2);
        if (!p) return SRDC_ERR_FORMAT;
        idxs[i] = ds_rd16(p);
    }
    for (uint32_t i = 0; i < call->count && i < 16u; i++) {
        const uint8_t *pp = ds_rom_mem(arm9, a9len, ov0, ov0len, call->names_addr + 4u * i, 4);
        if (!pp) return SRDC_ERR_FORMAT;
        char nm[32];
        int rc = read_rom_cstr(arm9, a9len, ov0, ov0len, ds_rd32(pp), nm, sizeof(nm));
        if (rc != SRDC_OK) return rc;
        if (out_names) snprintf(out_names[i], 32, "%s", nm);

        if (idxs[i] >= arc->count) return SRDC_ERR_FORMAT;
        uint8_t *raw = NULL;
        uint32_t rlen = 0;
        rc = ds_maybe_decompress(arc->buf + arc->entries[idxs[i]].offset,
                                 arc->entries[idxs[i]].size, &raw, &rlen);
        if (rc != SRDC_OK) return rc;
        const G3dPal *gp = g3d_find_pal(tb, nm);
        if (gp && gp->offset < plen_total) {
            uint32_t off = gp->offset;
            uint32_t nxt = plen_total;
            for (uint32_t pi = 0; pi < tb->npalettes; pi++) {
                if (tb->palettes[pi].offset > off && tb->palettes[pi].offset < nxt)
                    nxt = tb->palettes[pi].offset;
            }
            uint32_t max_copy = nxt - off;
            if (rlen > max_copy) rlen = max_copy;
            memcpy(pdata + off, raw, rlen);
        }
        free(raw);
    }
    if (out_first) *out_first = idxs[0];
    return SRDC_OK;
}

typedef struct {
    char     name[17];
    char     palette[17];
    uint16_t w, h, fmt, flags;
    uint8_t *data;
    uint32_t size;
} BaseTexInfo;

static int read_dcm_textures(const char *path, BaseTexInfo **out_texs, uint32_t *out_n) {
    FILE *f = fopen(path, "rb");
    if (!f) return SRDC_ERR_IO;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < (long)DCM_HEADER_SIZE) { fclose(f); return SRDC_ERR_FORMAT; }
    uint8_t *b = (uint8_t *)malloc((size_t)sz);
    if (!b) { fclose(f); return SRDC_ERR_NOMEM; }
    if (fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); fclose(f); return SRDC_ERR_IO; }
    fclose(f);

    uint16_t n = ds_rd16(b + 40);
    uint32_t ot = ds_rd32(b + 76);
    uint32_t ox = ds_rd32(b + 144);
    BaseTexInfo *arr = (BaseTexInfo *)calloc(n ? n : 1u, sizeof(BaseTexInfo));
    if (!arr) { free(b); return SRDC_ERR_NOMEM; }
    for (uint32_t i = 0; i < n; i++) {
        arr[i].w     = ds_rd16(b + ot + 16u * i + 0);
        arr[i].h     = ds_rd16(b + ot + 16u * i + 2);
        arr[i].fmt   = ds_rd16(b + ot + 16u * i + 4);
        arr[i].flags = ds_rd16(b + ot + 16u * i + 6);
        uint32_t ofs = ds_rd32(b + ot + 16u * i + 8);
        uint32_t len = ds_rd32(b + ot + 16u * i + 12);
        memcpy(arr[i].name,    b + ox + 40u * i + 0,  16); arr[i].name[16]    = '\0';
        memcpy(arr[i].palette, b + ox + 40u * i + 16, 16); arr[i].palette[16] = '\0';
        arr[i].size = len;
        arr[i].data = (uint8_t *)malloc(len ? len : 1u);
        if (!arr[i].data || ofs + len > (uint32_t)sz) {
            for (uint32_t j = 0; j <= i; j++) free(arr[j].data);
            free(arr); free(b);
            return SRDC_ERR_NOMEM;
        }
        if (len) memcpy(arr[i].data, b + ofs, len);
    }
    free(b);
    *out_texs = arr;
    *out_n = n;
    return SRDC_OK;
}

static void free_base_texs(BaseTexInfo *arr, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) free(arr[i].data);
    free(arr);
}

typedef struct {
    uint16_t tex_idx;
    uint8_t *data;
    uint32_t size;
} FlashTex;

typedef struct {
    uint32_t  names_addr;
    uint16_t  first;
    FlashTex *texs;
    uint32_t  ntexs;
} FlashSet;

static int write_bpl_for_stem(const uint8_t *arm9, uint32_t a9len,
                              const uint8_t *ov0, uint32_t ov0len,
                              const DsNarc *arc, const BossPalModelSpec *spec,
                              const char *pkg_stem, G3dBmd *bmd,
                              const uint8_t *own_pal, const uint8_t *res_pal[2],
                              const int *charas, int ncharas,
                              const G3dMatAnimSet *btps, uint32_t nbtps,
                              const char *models_dir) {
    char dcm_path[1024], bpl_path[1024], fn[256];
    snprintf(fn, sizeof(fn), "%s.dcm", pkg_stem);
    ds_path_join(dcm_path, sizeof(dcm_path), models_dir, fn);

    BaseTexInfo *base = NULL;
    uint32_t nbase = 0;
    int rc = read_dcm_textures(dcm_path, &base, &nbase);
    if (rc != SRDC_OK) return rc;

    G3dTexPalPair *pairs = NULL;
    uint32_t npairs = 0;
    rc = g3d_collect_pattern_pairs(&bmd->models[0], &bmd->tex, btps, nbtps, &pairs, &npairs);
    if (rc != SRDC_OK) { free_base_texs(base, nbase); return rc; }

    FlashSet sets[32];
    uint32_t nsets = 0;
    memset(sets, 0, sizeof(sets));

    uint32_t psize = bmd->tex.palette_size;
    uint8_t *pdata = (uint8_t *)malloc(psize ? psize : 1u);
    if (!pdata) { rc = SRDC_ERR_NOMEM; goto cleanup; }

    for (int ci = 0; ci < ncharas; ci++) {
        int k = charas[ci];
        uint32_t total_calls = (uint32_t)spec->ncalls + (uint32_t)spec->nflash;
        for (uint32_t call_i = 0; call_i < total_calls; call_i++) {
            const PalCallSpec *call = (call_i < spec->ncalls)
                ? &spec->calls[call_i]
                : &spec->flash[call_i - spec->ncalls];
            memcpy(pdata, res_pal[k], psize);
            uint16_t first = 0;
            char names[16][32];
            rc = apply_pal_call(arm9, a9len, ov0, ov0len, arc, &bmd->tex,
                                pdata, psize, k, call, &first, names);
            if (rc != SRDC_OK) goto cleanup;

            int exists = 0;
            for (uint32_t si = 0; si < nsets; si++) {
                if (sets[si].names_addr == call->names_addr && sets[si].first == first) {
                    exists = 1;
                    break;
                }
            }
            if (exists) continue;

            memcpy(bmd->tex.palette_data, pdata, psize);
            TexList tl = {0};
            rc = convert_model_to_dcm(&bmd->models[0], &bmd->tex, pairs, npairs, NULL, &tl);
            if (rc != SRDC_OK) { tex_list_free(&tl); goto cleanup; }

            FlashSet *fs = &sets[nsets++];
            fs->names_addr = call->names_addr;
            fs->first = first;
            fs->texs = (FlashTex *)calloc(tl.n ? tl.n : 1u, sizeof(FlashTex));
            if (!fs->texs) { tex_list_free(&tl); rc = SRDC_ERR_NOMEM; goto cleanup; }

            for (uint32_t ti = 0; ti < tl.n; ti++) {
                int in_names = 0;
                for (uint32_t ni = 0; ni < call->count; ni++) {
                    if (strcmp(tl.items[ti].palette, names[ni]) == 0) { in_names = 1; break; }
                }
                if (!in_names) continue;
                int32_t bi = -1;
                for (uint32_t bj = 0; bj < nbase; bj++) {
                    if (strcmp(base[bj].name, tl.items[ti].name) == 0 &&
                        strcmp(base[bj].palette, tl.items[ti].palette) == 0) {
                        bi = (int32_t)bj;
                        break;
                    }
                }
                if (bi < 0) continue;
                if (tl.items[ti].w != base[bi].w || tl.items[ti].h != base[bi].h ||
                    tl.items[ti].format != base[bi].fmt || tl.items[ti].data_len != base[bi].size)
                    continue;
                FlashTex *ft = &fs->texs[fs->ntexs++];
                ft->tex_idx = (uint16_t)bi;
                ft->size = tl.items[ti].data_len;
                ft->data = tl.items[ti].data;
                tl.items[ti].data = NULL; /* transfer ownership */
            }
            tex_list_free(&tl);
        }
    }

    memcpy(bmd->tex.palette_data, own_pal, psize);

    /* Serialize BPL1 */
    uint32_t nents = 0;
    for (uint32_t si = 0; si < nsets; si++) nents += sets[si].ntexs;
    uint32_t start = (8u + 16u * nents + 31u) & ~31u;

    DsBuf out = {0}, blob = {0};
    ds_buf_append(&out, "BPL1", 4);
    ds_buf_u32(&out, nents);
    for (uint32_t si = 0; si < nsets; si++) {
        for (uint32_t ti = 0; ti < sets[si].ntexs; ti++) {
            const FlashTex *ft = &sets[si].texs[ti];
            if (ft->size == base[ft->tex_idx].size &&
                (ft->size == 0 || memcmp(ft->data, base[ft->tex_idx].data, ft->size) == 0)) {
                ds_buf_u32(&out, sets[si].names_addr);
                ds_buf_u16(&out, sets[si].first);
                ds_buf_u16(&out, ft->tex_idx);
                ds_buf_u32(&out, 0);
                ds_buf_u32(&out, 0);
            } else {
                uint32_t ofs = start + blob.len;
                ds_buf_u32(&out, sets[si].names_addr);
                ds_buf_u16(&out, sets[si].first);
                ds_buf_u16(&out, ft->tex_idx);
                ds_buf_u32(&out, ofs);
                ds_buf_u32(&out, ft->size);
                ds_buf_append(&blob, ft->data, ft->size);
                ds_buf_align(&blob, 32);
            }
        }
    }
    while (out.len < start) ds_buf_u8(&out, 0);
    if (blob.len) ds_buf_append(&out, blob.data, blob.len);
    ds_buf_free(&blob);

    snprintf(fn, sizeof(fn), "%s.bpl", pkg_stem);
    ds_path_join(bpl_path, sizeof(bpl_path), models_dir, fn);
    rc = ds_write_file(bpl_path, out.data, out.len);
    ds_buf_free(&out);

cleanup:
    free(pdata);
    for (uint32_t si = 0; si < nsets; si++) {
        for (uint32_t ti = 0; ti < sets[si].ntexs; ti++) free(sets[si].texs[ti].data);
        free(sets[si].texs);
    }
    free(pairs);
    free_base_texs(base, nbase);
    return rc;
}

static int write_boss_palette_models(const SrdcNdsRom *rom, const char *models_dir) {
    uint8_t *arm9 = NULL, *ov0 = NULL;
    uint32_t a9len = 0, ov0len = 0;
    int rc = srdc_nds_read_arm9(rom, &arm9, &a9len);
    if (rc != SRDC_OK) return rc;
    rc = srdc_nds_read_overlay(rom, 0, &ov0, &ov0len);
    if (rc != SRDC_OK) { srdc_free(arm9); return rc; }

    /* Collect BTP0s from the 8 boss act archives */
    static const char *const kBossZones[8] = { "z13", "z23", "z33", "z43", "z53", "z63", "z73", "zf3" };
    G3dMatAnimSet *btps = NULL;
    uint32_t nbtps = 0, bcap = 0;

    for (int zi = 0; zi < 8; zi++) {
        char apath[64];
        snprintf(apath, sizeof(apath), "narc/%s_act_lz7.narc", kBossZones[zi]);
        DsNarc narc;
        rc = ds_narc_open_rom(rom, apath, 1, &narc);
        if (rc != SRDC_OK) goto cleanup;
        for (uint32_t mi = 0; mi < narc.count; mi++) {
            uint8_t *dec = NULL;
            uint32_t dec_len = 0;
            if (ds_maybe_decompress(narc.buf + narc.entries[mi].offset,
                                    narc.entries[mi].size, &dec, &dec_len) == SRDC_OK) {
                if (dec_len >= 4u && memcmp(dec, "BTP0", 4) == 0) {
                    G3dMatAnimSet set = {0};
                    if (g3d_parse_btp(dec, dec_len, &set) == SRDC_OK) {
                        if (nbtps == bcap) {
                            uint32_t nc = bcap ? bcap * 2u : 32u;
                            G3dMatAnimSet *nb = (G3dMatAnimSet *)realloc(btps, nc * sizeof(G3dMatAnimSet));
                            if (!nb) { g3d_matanim_free(&set); free(dec); ds_narc_free(&narc); rc = SRDC_ERR_NOMEM; goto cleanup; }
                            btps = nb; bcap = nc;
                        }
                        btps[nbtps++] = set;
                    }
                }
                free(dec);
            }
        }
        ds_narc_free(&narc);
    }

    const uint32_t nspecs = (uint32_t)(sizeof(kBossPalModels) / sizeof(kBossPalModels[0]));
    for (uint32_t si = 0; si < nspecs; si++) {
        const BossPalModelSpec *spec = &kBossPalModels[si];
        char apath[64], mpath[64];
        snprintf(apath, sizeof(apath), "narc/%s_act_lz7.narc", spec->arc);
        snprintf(mpath, sizeof(mpath), "mod/%s.nsbmd", spec->model);

        DsNarc arc;
        rc = ds_narc_open_rom(rom, apath, 1, &arc);
        if (rc != SRDC_OK) goto cleanup;

        uint8_t *raw = NULL;
        uint32_t rlen = 0;
        rc = srdc_nds_read_file(rom, mpath, &raw, &rlen);
        if (rc != SRDC_OK) { ds_narc_free(&arc); goto cleanup; }

        G3dBmd bmd;
        rc = g3d_parse_bmd(raw, rlen, &bmd);
        if (rc != SRDC_OK || !bmd.nmodels || !bmd.has_tex) {
            g3d_bmd_free(&bmd); free(raw); ds_narc_free(&arc);
            rc = (rc != SRDC_OK) ? rc : SRDC_ERR_FORMAT;
            goto cleanup;
        }

        uint32_t psize = bmd.tex.palette_size;
        uint8_t *own = (uint8_t *)malloc(psize ? psize : 1u);
        uint8_t *res0 = (uint8_t *)malloc(psize ? psize : 1u);
        uint8_t *res1 = (uint8_t *)malloc(psize ? psize : 1u);
        if (!own || !res0 || !res1) {
            free(own); free(res0); free(res1);
            g3d_bmd_free(&bmd); free(raw); ds_narc_free(&arc);
            rc = SRDC_ERR_NOMEM; goto cleanup;
        }
        memcpy(own, bmd.tex.palette_data, psize);

        uint8_t *res_arr[2] = { res0, res1 };
        for (int k = 0; k < 2; k++) {
            memcpy(res_arr[k], own, psize);
            for (uint32_t ci = 0; ci < spec->ncalls; ci++) {
                rc = apply_pal_call(arm9, a9len, ov0, ov0len, &arc, &bmd.tex,
                                    res_arr[k], psize, k, &spec->calls[ci], NULL, NULL);
                if (rc != SRDC_OK) break;
            }
            if (rc != SRDC_OK) break;
        }

        const uint8_t *res_const[2] = { res0, res1 };
        if (rc == SRDC_OK) {
            if (memcmp(res1, own, psize) == 0) {
                int both[2] = {0, 1};
                rc = write_bpl_for_stem(arm9, a9len, ov0, ov0len, &arc, spec, spec->stem,
                                        &bmd, own, res_const, both, 2, btps, nbtps, models_dir);
            } else {
                memcpy(bmd.tex.palette_data, res1, psize);
                G3dTexPalPair *pairs = NULL;
                uint32_t npairs = 0;
                rc = g3d_collect_pattern_pairs(&bmd.models[0], &bmd.tex, btps, nbtps, &pairs, &npairs);
                if (rc == SRDC_OK) {
                    DsBuf dcm = {0};
                    rc = convert_model_to_dcm(&bmd.models[0], &bmd.tex, pairs, npairs, &dcm, NULL);
                    free(pairs);
                    if (rc == SRDC_OK) {
                        char p1_stem[160], fn[192], fpath[1024];
                        snprintf(p1_stem, sizeof(p1_stem), "%s_p1", spec->stem);
                        snprintf(fn, sizeof(fn), "%s.dcm", p1_stem);
                        ds_path_join(fpath, sizeof(fpath), models_dir, fn);
                        rc = ds_write_file(fpath, dcm.data, dcm.len);
                        ds_buf_free(&dcm);
                        if (rc == SRDC_OK) {
                            int k0[1] = {0};
                            rc = write_bpl_for_stem(arm9, a9len, ov0, ov0len, &arc, spec, spec->stem,
                                                    &bmd, own, res_const, k0, 1, btps, nbtps, models_dir);
                        }
                        if (rc == SRDC_OK) {
                            int k1[1] = {1};
                            rc = write_bpl_for_stem(arm9, a9len, ov0, ov0len, &arc, spec, p1_stem,
                                                    &bmd, own, res_const, k1, 1, btps, nbtps, models_dir);
                        }
                    } else {
                        ds_buf_free(&dcm);
                    }
                }
            }
        }

        free(own); free(res0); free(res1);
        g3d_bmd_free(&bmd);
        free(raw);
        ds_narc_free(&arc);
        if (rc != SRDC_OK) goto cleanup;
    }

cleanup:
    for (uint32_t i = 0; i < nbtps; i++) g3d_matanim_free(&btps[i]);
    free(btps);
    srdc_free(ov0);
    srdc_free(arm9);
    return rc;
}

/* ============================================================================
 * Stage 3: Special-stage 3D models & animations (port of spdata.py:convert_models)
 * ============================================================================ */
static int convert_special_models(const SrdcNdsRom *rom, const char *out_dir) {
    char sp_dir[1024], md_dir[1024];
    ds_path_join(sp_dir, sizeof(sp_dir), out_dir, "special");
    ds_path_join(md_dir, sizeof(md_dir), sp_dir, "models");
    int rc = ds_mkdir_p(md_dir);
    if (rc != SRDC_OK) return rc;

    uint8_t *ss_btp = NULL, *ss_bta = NULL;
    uint32_t ss_btp_len = 0, ss_bta_len = 0;
    G3dMatAnimSet *btps = NULL;
    uint32_t nbtps = 0, bcap = 0;
    DsNarc ss_act = {0}, ss_pl = {0};

    rc = srdc_nds_read_file(rom, "mod/ss.nsbtp", &ss_btp, &ss_btp_len);
    if (rc != SRDC_OK) goto cleanup;
    rc = srdc_nds_read_file(rom, "mod/ss.nsbta", &ss_bta, &ss_bta_len);
    if (rc != SRDC_OK) goto cleanup;
    rc = ds_narc_open_rom(rom, "narc/ss_act_lz7.narc", 1, &ss_act);
    if (rc != SRDC_OK) goto cleanup;
    rc = ds_narc_open_rom(rom, "narc/ss_player_lz7.narc", 1, &ss_pl);
    if (rc != SRDC_OK) goto cleanup;

    /* btps = [parse_btp(mod/ss.nsbtp)] + [parse_btp(d) for d in ss_act if BTP0] */
    {
        G3dMatAnimSet set = {0};
        rc = g3d_parse_btp(ss_btp, ss_btp_len, &set);
        if (rc != SRDC_OK) goto cleanup;
        btps = (G3dMatAnimSet *)malloc(16u * sizeof(G3dMatAnimSet));
        if (!btps) { g3d_matanim_free(&set); rc = SRDC_ERR_NOMEM; goto cleanup; }
        bcap = 16u;
        btps[nbtps++] = set;
    }
    for (uint32_t i = 0; i < ss_act.count; i++) {
        uint8_t *dec = NULL;
        uint32_t dec_len = 0;
        if (ds_maybe_decompress(ss_act.buf + ss_act.entries[i].offset,
                                ss_act.entries[i].size, &dec, &dec_len) == SRDC_OK) {
            if (dec_len >= 4u && memcmp(dec, "BTP0", 4) == 0) {
                G3dMatAnimSet set = {0};
                if (g3d_parse_btp(dec, dec_len, &set) == SRDC_OK) {
                    if (nbtps == bcap) {
                        uint32_t nc = bcap * 2u;
                        G3dMatAnimSet *nb = (G3dMatAnimSet *)realloc(btps, nc * sizeof(G3dMatAnimSet));
                        if (!nb) { g3d_matanim_free(&set); free(dec); rc = SRDC_ERR_NOMEM; goto cleanup; }
                        btps = nb; bcap = nc;
                    }
                    btps[nbtps++] = set;
                }
            }
            free(dec);
        }
    }

    /* mod/ss_*.nsbmd */
    uint32_t nfiles = srdc_nds_file_count(rom);
    for (uint32_t fi = 0; fi < nfiles; fi++) {
        SrdcNdsFileEntry e;
        srdc_nds_get_file_entry(rom, fi, &e);
        size_t l = strlen(e.path);
        if (strncmp(e.path, "mod/ss_", 7) == 0 && l >= 6u && strcmp(e.path + l - 6u, ".nsbmd") == 0) {
            uint8_t *raw = NULL;
            uint32_t rlen = 0;
            rc = srdc_nds_read_file_id(rom, e.file_id, &raw, &rlen);
            if (rc != SRDC_OK) goto cleanup;
            char stem[256];
            replace_slashes_dd(e.path, stem, sizeof(stem));
            rc = convert_one_resource(stem, raw, rlen, md_dir, btps, nbtps);
            srdc_free(raw);
            if (rc != SRDC_OK) goto cleanup;
        }
    }

    /* mod/ss.nsbtp -> mod__ss.dcp, mod/ss.nsbta -> mod__ss.dct */
    rc = convert_one_resource("mod__ss.nsbtp", ss_btp, ss_btp_len, md_dir, btps, nbtps);
    if (rc != SRDC_OK) goto cleanup;
    rc = convert_one_resource("mod__ss.nsbta", ss_bta, ss_bta_len, md_dir, btps, nbtps);
    if (rc != SRDC_OK) goto cleanup;

    /* ss_player_lz7 & ss_act_lz7 */
    for (int ni = 0; ni < 2; ni++) {
        const DsNarc *arc = (ni == 0) ? &ss_pl : &ss_act;
        const char *aname = (ni == 0) ? "ss_player_lz7" : "ss_act_lz7";
        for (uint32_t mi = 0; mi < arc->count; mi++) {
            uint8_t *dec = NULL;
            uint32_t dec_len = 0;
            rc = ds_maybe_decompress(arc->buf + arc->entries[mi].offset,
                                     arc->entries[mi].size, &dec, &dec_len);
            if (rc != SRDC_OK) goto cleanup;
            if (dec_len >= 4u && (memcmp(dec, "BMD0", 4) == 0 || memcmp(dec, "BMA0", 4) == 0 ||
                                  memcmp(dec, "BTP0", 4) == 0 || memcmp(dec, "BTA0", 4) == 0 ||
                                  memcmp(dec, "BCA0", 4) == 0 || memcmp(dec, "BVA0", 4) == 0)) {
                char comb[384], stem[384];
                snprintf(comb, sizeof(comb), "narc/%s/%s", aname, arc->entries[mi].name);
                replace_slashes_dd(comb, stem, sizeof(stem));
                rc = convert_one_resource(stem, dec, dec_len, md_dir, btps, nbtps);
            }
            free(dec);
            if (rc != SRDC_OK) goto cleanup;
        }
    }

cleanup:
    ds_narc_free(&ss_pl);
    ds_narc_free(&ss_act);
    for (uint32_t i = 0; i < nbtps; i++) g3d_matanim_free(&btps[i]);
    free(btps);
    srdc_free(ss_bta);
    srdc_free(ss_btp);
    return rc;
}

/* ============================================================================
 * Public entry point
 * ============================================================================ */
int srdc_convert_models(const SrdcNdsRom *rom, const char *out_dir,
                        SrdcProgressFn cb, void *userdata) {
    if (!rom || !out_dir) return SRDC_ERR_ARG;

    char models_dir[1024];
    ds_path_join(models_dir, sizeof(models_dir), out_dir, "models");
    int rc = ds_mkdir_p(models_dir);
    if (rc != SRDC_OK) return rc;

    rc = batch_convert_rom_models(rom, models_dir, cb, userdata);
    if (rc != SRDC_OK) return rc;

    rc = write_zone5_models(rom, models_dir);
    if (rc != SRDC_OK) return rc;

    rc = write_boss_palette_models(rom, models_dir);
    if (rc != SRDC_OK) return rc;

    rc = convert_special_models(rom, out_dir);
    return rc;
}
