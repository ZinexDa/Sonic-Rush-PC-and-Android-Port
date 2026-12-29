/* Pure-C NitroSystem G3D resource & material-animation parser.
 * Exact port of tools/dreamcast/models/{g3d.py, matanim.py}. */
#include "g3d_conv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int g3d_py_round(double x) {
    double f = floor(x);
    double d = x - f;
    if (d > 0.5) return (int)f + 1;
    if (d < 0.5) return (int)f;
    int fi = (int)f;
    return (fi & 1) ? (fi + 1) : fi;
}

/* ============================================================================
 * NITRO file blocks & NNSG3dResDict reader
 * ============================================================================ */
static int find_block(const uint8_t *d, uint32_t len, const char magic4[4], uint32_t *out_off) {
    if (len < 16 || ds_rd16(d + 4) != 0xFEFFu) return SRDC_ERR_FORMAT;
    uint16_t hsize = ds_rd16(d + 12);
    uint16_t nblk  = ds_rd16(d + 14);
    for (uint16_t i = 0; i < nblk; i++) {
        uint32_t p = (uint32_t)hsize + 4u * i;
        if (p + 4u > len) return SRDC_ERR_FORMAT;
        uint32_t bo = ds_rd32(d + p);
        if (bo + 4u <= len && memcmp(d + bo, magic4, 4) == 0) {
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
} DictEnt;

static int read_dict(const uint8_t *d, uint32_t len, uint32_t off,
                     DictEnt **out_ents, uint32_t *out_n) {
    *out_ents = NULL; *out_n = 0;
    if (off + 8u > len || d[off] != 0) return SRDC_ERR_FORMAT;
    uint8_t num = d[off + 1];
    uint16_t ofs_entry = ds_rd16(d + off + 6);
    uint32_t eo = off + ofs_entry;
    if (eo + 4u > len) return SRDC_ERR_FORMAT;
    uint16_t size_unit = ds_rd16(d + eo);
    uint16_t ofs_name  = ds_rd16(d + eo + 2);
    if (num == 0) return SRDC_OK;
    DictEnt *ents = (DictEnt *)calloc(num, sizeof(DictEnt));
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
    *out_n = num;
    return SRDC_OK;
}

static void pivot_matrix(int pivot, int neg, int32_t a, int32_t b, int32_t m[9]) {
    memset(m, 0, 9 * sizeof(int32_t));
    if (pivot >= 0 && pivot < 9)
        m[pivot] = (neg & 1) ? -4096 : 4096;
    int pr = pivot / 3, pc = pivot % 3;
    int cells[4], nc = 0;
    for (int i = 0; i < 9; i++) {
        if (i / 3 != pr && i % 3 != pc && nc < 4) cells[nc++] = i;
    }
    if (nc == 4) {
        m[cells[0]] = a;
        m[cells[1]] = b;
        m[cells[2]] = (neg & 2) ? -b : b;
        m[cells[3]] = (neg & 4) ? -a : a;
    }
}

static void fx_cross(const int32_t a[3], const int32_t b[3], int32_t out[3]) {
    int64_t x = (int64_t)a[1] * b[2] - (int64_t)a[2] * b[1];
    int64_t y = (int64_t)a[2] * b[0] - (int64_t)a[0] * b[2];
    int64_t z = (int64_t)a[0] * b[1] - (int64_t)a[1] * b[0];
    out[0] = (int32_t)(x >= 0 ? (x >> 12) : ~((~x) >> 12));
    out[1] = (int32_t)(y >= 0 ? (y >> 12) : ~((~y) >> 12));
    out[2] = (int32_t)(z >= 0 ? (z >> 12) : ~((~z) >> 12));
}

static void fx_normalize(int32_t v[3]) {
    double n = sqrt((double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2]);
    if (n == 0.0) { v[0] = v[1] = v[2] = 0; return; }
    v[0] = g3d_py_round((double)v[0] * 4096.0 / n);
    v[1] = g3d_py_round((double)v[1] * 4096.0 / n);
    v[2] = g3d_py_round((double)v[2] * 4096.0 / n);
}

/* ============================================================================
 * BMD0 / MDL0 / TEX0 parser
 * ============================================================================ */
static int parse_sbc(const uint8_t *d, uint32_t off, uint32_t end,
                     G3dSbcOp **out_ops, uint32_t *out_n) {
    G3dSbcOp *ops = NULL;
    uint32_t n = 0, cap = 0;
    uint32_t p = off;
    while (p < end) {
        if (n == cap) {
            uint32_t nc = cap ? cap * 2u : 64u;
            G3dSbcOp *no = (G3dSbcOp *)realloc(ops, nc * sizeof(G3dSbcOp));
            if (!no) { free(ops); return SRDC_ERR_NOMEM; }
            ops = no; cap = nc;
        }
        G3dSbcOp *cur = &ops[n++];
        memset(cur, 0, sizeof(*cur));
        uint8_t b = d[p];
        uint8_t op = b & 0x1Fu, opt = b & 0xE0u;
        cur->op = op; cur->opt = opt;
        if (op == 0) {
            p += 1;
        } else if (op == 1) {
            p += 1;
            break;
        } else if (op == 2) {
            cur->a[0] = d[p + 1]; cur->a[1] = d[p + 2]; p += 3;
        } else if (op == 3 || op == 4 || op == 5) {
            cur->a[0] = d[p + 1]; p += 2;
        } else if (op == 6) {
            uint32_t ln = 4u + ((opt == 0x20 || opt == 0x40) ? 1u : (opt == 0x60 ? 2u : 0u));
            cur->a[0] = d[p + 1]; cur->a[1] = d[p + 2]; cur->a[2] = d[p + 3];
            if (opt == 0x20)      { cur->has_dst = 1; cur->dst = d[p + 4]; }
            else if (opt == 0x40) { cur->has_src = 1; cur->src = d[p + 4]; }
            else if (opt == 0x60) { cur->has_dst = 1; cur->dst = d[p + 4]; cur->has_src = 1; cur->src = d[p + 5]; }
            p += ln;
        } else if (op == 7 || op == 8) {
            uint32_t ln = 2u + ((opt == 0x20 || opt == 0x40) ? 1u : (opt == 0x60 ? 2u : 0u));
            cur->a[0] = d[p + 1];
            if (opt == 0x20)      { cur->has_dst = 1; cur->dst = d[p + 2]; }
            else if (opt == 0x40) { cur->has_src = 1; cur->src = d[p + 2]; }
            else if (opt == 0x60) { cur->has_dst = 1; cur->dst = d[p + 2]; cur->has_src = 1; cur->src = d[p + 3]; }
            p += ln;
        } else if (op == 9) {
            cur->dst = d[p + 1];
            cur->mix_num = d[p + 2];
            for (uint32_t i = 0; i < cur->mix_num && i < 32u; i++) {
                cur->mix[i].src   = d[p + 3 + 3 * i];
                cur->mix[i].node  = d[p + 4 + 3 * i];
                cur->mix[i].ratio = d[p + 5 + 3 * i];
            }
            p += 3u + 3u * cur->mix_num;
        } else if (op == 10) {
            p += 9;
        } else if (op == 11) {
            p += 1;
        } else if (op == 12 || op == 13) {
            cur->a[0] = d[p + 1]; cur->a[1] = d[p + 2]; p += 3;
        } else {
            free(ops);
            return SRDC_ERR_FORMAT;
        }
    }
    *out_ops = ops;
    *out_n = n;
    return SRDC_OK;
}

static void parse_node(const uint8_t *d, uint32_t o, G3dNode *n) {
    uint16_t flag = ds_rd16(d + o);
    int16_t m00 = ds_rds16(d + o + 2);
    uint32_t p = o + 4;
    n->flag = flag;
    n->has_trans = n->has_rot = n->has_scale = 0;
    if (!(flag & 1u)) {
        n->has_trans = 1;
        n->trans[0] = (int32_t)ds_rd32(d + p);
        n->trans[1] = (int32_t)ds_rd32(d + p + 4);
        n->trans[2] = (int32_t)ds_rd32(d + p + 8);
        p += 12;
    }
    if (!(flag & 2u)) {
        n->has_rot = 1;
        if (flag & 8u) {
            int16_t a = ds_rds16(d + p), b = ds_rds16(d + p + 2);
            pivot_matrix((flag >> 4) & 0xF, (flag >> 8) & 7, a, b, n->rot);
            p += 4;
        } else {
            n->rot[0] = m00;
            for (int i = 0; i < 8; i++) n->rot[1 + i] = ds_rds16(d + p + 2 * i);
            p += 16;
        }
    }
    if (!(flag & 4u)) {
        n->has_scale = 1;
        for (int i = 0; i < 3; i++) {
            n->scale[i]     = (int32_t)ds_rd32(d + p + 4 * i);
            n->inv_scale[i] = (int32_t)ds_rd32(d + p + 12 + 4 * i);
        }
    }
}

static void parse_material(const uint8_t *d, uint32_t o, G3dMaterial *m) {
    m->diff_amb  = ds_rd32(d + o + 4);
    m->spec_emi  = ds_rd32(d + o + 8);
    m->poly_attr = ds_rd32(d + o + 12);
    m->poly_mask = ds_rd32(d + o + 16);
    m->tex_param = ds_rd32(d + o + 20);
    m->tex_mask  = ds_rd32(d + o + 24);
    m->pltt_base = ds_rd16(d + o + 28);
    m->flag      = ds_rd16(d + o + 30);
    m->orig_w    = ds_rd16(d + o + 32);
    m->orig_h    = ds_rd16(d + o + 34);
    m->mag[0]    = (int32_t)ds_rd32(d + o + 36);
    m->mag[1]    = (int32_t)ds_rd32(d + o + 40);
    uint32_t p = o + 44;
    m->srt_scale[0] = 4096; m->srt_scale[1] = 4096;
    m->srt_rot[0]   = 0;    m->srt_rot[1]   = 4096;
    m->srt_trans[0] = 0;    m->srt_trans[1] = 0;
    if (!(m->flag & 2u)) {
        m->srt_scale[0] = (int32_t)ds_rd32(d + p);
        m->srt_scale[1] = (int32_t)ds_rd32(d + p + 4);
        p += 8;
    }
    if (!(m->flag & 4u)) {
        m->srt_rot[0] = ds_rds16(d + p);
        m->srt_rot[1] = ds_rds16(d + p + 2);
        p += 4;
    }
    if (!(m->flag & 8u)) {
        m->srt_trans[0] = (int32_t)ds_rd32(d + p);
        m->srt_trans[1] = (int32_t)ds_rd32(d + p + 4);
    }
}

static int parse_model(const uint8_t *d, uint32_t len, uint32_t mo, const char *name, G3dModel *m) {
    memset(m, 0, sizeof(*m));
    snprintf(m->name, sizeof(m->name), "%s", name);
    if (mo + 64u > len) return SRDC_ERR_FORMAT;
    uint32_t msize   = ds_rd32(d + mo + 0);
    uint32_t ofs_sbc = ds_rd32(d + mo + 4);
    uint32_t ofs_mat = ds_rd32(d + mo + 8);
    uint32_t ofs_shp = ds_rd32(d + mo + 12);
    uint32_t ofs_evp = ds_rd32(d + mo + 16);

    uint32_t io = mo + 20u;
    m->sbc_type         = d[io + 0];
    m->scaling_rule     = d[io + 1];
    m->texmtx_mode      = d[io + 2];
    m->num_node         = d[io + 3];
    m->num_mat          = d[io + 4];
    m->num_shp          = d[io + 5];
    m->first_unused_mtx = d[io + 6];
    m->pos_scale        = (int32_t)ds_rd32(d + io + 8);
    m->inv_pos_scale    = (int32_t)ds_rd32(d + io + 12);
    m->num_vertex       = ds_rd16(d + io + 16);
    m->num_polygon      = ds_rd16(d + io + 18);
    m->num_triangle     = ds_rd16(d + io + 20);
    m->num_quad         = ds_rd16(d + io + 22);

    /* Nodes */
    uint32_t no = io + 44u;
    DictEnt *nd = NULL; uint32_t nn = 0;
    int rc = read_dict(d, len, no, &nd, &nn);
    if (rc != SRDC_OK) return rc;
    m->nnodes = nn;
    if (nn > 0) {
        m->nodes = (G3dNode *)calloc(nn, sizeof(G3dNode));
        if (!m->nodes) { free(nd); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < nn; i++) {
            memcpy(m->nodes[i].name, nd[i].name, 17);
            parse_node(d, no + ds_rd32(d + nd[i].data_off), &m->nodes[i]);
        }
    }
    free(nd);

    /* SBC */
    rc = parse_sbc(d, mo + ofs_sbc, mo + ofs_mat, &m->sbc, &m->nsbc);
    if (rc != SRDC_OK) return rc;

    /* Materials */
    uint32_t mat_o = mo + ofs_mat;
    uint16_t ofs_t2m = ds_rd16(d + mat_o);
    uint16_t ofs_p2m = ds_rd16(d + mat_o + 2);
    DictEnt *md = NULL; uint32_t nm = 0;
    rc = read_dict(d, len, mat_o + 4u, &md, &nm);
    if (rc != SRDC_OK) return rc;
    m->nmats = nm;
    if (nm > 0) {
        m->mats = (G3dMaterial *)calloc(nm, sizeof(G3dMaterial));
        if (!m->mats) { free(md); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < nm; i++) {
            memcpy(m->mats[i].name, md[i].name, 17);
            parse_material(d, mat_o + ds_rd32(d + md[i].data_off), &m->mats[i]);
        }
    }
    free(md);

    for (int kind = 0; kind < 2; kind++) {
        uint16_t ofs = kind ? ofs_p2m : ofs_t2m;
        DictEnt *td = NULL; uint32_t nt = 0;
        if (read_dict(d, len, mat_o + ofs, &td, &nt) == SRDC_OK) {
            for (uint32_t i = 0; i < nt; i++) {
                uint16_t lo = ds_rd16(d + td[i].data_off);
                uint8_t num = d[td[i].data_off + 2];
                for (uint8_t k = 0; k < num; k++) {
                    uint8_t mi = d[mat_o + lo + k];
                    if (mi < m->nmats) {
                        if (kind == 0) memcpy(m->mats[mi].texture, td[i].name, 17);
                        else           memcpy(m->mats[mi].palette, td[i].name, 17);
                    }
                }
            }
            free(td);
        }
    }

    /* Shapes */
    uint32_t shp_o = mo + ofs_shp;
    DictEnt *sd = NULL; uint32_t ns = 0;
    rc = read_dict(d, len, shp_o, &sd, &ns);
    if (rc != SRDC_OK) return rc;
    m->nshapes = ns;
    if (ns > 0) {
        m->shapes = (G3dShape *)calloc(ns, sizeof(G3dShape));
        if (!m->shapes) { free(sd); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < ns; i++) {
            uint32_t so = shp_o + ds_rd32(d + sd[i].data_off);
            memcpy(m->shapes[i].name, sd[i].name, 17);
            m->shapes[i].flag   = ds_rd32(d + so + 4);
            uint32_t ofs_dl     = ds_rd32(d + so + 8);
            uint32_t size_dl    = ds_rd32(d + so + 12);
            m->shapes[i].dl     = d + so + ofs_dl;
            m->shapes[i].dl_len = size_dl;
        }
    }
    free(sd);

    /* Envelope matrices */
    if (ofs_evp && ofs_evp < msize) {
        uint32_t nev = (msize - ofs_evp) / 84u;
        if (nev > m->num_node) nev = m->num_node;
        if (nev > 0) {
            m->evp = (G3dEvp *)calloc(nev, sizeof(G3dEvp));
            if (!m->evp) return SRDC_ERR_NOMEM;
            m->nevp = nev;
            for (uint32_t i = 0; i < nev; i++) {
                uint32_t eo = mo + ofs_evp + 84u * i;
                for (int k = 0; k < 12; k++) m->evp[i].m[k] = (int32_t)ds_rd32(d + eo + 4 * k);
                for (int k = 0; k < 9; k++)  m->evp[i].n[k] = (int32_t)ds_rd32(d + eo + 48 + 4 * k);
            }
        }
    }
    return SRDC_OK;
}

static int parse_tex0(const uint8_t *d, uint32_t len, uint32_t to, G3dTexBlk *tb) {
    static const uint8_t kBpp[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    memset(tb, 0, sizeof(*tb));
    if (to + 0x3Cu > len) return SRDC_ERR_FORMAT;
    uint16_t tex_dict  = ds_rd16(d + to + 0x0E);
    uint32_t tex_ofs   = ds_rd32(d + to + 0x14);
    uint32_t c_ofs     = ds_rd32(d + to + 0x20);
    uint32_t c_idx_ofs = ds_rd32(d + to + 0x24);
    uint32_t pl_size   = ds_rd32(d + to + 0x30) << 3;
    uint16_t pl_dict   = ds_rd16(d + to + 0x34);
    uint32_t pl_ofs    = ds_rd32(d + to + 0x38);

    DictEnt *td = NULL; uint32_t nt = 0;
    int rc = read_dict(d, len, to + tex_dict, &td, &nt);
    if (rc != SRDC_OK) return rc;
    tb->ntextures = nt;
    if (nt > 0) {
        tb->textures = (G3dTex *)calloc(nt, sizeof(G3dTex));
        if (!tb->textures) { free(td); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < nt; i++) {
            uint32_t param = ds_rd32(d + td[i].data_off);
            uint32_t extra = ds_rd32(d + td[i].data_off + 4);
            uint8_t fmt = (uint8_t)((param >> 26) & 7u);
            uint16_t w = (uint16_t)(8u << ((param >> 20) & 7u));
            uint16_t h = (uint16_t)(8u << ((param >> 23) & 7u));
            uint32_t off = (param & 0xFFFFu) << 3;
            uint32_t nbytes = ((uint32_t)w * h * kBpp[fmt]) / 8u;
            G3dTex *t = &tb->textures[i];
            memcpy(t->name, td[i].name, 17);
            t->param = param; t->format = fmt; t->width = w; t->height = h;
            t->color0_transparent = (param & (1u << 29)) != 0;
            t->orig_w = (uint16_t)(extra & 0x7FFu);
            t->orig_h = (uint16_t)((extra >> 11) & 0x3FFu);
            if (fmt == 5) {
                uint32_t doff = to + c_ofs + off;
                uint32_t ioff = to + c_idx_ofs + off / 2u;
                t->data = (doff <= len) ? (d + doff) : d;
                t->data_len = (doff + nbytes <= len) ? nbytes : (doff < len ? len - doff : 0);
                t->index = (ioff <= len) ? (d + ioff) : d;
                t->index_len = (ioff + nbytes / 2u <= len) ? (nbytes / 2u) : (ioff < len ? len - ioff : 0);
            } else {
                uint32_t doff = to + tex_ofs + off;
                t->data = (doff <= len) ? (d + doff) : d;
                t->data_len = (doff + nbytes <= len) ? nbytes : (doff < len ? len - doff : 0);
            }
        }
    }
    free(td);

    if (to + pl_ofs <= len) {
        uint32_t avail = len - (to + pl_ofs);
        if (pl_size > avail) pl_size = avail;
        tb->palette_size = pl_size;
        tb->palette_data = (uint8_t *)malloc(pl_size ? pl_size : 1u);
        if (!tb->palette_data) return SRDC_ERR_NOMEM;
        if (pl_size > 0) memcpy(tb->palette_data, d + to + pl_ofs, pl_size);
    }

    DictEnt *pd = NULL; uint32_t np = 0;
    rc = read_dict(d, len, to + pl_dict, &pd, &np);
    if (rc != SRDC_OK) return rc;
    tb->npalettes = np;
    if (np > 0) {
        tb->palettes = (G3dPal *)calloc(np, sizeof(G3dPal));
        if (!tb->palettes) { free(pd); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < np; i++) {
            memcpy(tb->palettes[i].name, pd[i].name, 17);
            tb->palettes[i].offset = (uint32_t)ds_rd16(d + pd[i].data_off) << 3;
            tb->palettes[i].flag   = ds_rd16(d + pd[i].data_off + 2);
        }
    }
    free(pd);
    return SRDC_OK;
}

int g3d_parse_bmd(const uint8_t *d, uint32_t len, G3dBmd *out) {
    memset(out, 0, sizeof(*out));
    if (!d || len < 16) return SRDC_ERR_FORMAT;
    if (memcmp(d, "BMD0", 4) != 0 && memcmp(d, "BTX0", 4) != 0) return SRDC_ERR_FORMAT;

    uint32_t bo = 0;
    if (find_block(d, len, "MDL0", &bo) == SRDC_OK) {
        DictEnt *md = NULL; uint32_t nm = 0;
        int rc = read_dict(d, len, bo + 8u, &md, &nm);
        if (rc != SRDC_OK) return rc;
        out->nmodels = nm;
        if (nm > 0) {
            out->models = (G3dModel *)calloc(nm, sizeof(G3dModel));
            if (!out->models) { free(md); return SRDC_ERR_NOMEM; }
            for (uint32_t i = 0; i < nm; i++) {
                rc = parse_model(d, len, bo + ds_rd32(d + md[i].data_off), md[i].name, &out->models[i]);
                if (rc != SRDC_OK) { free(md); g3d_bmd_free(out); return rc; }
            }
        }
        free(md);
    }
    if (find_block(d, len, "TEX0", &bo) == SRDC_OK) {
        int rc = parse_tex0(d, len, bo, &out->tex);
        if (rc != SRDC_OK) { g3d_bmd_free(out); return rc; }
        out->has_tex = 1;
    }
    return SRDC_OK;
}

void g3d_bmd_free(G3dBmd *b) {
    if (!b) return;
    for (uint32_t i = 0; i < b->nmodels; i++) {
        free(b->models[i].nodes);
        free(b->models[i].sbc);
        free(b->models[i].mats);
        free(b->models[i].shapes);
        free(b->models[i].evp);
    }
    free(b->models);
    free(b->tex.textures);
    free(b->tex.palettes);
    free(b->tex.palette_data);
    memset(b, 0, sizeof(*b));
}

const G3dTex *g3d_find_tex(const G3dTexBlk *tb, const char *name) {
    if (!tb || !name || !name[0]) return NULL;
    for (uint32_t i = 0; i < tb->ntextures; i++)
        if (strcmp(tb->textures[i].name, name) == 0) return &tb->textures[i];
    return NULL;
}

const G3dPal *g3d_find_pal(const G3dTexBlk *tb, const char *name) {
    if (!tb || !name || !name[0]) return NULL;
    for (uint32_t i = 0; i < tb->npalettes; i++)
        if (strcmp(tb->palettes[i].name, name) == 0) return &tb->palettes[i];
    return NULL;
}

/* ============================================================================
 * DS texture decoder (g3d.py decode_texture)
 * ============================================================================ */
static void pal_lookup(const uint8_t *pd, uint32_t plen, uint32_t poff, uint32_t idx, uint8_t rgb[3]) {
    uint32_t o = poff + 2u * idx;
    if (o + 2u > plen) { rgb[0] = 255; rgb[1] = 0; rgb[2] = 255; return; }
    g3d_rgb555(ds_rd16(pd + o), rgb);
}

int g3d_decode_texture(const G3dTex *t, const uint8_t *pal_data, uint32_t pal_len,
                       uint32_t pal_off, uint8_t **out_rgba) {
    uint32_t w = t->width, h = t->height, npx = w * h;
    uint8_t *out = (uint8_t *)calloc((size_t)npx * 4u, 1);
    if (!out) return SRDC_ERR_NOMEM;
    const uint8_t *raw = t->data;

    if (t->format == 7) {
        for (uint32_t i = 0; i < npx; i++) {
            uint16_t c = (2u * i + 2u <= t->data_len) ? ds_rd16(raw + 2u * i) : 0u;
            g3d_rgb555(c, out + 4u * i);
            out[4u * i + 3u] = (c & 0x8000u) ? 255u : 0u;
        }
    } else if (t->format == 2 || t->format == 3 || t->format == 4) {
        uint32_t bpp = (t->format == 2) ? 2u : (t->format == 3 ? 4u : 8u);
        uint32_t per = 8u / bpp;
        uint32_t mask = (1u << bpp) - 1u;
        uint8_t lut[256][3];
        for (uint32_t i = 0; i < (1u << bpp); i++) pal_lookup(pal_data, pal_len, pal_off, i, lut[i]);
        for (uint32_t i = 0; i < npx; i++) {
            uint32_t bi = i / per;
            uint8_t b = (bi < t->data_len) ? raw[bi] : 0u;
            uint32_t idx = (b >> ((i % per) * bpp)) & mask;
            out[4u * i + 0] = lut[idx][0];
            out[4u * i + 1] = lut[idx][1];
            out[4u * i + 2] = lut[idx][2];
            out[4u * i + 3] = (idx == 0 && t->color0_transparent) ? 0u : 255u;
        }
    } else if (t->format == 1 || t->format == 6) {
        uint32_t ib = (t->format == 1) ? 5u : 3u;
        uint8_t lut[32][3];
        for (uint32_t i = 0; i < (1u << ib); i++) pal_lookup(pal_data, pal_len, pal_off, i, lut[i]);
        for (uint32_t i = 0; i < npx; i++) {
            uint8_t v = (i < t->data_len) ? raw[i] : 0u;
            uint32_t idx = v & ((1u << ib) - 1u);
            uint32_t a = v >> ib;
            uint8_t a8 = (t->format == 1)
                ? (uint8_t)((((a << 2) | (a >> 1)) * 255u) / 31u)
                : (uint8_t)((a * 255u) / 31u);
            out[4u * i + 0] = lut[idx][0];
            out[4u * i + 1] = lut[idx][1];
            out[4u * i + 2] = lut[idx][2];
            out[4u * i + 3] = a8;
        }
    } else if (t->format == 5) {
        uint32_t bw = w / 4u;
        uint32_t nblk = t->data_len / 4u;
        for (uint32_t blk = 0; blk < nblk; blk++) {
            uint32_t bits = ds_rd32(raw + 4u * blk);
            uint16_t pi = (2u * blk + 2u <= t->index_len) ? ds_rd16(t->index + 2u * blk) : 0u;
            uint32_t base = (uint32_t)(pi & 0x3FFFu) * 2u;
            uint32_t mode = pi >> 14;
            uint8_t cols[4][4];
            memset(cols, 0, sizeof(cols));
            pal_lookup(pal_data, pal_len, pal_off, base, cols[0]); cols[0][3] = 255;
            pal_lookup(pal_data, pal_len, pal_off, base + 1u, cols[1]); cols[1][3] = 255;
            if (mode == 0) {
                pal_lookup(pal_data, pal_len, pal_off, base + 2u, cols[2]); cols[2][3] = 255;
            } else if (mode == 1) {
                for (int c = 0; c < 3; c++) cols[2][c] = (uint8_t)((cols[0][c] + cols[1][c]) / 2u);
                cols[2][3] = 255;
            } else if (mode == 2) {
                pal_lookup(pal_data, pal_len, pal_off, base + 2u, cols[2]); cols[2][3] = 255;
                pal_lookup(pal_data, pal_len, pal_off, base + 3u, cols[3]); cols[3][3] = 255;
            } else {
                for (int c = 0; c < 3; c++) {
                    cols[2][c] = (uint8_t)((5u * cols[0][c] + 3u * cols[1][c]) / 8u);
                    cols[3][c] = (uint8_t)((3u * cols[0][c] + 5u * cols[1][c]) / 8u);
                }
                cols[2][3] = cols[3][3] = 255;
            }
            uint32_t by = blk / bw, bx = blk % bw;
            for (uint32_t k = 0; k < 16u; k++) {
                uint32_t y = by * 4u + (k / 4u), x = bx * 4u + (k % 4u);
                if (y < h && x < w) {
                    uint32_t ci = (bits >> (2u * k)) & 3u;
                    memcpy(out + 4u * (y * w + x), cols[ci], 4);
                }
            }
        }
    } else {
        free(out);
        return SRDC_ERR_FORMAT;
    }
    *out_rgba = out;
    return SRDC_OK;
}

/* ============================================================================
 * GE Display List decoder (g3d.py decode_dl)
 * ============================================================================ */
static int ge_param_count(uint8_t c) {
    switch (c) {
        case 0x00: case 0x11: case 0x15: case 0x41: return 0;
        case 0x10: case 0x12: case 0x13: case 0x14:
        case 0x20: case 0x21: case 0x22: case 0x24:
        case 0x25: case 0x26: case 0x27: case 0x28:
        case 0x29: case 0x2A: case 0x2B: case 0x30:
        case 0x31: case 0x32: case 0x33: case 0x40:
        case 0x50: case 0x60: case 0x72: return 1;
        case 0x23: case 0x71: return 2;
        case 0x1B: case 0x1C: case 0x70: return 3;
        case 0x1A: return 9;
        case 0x17: case 0x19: return 12;
        case 0x16: case 0x18: return 16;
        case 0x34: return 32;
        default: return -1;
    }
}

void g3d_dl_free(G3dDlPrim *prims, uint32_t nprims) {
    if (!prims) return;
    for (uint32_t i = 0; i < nprims; i++) free(prims[i].verts);
    free(prims);
}

int g3d_decode_dl(const uint8_t *dl, uint32_t dl_len, int32_t initial_mtx,
                  G3dDlPrim **out_prims, uint32_t *out_nprims) {
    *out_prims = NULL; *out_nprims = 0;
    G3dDlPrim *prims = NULL;
    uint32_t nprims = 0, cap_prims = 0;
    uint32_t cur_cap = 0;
    int32_t cur_idx = -1;

    int32_t mtx = initial_mtx;
    int32_t pos[3] = {0, 0, 0};
    int16_t uv[2] = {0, 0};
    int has_nrm = 0, has_col = 0;
    int16_t nrm[3] = {0, 0, 0};
    uint16_t col = 0;

    uint32_t p = 0;
    while (p + 4u <= dl_len) {
        uint8_t cmds[4] = {dl[p], dl[p + 1], dl[p + 2], dl[p + 3]};
        p += 4u;
        for (int ci = 0; ci < 4; ci++) {
            uint8_t c = cmds[ci];
            int k = ge_param_count(c);
            if (k < 0 || p + 4u * (uint32_t)k > dl_len) {
                g3d_dl_free(prims, nprims);
                return SRDC_ERR_FORMAT;
            }
            uint32_t prm0 = (k >= 1) ? ds_rd32(dl + p) : 0u;
            uint32_t prm1 = (k >= 2) ? ds_rd32(dl + p + 4u) : 0u;
            p += 4u * (uint32_t)k;
            if (c == 0) continue;

            if (c == 0x14) {
                mtx = (int32_t)(prm0 & 0x1Fu);
            } else if (c == 0x40) {
                if (nprims == cap_prims) {
                    uint32_t nc = cap_prims ? cap_prims * 2u : 16u;
                    G3dDlPrim *np = (G3dDlPrim *)realloc(prims, nc * sizeof(G3dDlPrim));
                    if (!np) { g3d_dl_free(prims, nprims); return SRDC_ERR_NOMEM; }
                    prims = np; cap_prims = nc;
                }
                cur_idx = (int32_t)nprims++;
                prims[cur_idx].type = (uint8_t)(prm0 & 3u);
                prims[cur_idx].verts = NULL;
                prims[cur_idx].nverts = 0;
                cur_cap = 0;
            } else if (c == 0x41) {
                cur_idx = -1;
            } else if (c == 0x20) {
                has_col = 1;
                col = (uint16_t)(prm0 & 0x7FFFu);
            } else if (c == 0x21) {
                has_nrm = 1;
                nrm[0] = (int16_t)g3d_sext(prm0, 10);
                nrm[1] = (int16_t)g3d_sext(prm0 >> 10, 10);
                nrm[2] = (int16_t)g3d_sext(prm0 >> 20, 10);
            } else if (c == 0x22) {
                uv[0] = (int16_t)g3d_sext(prm0, 16);
                uv[1] = (int16_t)g3d_sext(prm0 >> 16, 16);
            } else if (c >= 0x23 && c <= 0x28) {
                if (c == 0x23) {
                    pos[0] = g3d_sext(prm0, 16);
                    pos[1] = g3d_sext(prm0 >> 16, 16);
                    pos[2] = g3d_sext(prm1, 16);
                } else if (c == 0x24) {
                    pos[0] = g3d_sext(prm0, 10) * 64;
                    pos[1] = g3d_sext(prm0 >> 10, 10) * 64;
                    pos[2] = g3d_sext(prm0 >> 20, 10) * 64;
                } else if (c == 0x25) {
                    pos[0] = g3d_sext(prm0, 16);
                    pos[1] = g3d_sext(prm0 >> 16, 16);
                } else if (c == 0x26) {
                    pos[0] = g3d_sext(prm0, 16);
                    pos[2] = g3d_sext(prm0 >> 16, 16);
                } else if (c == 0x27) {
                    pos[1] = g3d_sext(prm0, 16);
                    pos[2] = g3d_sext(prm0 >> 16, 16);
                } else if (c == 0x28) {
                    pos[0] = g3d_sext((uint32_t)(pos[0] + g3d_sext(prm0, 10)), 16);
                    pos[1] = g3d_sext((uint32_t)(pos[1] + g3d_sext(prm0 >> 10, 10)), 16);
                    pos[2] = g3d_sext((uint32_t)(pos[2] + g3d_sext(prm0 >> 20, 10)), 16);
                }
                if (cur_idx < 0) { g3d_dl_free(prims, nprims); return SRDC_ERR_FORMAT; }
                G3dDlPrim *pr = &prims[cur_idx];
                if (pr->nverts == cur_cap) {
                    uint32_t nc = cur_cap ? cur_cap * 2u : 32u;
                    G3dDlVert *nv = (G3dDlVert *)realloc(pr->verts, nc * sizeof(G3dDlVert));
                    if (!nv) { g3d_dl_free(prims, nprims); return SRDC_ERR_NOMEM; }
                    pr->verts = nv; cur_cap = nc;
                }
                G3dDlVert *v = &pr->verts[pr->nverts++];
                memcpy(v->pos, pos, sizeof(pos));
                v->mtx = mtx;
                v->uv[0] = uv[0]; v->uv[1] = uv[1];
                v->has_nrm = has_nrm;
                memcpy(v->nrm, nrm, sizeof(nrm));
                v->has_col = has_col;
                v->col = col;
            }
        }
    }
    *out_prims = prims;
    *out_nprims = nprims;
    return SRDC_OK;
}

/* ============================================================================
 * BCA0 joint animation parser (g3d.py JointAnim)
 * ============================================================================ */
int g3d_parse_bca(const uint8_t *d, uint32_t len, G3dJointAnim **out_anims, uint32_t *out_n) {
    *out_anims = NULL; *out_n = 0;
    if (!d || len < 16 || memcmp(d, "BCA0", 4) != 0) return SRDC_ERR_FORMAT;
    uint32_t bo = 0;
    int rc = find_block(d, len, "JNT0", &bo);
    if (rc != SRDC_OK) return rc;
    DictEnt *ad = NULL; uint32_t na = 0;
    rc = read_dict(d, len, bo + 8u, &ad, &na);
    if (rc != SRDC_OK) return rc;

    G3dJointAnim *anims = (G3dJointAnim *)calloc(na ? na : 1u, sizeof(G3dJointAnim));
    if (!anims) { free(ad); return SRDC_ERR_NOMEM; }
    for (uint32_t i = 0; i < na; i++) {
        uint32_t o = bo + ds_rd32(d + ad[i].data_off);
        G3dJointAnim *a = &anims[i];
        a->d = d; a->d_len = len; a->o = o;
        memcpy(a->name, ad[i].name, 17);
        a->num_frame = ds_rd16(d + o + 4);
        a->num_node  = ds_rd16(d + o + 6);
        a->flag      = ds_rd32(d + o + 8);
        a->ofs_rot3  = ds_rd32(d + o + 12);
        a->ofs_rot5  = ds_rd32(d + o + 16);
        if (a->num_node > 0) {
            a->ofs_tag = (uint16_t *)malloc(a->num_node * sizeof(uint16_t));
            if (!a->ofs_tag) { free(ad); g3d_bca_free(anims, na); return SRDC_ERR_NOMEM; }
            for (uint32_t k = 0; k < a->num_node; k++)
                a->ofs_tag[k] = ds_rd16(d + o + 20u + 2u * k);
        }
    }
    free(ad);
    *out_anims = anims;
    *out_n = na;
    return SRDC_OK;
}

void g3d_bca_free(G3dJointAnim *anims, uint32_t n) {
    if (!anims) return;
    for (uint32_t i = 0; i < n; i++) free(anims[i].ofs_tag);
    free(anims);
}

static int32_t bca_track_val(const G3dJointAnim *a, uint32_t info, uint32_t ofs, uint32_t frame, int is_scale) {
    const uint8_t *d = a->d;
    uint32_t base = a->o + ofs;
    uint32_t step = info & 0xC0000000u;
    uint32_t last = (info & 0x1FFF0000u) >> 16;
    int f16 = (info & 0x20000000u) != 0;

    #define GET_V(I) (is_scale \
        ? (f16 ? (int32_t)ds_rds16(d + base + 4u * (I)) : (int32_t)ds_rd32(d + base + 8u * (I))) \
        : (f16 ? (int32_t)ds_rds16(d + base + 2u * (I)) : (int32_t)ds_rd32(d + base + 4u * (I))))

    #define AVG2(A, B) (is_scale ? g3d_asr32((A) + (B), 1) : (f16 ? g3d_asr32((A) + (B), 1) : (g3d_asr32((A), 1) + g3d_asr32((B), 1))))
    #define AVG3(A, B) g3d_asr32((A) * 3 + (B), 2)

    if (step == 0x40000000u) {
        if (frame & 1u) {
            if (frame > last) return GET_V((last >> 1) + 1u);
            uint32_t i0 = frame >> 1;
            int32_t v0 = GET_V(i0), v1 = GET_V(i0 + 1u);
            return AVG2(v0, v1);
        }
        return GET_V(frame >> 1);
    }
    if (step == 0x80000000u) {
        if (frame & 3u) {
            if (frame > last) return GET_V((frame & 3u) + (last >> 2));
            if (frame & 1u) {
                uint32_t i0, i1;
                if (frame & 2u) { i1 = frame >> 2; i0 = i1 + 1u; }
                else            { i0 = frame >> 2; i1 = i0 + 1u; }
                int32_t v0 = GET_V(i0), v1 = GET_V(i1);
                return AVG3(v0, v1);
            }
            uint32_t i0 = frame >> 2;
            int32_t v0 = GET_V(i0), v1 = GET_V(i0 + 1u);
            return AVG2(v0, v1);
        }
        return GET_V(frame >> 2);
    }
    return GET_V(frame);
    #undef GET_V
    #undef AVG2
    #undef AVG3
}

static int bca_rot_by_idx(const G3dJointAnim *a, uint16_t v, int32_t m[9]) {
    const uint8_t *d = a->d;
    if (v & 0x8000u) {
        uint32_t o = a->o + a->ofs_rot3 + (uint32_t)(v & 0x7FFFu) * 6u;
        uint16_t info = ds_rd16(d + o);
        int16_t pa = ds_rds16(d + o + 2), pb = ds_rds16(d + o + 4);
        pivot_matrix(info & 0xF, (info >> 4) & 7, pa, pb, m);
        return 0;
    }
    uint32_t o = a->o + a->ofs_rot5 + (uint32_t)(v & 0x7FFFu) * 10u;
    int16_t r[5];
    for (int i = 0; i < 5; i++) r[i] = ds_rds16(d + o + 2 * i);
    memset(m, 0, 9 * sizeof(int32_t));
    uint32_t vv = (uint32_t)(r[4] & 7);
    m[4] = g3d_asr32(r[4], 3);
    vv = (vv << 3) | (uint32_t)(r[0] & 7); m[0] = g3d_asr32(r[0], 3);
    vv = (vv << 3) | (uint32_t)(r[1] & 7); m[1] = g3d_asr32(r[1], 3);
    vv = (vv << 3) | (uint32_t)(r[2] & 7); m[2] = g3d_asr32(r[2], 3);
    vv = (vv << 3) | (uint32_t)(r[3] & 7); m[3] = g3d_asr32(r[3], 3);
    m[5] = g3d_sext(vv, 13);
    return 1;
}

static void bca_rot_get(const G3dJointAnim *a, uint32_t base, uint32_t i, int32_t m[9]) {
    if (bca_rot_by_idx(a, ds_rd16(a->d + base + 2u * i), m))
        fx_cross(m, m + 3, m + 6);
}

static void bca_rot_blend(const G3dJointAnim *a, uint32_t base, uint32_t i0, uint32_t i1, int32_t w0, int32_t m[9]) {
    int32_t t[9];
    int r0 = bca_rot_by_idx(a, ds_rd16(a->d + base + 2u * i0), m);
    int r1 = bca_rot_by_idx(a, ds_rd16(a->d + base + 2u * i1), t);
    for (int k = 0; k < 9; k++) m[k] = m[k] * w0 + t[k];
    fx_normalize(m);
    fx_normalize(m + 3);
    if (!(r0 || r1)) fx_normalize(m + 6);
    else             fx_cross(m, m + 3, m + 6);
}

static void bca_rot(const G3dJointAnim *a, uint32_t info, uint32_t ofs, uint32_t frame, int32_t m[9]) {
    uint32_t base = a->o + ofs;
    uint32_t step = info & 0xC0000000u;
    uint32_t last = (info & 0x1FFF0000u) >> 16;
    if (step == 0x40000000u) {
        if (frame & 1u) {
            if (frame > last) { bca_rot_get(a, base, (last >> 1) + 1u, m); return; }
            bca_rot_blend(a, base, frame >> 1, (frame >> 1) + 1u, 1, m);
            return;
        }
        bca_rot_get(a, base, frame >> 1, m);
        return;
    }
    if (step == 0x80000000u) {
        if (frame & 3u) {
            if (frame > last) { bca_rot_get(a, base, (frame & 3u) + (last >> 2), m); return; }
            if (frame & 1u) {
                uint32_t i0, i1;
                if (frame & 2u) { i1 = frame >> 2; i0 = i1 + 1u; }
                else            { i0 = frame >> 2; i1 = i0 + 1u; }
                bca_rot_blend(a, base, i0, i1, 3, m);
                return;
            }
            bca_rot_blend(a, base, frame >> 2, (frame >> 2) + 1u, 1, m);
            return;
        }
        bca_rot_get(a, base, frame >> 2, m);
        return;
    }
    bca_rot_get(a, base, frame, m);
}

void g3d_bca_node_frame(const G3dJointAnim *a, uint32_t node, uint32_t frame, G3dNodePose *out) {
    memset(out, 0, sizeof(*out));
    const uint8_t *d = a->d;
    uint32_t o = a->o + a->ofs_tag[node];
    uint32_t tag = ds_rd32(d + o);
    uint32_t p = o + 4u;
    if (tag & 1u) {
        out->identity = 1;
        out->t_kind = out->r_kind = out->s_kind = 1;
        return;
    }
    if (!(tag & 6u)) {
        out->t_kind = 2;
        static const uint32_t bits[3] = {8u, 0x10u, 0x20u};
        for (int k = 0; k < 3; k++) {
            if (tag & bits[k]) {
                out->trans[k] = (int32_t)ds_rd32(d + p);
                p += 4u;
            } else {
                out->trans[k] = bca_track_val(a, ds_rd32(d + p), ds_rd32(d + p + 4u), frame, 0);
                p += 8u;
            }
        }
    } else if (tag & 2u) {
        out->t_kind = 1;
    }

    if (!(tag & 0xC0u)) {
        out->r_kind = 2;
        if (!(tag & 0x100u)) {
            bca_rot(a, ds_rd32(d + p), ds_rd32(d + p + 4u), frame, out->rot);
            p += 8u;
        } else {
            if (bca_rot_by_idx(a, (uint16_t)(ds_rd32(d + p) & 0xFFFFu), out->rot))
                fx_cross(out->rot, out->rot + 3, out->rot + 6);
            p += 4u;
        }
    } else if (tag & 0x40u) {
        out->r_kind = 1;
    }

    if (!(tag & 0x600u)) {
        out->s_kind = 2;
        static const uint32_t bits[3] = {0x800u, 0x1000u, 0x2000u};
        for (int k = 0; k < 3; k++) {
            uint32_t q = p + 8u * (uint32_t)k;
            if (tag & bits[k]) {
                out->scale[k] = (int32_t)ds_rd32(d + q);
            } else {
                out->scale[k] = bca_track_val(a, ds_rd32(d + q), ds_rd32(d + q + 4u), frame, 1);
            }
        }
    } else if (tag & 0x200u) {
        out->s_kind = 1;
    }
}

/* ============================================================================
 * BVA0 visibility animation parser
 * ============================================================================ */
int g3d_parse_bva(const uint8_t *d, uint32_t len, G3dVisAnim **out_anims, uint32_t *out_n) {
    *out_anims = NULL; *out_n = 0;
    if (!d || len < 16 || memcmp(d, "BVA0", 4) != 0) return SRDC_ERR_FORMAT;
    uint32_t bo = 0;
    int rc = find_block(d, len, "VIS0", &bo);
    if (rc != SRDC_OK) return rc;
    DictEnt *ad = NULL; uint32_t na = 0;
    rc = read_dict(d, len, bo + 8u, &ad, &na);
    if (rc != SRDC_OK) return rc;

    G3dVisAnim *anims = (G3dVisAnim *)calloc(na ? na : 1u, sizeof(G3dVisAnim));
    if (!anims) { free(ad); return SRDC_ERR_NOMEM; }
    for (uint32_t i = 0; i < na; i++) {
        uint32_t o = bo + ds_rd32(d + ad[i].data_off);
        G3dVisAnim *va = &anims[i];
        memcpy(va->name, ad[i].name, 17);
        va->num_frame = ds_rd16(d + o + 4);
        va->num_node  = ds_rd16(d + o + 6);
        uint32_t nbits = (uint32_t)va->num_frame * va->num_node;
        va->vis = (uint8_t *)calloc(nbits ? nbits : 1u, 1);
        if (!va->vis) { free(ad); g3d_bva_free(anims, na); return SRDC_ERR_NOMEM; }
        for (uint32_t k = 0; k < nbits; k++) {
            uint32_t w = ds_rd32(d + o + 12u + 4u * (k >> 5));
            va->vis[k] = (uint8_t)((w >> (k & 31u)) & 1u);
        }
    }
    free(ad);
    *out_anims = anims;
    *out_n = na;
    return SRDC_OK;
}

void g3d_bva_free(G3dVisAnim *anims, uint32_t n) {
    if (!anims) return;
    for (uint32_t i = 0; i < n; i++) free(anims[i].vis);
    free(anims);
}

/* ============================================================================
 * Material animations (BMA0, BTP0, BTA0 — exact port of matanim.py)
 * ============================================================================ */
void g3d_matanim_free(G3dMatAnimSet *s) {
    if (!s) return;
    for (uint32_t i = 0; i < s->nanims; i++) {
        G3dMatAnim *a = &s->anims[i];
        for (uint32_t m = 0; m < a->nmats; m++)
            for (int k = 0; k < 5; k++) free(a->mats[m].ch[k]);
        free(a->mats);
        free(a->textures);
        free(a->palettes);
    }
    free(s->anims);
    memset(s, 0, sizeof(*s));
}

static uint16_t matcol_value(const uint8_t *d, uint32_t o, uint32_t info, uint32_t f) {
    if (info & 0x20000000u) return (uint16_t)(info & 0xFFFFu);
    uint32_t base = o + (info & 0xFFFFu);
    #define AT16(I) ds_rd16(d + base + 2u * (I))
    #define MIX2(C0, C1) (uint16_t)((((( (C0) & 0x7C1Fu) + ((C1) & 0x7C1Fu)) >> 1) & 0x7C1Fu) | \
                                    (((( (C0) & 0x03E0u) + ((C1) & 0x03E0u)) >> 1) & 0x03E0u))
    if (!(info & 0xC0000000u)) return AT16(f);
    uint32_t last = (info & 0x1FFF0000u) >> 16;
    if (info & 0x40000000u) {
        if (f & 1u) {
            if (f > last) return AT16((last >> 1) + 1u);
            return MIX2(AT16(f >> 1), AT16((f >> 1) + 1u));
        }
        return AT16(f >> 1);
    }
    if (f & 3u) {
        if (f > last) return AT16((last >> 2) + (f & 3u));
        if (f & 1u) {
            uint32_t i0, i1;
            if (f & 2u) { i1 = f >> 2; i0 = i1 + 1u; }
            else        { i0 = f >> 2; i1 = i0 + 1u; }
            uint32_t c0 = AT16(i0), c1 = AT16(i1);
            return (uint16_t)(((((c0 & 0x7C1Fu) * 3u + (c1 & 0x7C1Fu)) >> 2) & 0x7C1Fu) |
                              ((((c0 & 0x03E0u) * 3u + (c1 & 0x03E0u)) >> 2) & 0x03E0u));
        }
        return MIX2(AT16(f >> 2), AT16((f >> 2) + 1u));
    }
    return AT16(f >> 2);
    #undef AT16
    #undef MIX2
}

static uint16_t matcol_alpha(const uint8_t *d, uint32_t o, uint32_t info, uint32_t f) {
    if (info & 0x20000000u) return (uint16_t)(info & 0xFFFFu);
    uint32_t base = o + (info & 0xFFFFu);
    if (!(info & 0xC0000000u)) return d[base + f];
    uint32_t last = (info & 0x1FFF0000u) >> 16;
    if (info & 0x40000000u) {
        if (f & 1u) {
            if (f > last) return d[base + (last >> 1) + 1u];
            return (uint16_t)((d[base + (f >> 1)] + d[base + (f >> 1) + 1u]) >> 1);
        }
        return d[base + (f >> 1)];
    }
    if (f & 3u) {
        if (f > last) return d[base + (last >> 2) + (f & 3u)];
        if (f & 1u) {
            uint32_t i0, i1;
            if (f & 2u) { i1 = f >> 2; i0 = i1 + 1u; }
            else        { i0 = f >> 2; i1 = i0 + 1u; }
            return (uint16_t)((d[base + i0] * 3u + d[base + i1]) >> 2);
        }
        return (uint16_t)((d[base + (f >> 2)] + d[base + (f >> 2) + 1u]) >> 1);
    }
    return d[base + (f >> 2)];
}

int g3d_parse_bma(const uint8_t *d, uint32_t len, G3dMatAnimSet *out) {
    memset(out, 0, sizeof(*out));
    uint32_t bo = 0;
    int rc = find_block(d, len, "MAT0", &bo);
    if (rc != SRDC_OK) return rc;
    DictEnt *ad = NULL; uint32_t na = 0;
    rc = read_dict(d, len, bo + 8u, &ad, &na);
    if (rc != SRDC_OK) return rc;

    out->nanims = na;
    out->anims = (G3dMatAnim *)calloc(na ? na : 1u, sizeof(G3dMatAnim));
    if (!out->anims) { free(ad); return SRDC_ERR_NOMEM; }

    for (uint32_t ai = 0; ai < na; ai++) {
        uint32_t o = bo + ds_rd32(d + ad[ai].data_off);
        G3dMatAnim *a = &out->anims[ai];
        memcpy(a->name, ad[ai].name, 17);
        a->num_frame = ds_rd16(d + o + 4);
        DictEnt *md = NULL; uint32_t nm = 0;
        rc = read_dict(d, len, o + 8u, &md, &nm);
        if (rc != SRDC_OK) { free(ad); g3d_matanim_free(out); return rc; }
        a->nmats = nm;
        a->mats = (G3dMatAnimMat *)calloc(nm ? nm : 1u, sizeof(G3dMatAnimMat));
        if (!a->mats) { free(md); free(ad); g3d_matanim_free(out); return SRDC_ERR_NOMEM; }
        for (uint32_t mi = 0; mi < nm; mi++) {
            G3dMatAnimMat *m = &a->mats[mi];
            memcpy(m->material, md[mi].name, 17);
            m->nframes = a->num_frame;
            m->nch = 5;
            for (int k = 0; k < 5; k++) {
                uint32_t info = ds_rd32(d + md[mi].data_off + 4u * (uint32_t)k);
                m->ch[k] = (int32_t *)malloc((a->num_frame ? a->num_frame : 1u) * sizeof(int32_t));
                for (uint32_t f = 0; f < a->num_frame; f++)
                    m->ch[k][f] = (k == 4) ? matcol_alpha(d, o, info, f) : matcol_value(d, o, info, f);
            }
        }
        free(md);
    }
    free(ad);
    return SRDC_OK;
}

static int32_t srt_vector(const uint8_t *d, uint32_t o, uint32_t info, uint32_t data, uint32_t f) {
    if (info & 0x20000000u) return (int32_t)data;
    uint32_t base = o + data;
    int f16 = (info & 0x10000000u) != 0;
    #define ATV(I) (f16 ? (int32_t)ds_rds16(d + base + 2u * (I)) : (int32_t)ds_rd32(d + base + 4u * (I)))
    if (!(info & 0xC0000000u)) return ATV(f);
    uint32_t last = info & 0xFFFFu;
    if (info & 0x40000000u) {
        if (f & 1u) {
            if (f > last) return ATV((last >> 1) + 1u);
            return g3d_asr32(ATV(f >> 1) + ATV((f >> 1) + 1u), 1);
        }
        return ATV(f >> 1);
    }
    if (f & 3u) {
        if (f > last) return ATV((f & 3u) + (last >> 2));
        if (f & 1u) {
            uint32_t w, g;
            if (f & 2u) { g = f >> 2; w = g + 1u; }
            else        { w = f >> 2; g = w + 1u; }
            return g3d_asr32(ATV(w) * 3 + ATV(g), 2);
        }
        return g3d_asr32(ATV(f >> 2) + ATV((f >> 2) + 1u), 1);
    }
    return ATV(f >> 2);
    #undef ATV
}

static uint32_t srt_sincos(const uint8_t *d, uint32_t o, uint32_t info, uint32_t data, uint32_t f) {
    if (info & 0x20000000u) return data;
    uint32_t base = o + data;
    if (!(info & 0xC0000000u)) return ds_rd32(d + base + 4u * f);
    uint32_t last = info & 0xFFFFu;
    uint32_t i = 0;
    if (info & 0x40000000u) {
        if (f & 1u) {
            if (f > last) return ds_rd32(d + base + 4u * ((last >> 1) + 1u));
            i = f >> 1;
        } else {
            return ds_rd32(d + base + 4u * (f >> 1));
        }
    } else {
        if (f & 3u) {
            if (f > last) return ds_rd32(d + base + 4u * ((last >> 2) + (f & 3u)));
            if (f & 1u) {
                uint32_t sub;
                if (f & 2u) { sub = f >> 2; i = sub + 1u; }
                else        { i = f >> 2; sub = i + 1u; }
                int32_t s = ds_rds16(d + base + 4u * i), c = ds_rds16(d + base + 4u * i + 2u);
                int32_t s2 = ds_rds16(d + base + 4u * sub), c2 = ds_rds16(d + base + 4u * sub + 2u);
                return ((uint32_t)g3d_asr32(s * 3 + s2, 2) & 0xFFFFu) |
                       (((uint32_t)g3d_asr32(c * 3 + c2, 2) & 0xFFFFu) << 16);
            }
            i = f >> 2;
        } else {
            return ds_rd32(d + base + 4u * (f >> 2));
        }
    }
    int32_t s0 = ds_rds16(d + base + 4u * i), c0 = ds_rds16(d + base + 4u * i + 2u);
    int32_t s1 = ds_rds16(d + base + 4u * (i + 1u)), c1 = ds_rds16(d + base + 4u * (i + 1u) + 2u);
    return ((uint32_t)g3d_asr32(s0 + s1, 1) & 0xFFFFu) |
           (((uint32_t)g3d_asr32(c0 + c1, 1) & 0xFFFFu) << 16);
}

int g3d_parse_bta(const uint8_t *d, uint32_t len, G3dMatAnimSet *out) {
    memset(out, 0, sizeof(*out));
    uint32_t bo = 0;
    int rc = find_block(d, len, "SRT0", &bo);
    if (rc != SRDC_OK) return rc;
    DictEnt *ad = NULL; uint32_t na = 0;
    rc = read_dict(d, len, bo + 8u, &ad, &na);
    if (rc != SRDC_OK) return rc;

    out->nanims = na;
    out->anims = (G3dMatAnim *)calloc(na ? na : 1u, sizeof(G3dMatAnim));
    if (!out->anims) { free(ad); return SRDC_ERR_NOMEM; }

    for (uint32_t ai = 0; ai < na; ai++) {
        uint32_t o = bo + ds_rd32(d + ad[ai].data_off);
        G3dMatAnim *a = &out->anims[ai];
        memcpy(a->name, ad[ai].name, 17);
        a->num_frame = ds_rd16(d + o + 4);
        DictEnt *md = NULL; uint32_t nm = 0;
        rc = read_dict(d, len, o + 8u, &md, &nm);
        if (rc != SRDC_OK) { free(ad); g3d_matanim_free(out); return rc; }
        a->nmats = nm;
        a->mats = (G3dMatAnimMat *)calloc(nm ? nm : 1u, sizeof(G3dMatAnimMat));
        if (!a->mats) { free(md); free(ad); g3d_matanim_free(out); return SRDC_ERR_NOMEM; }
        for (uint32_t mi = 0; mi < nm; mi++) {
            G3dMatAnimMat *m = &a->mats[mi];
            memcpy(m->material, md[mi].name, 17);
            m->nframes = a->num_frame;
            m->nch = 5;
            uint32_t w[10];
            for (int k = 0; k < 10; k++) w[k] = ds_rd32(d + md[mi].data_off + 4u * (uint32_t)k);
            for (int k = 0; k < 5; k++) {
                m->ch[k] = (int32_t *)malloc((a->num_frame ? a->num_frame : 1u) * sizeof(int32_t));
                for (uint32_t f = 0; f < a->num_frame; f++) {
                    if (k == 2) m->ch[k][f] = (int32_t)srt_sincos(d, o, w[4], w[5], f);
                    else        m->ch[k][f] = srt_vector(d, o, w[2 * k], w[2 * k + 1], f);
                }
            }
        }
        free(md);
    }
    free(ad);
    return SRDC_OK;
}

int g3d_parse_btp(const uint8_t *d, uint32_t len, G3dMatAnimSet *out) {
    memset(out, 0, sizeof(*out));
    uint32_t bo = 0;
    int rc = find_block(d, len, "PAT0", &bo);
    if (rc != SRDC_OK) return rc;
    DictEnt *ad = NULL; uint32_t na = 0;
    rc = read_dict(d, len, bo + 8u, &ad, &na);
    if (rc != SRDC_OK) return rc;

    out->nanims = na;
    out->anims = (G3dMatAnim *)calloc(na ? na : 1u, sizeof(G3dMatAnim));
    if (!out->anims) { free(ad); return SRDC_ERR_NOMEM; }

    for (uint32_t ai = 0; ai < na; ai++) {
        uint32_t o = bo + ds_rd32(d + ad[ai].data_off);
        G3dMatAnim *a = &out->anims[ai];
        memcpy(a->name, ad[ai].name, 17);
        a->num_frame = ds_rd16(d + o + 4);
        a->ntextures = d[o + 6];
        a->npalettes = d[o + 7];
        uint16_t ot = ds_rd16(d + o + 8), op = ds_rd16(d + o + 10);
        if (a->ntextures > 0) {
            a->textures = (char (*)[17])calloc(a->ntextures, 17);
            for (uint32_t i = 0; i < a->ntextures; i++)
                memcpy(a->textures[i], d + o + ot + 16u * i, 16);
        }
        if (a->npalettes > 0) {
            a->palettes = (char (*)[17])calloc(a->npalettes, 17);
            for (uint32_t i = 0; i < a->npalettes; i++)
                memcpy(a->palettes[i], d + o + op + 16u * i, 16);
        }
        DictEnt *md = NULL; uint32_t nm = 0;
        rc = read_dict(d, len, o + 12u, &md, &nm);
        if (rc != SRDC_OK) { free(ad); g3d_matanim_free(out); return rc; }
        a->nmats = nm;
        a->mats = (G3dMatAnimMat *)calloc(nm ? nm : 1u, sizeof(G3dMatAnimMat));
        if (!a->mats) { free(md); free(ad); g3d_matanim_free(out); return SRDC_ERR_NOMEM; }
        for (uint32_t mi = 0; mi < nm; mi++) {
            G3dMatAnimMat *m = &a->mats[mi];
            memcpy(m->material, md[mi].name, 17);
            m->nframes = a->num_frame;
            m->nch = 1;
            uint16_t count = ds_rd16(d + md[mi].data_off + 0);
            int16_t  scale = ds_rds16(d + md[mi].data_off + 4);
            uint16_t ofs   = ds_rd16(d + md[mi].data_off + 6);
            m->ch[0] = (int32_t *)malloc((a->num_frame ? a->num_frame : 1u) * sizeof(int32_t));
            for (uint32_t key = 0; key < a->num_frame; key++) {
                uint32_t idx = (uint32_t)g3d_asr32((int32_t)scale * (int32_t)key, 12);
                if (idx >= count) idx = count - 1u;
                while (idx != 0 && ds_rd16(d + o + ofs + 4u * idx) >= key) idx--;
                while (idx + 1u < count && ds_rd16(d + o + ofs + 4u * (idx + 1u)) <= key) idx++;
                uint8_t ti = d[o + ofs + 4u * idx + 2u];
                uint8_t pi = d[o + ofs + 4u * idx + 3u];
                m->ch[0][key] = (int32_t)((uint32_t)ti | ((uint32_t)pi << 8));
            }
        }
        free(md);
    }
    free(ad);
    return SRDC_OK;
}

static void append_str16(DsBuf *b, const char *s) {
    uint8_t tmp[16];
    memset(tmp, 0, 16);
    if (s) {
        size_t l = strlen(s);
        if (l > 15) l = 15;
        memcpy(tmp, s, l);
    }
    ds_buf_append(b, tmp, 16);
}

int g3d_write_matanim_set(uint16_t kind, const G3dMatAnimSet *s, DsBuf *out) {
    uint32_t n = s->nanims;
    ds_buf_zeros(out, 20u + 32u * n);

    for (uint32_t ai = 0; ai < n; ai++) {
        const G3dMatAnim *a = &s->anims[ai];
        uint32_t nf = a->num_frame ? a->num_frame : 1u;
        uint32_t name_ofs = 0;
        if (kind == 4u) {
            ds_buf_align(out, 4);
            name_ofs = out->len;
            ds_buf_u16(out, (uint16_t)a->ntextures);
            ds_buf_u16(out, (uint16_t)a->npalettes);
            for (uint32_t i = 0; i < a->ntextures; i++) append_str16(out, a->textures[i]);
            for (uint32_t i = 0; i < a->npalettes; i++) append_str16(out, a->palettes[i]);
        }
        ds_buf_align(out, 4);
        uint32_t ofs_ch = out->len;
        ds_buf_zeros(out, 76u * a->nmats);
        ds_buf_align(out, 4);
        uint32_t ofs_data = out->len;

        DsBuf pool = {0};
        for (uint32_t mi = 0; mi < a->nmats; mi++) {
            const G3dMatAnimMat *m = &a->mats[mi];
            uint32_t pos = ofs_ch + 76u * mi;
            memset(out->data + pos, 0, 76);
            size_t ml = strlen(m->material);
            if (ml > 15) ml = 15;
            memcpy(out->data + pos, m->material, ml);

            for (uint32_t k = 0; k < 5u; k++) {
                uint8_t *chp = out->data + pos + 16u + 12u * k;
                if (k >= m->nch) {
                    continue;
                }
                uint32_t sn = (m->nframes < nf) ? m->nframes : nf;
                int32_t first_v = (sn > 0) ? m->ch[k][0] : 0;
                int is_const = 1;
                for (uint32_t f = 1; f < sn; f++) {
                    if (m->ch[k][f] != first_v) { is_const = 0; break; }
                }
                if (is_const) {
                    chp[0] = 2u; /* MODE_CONST */
                    ds_wr32(chp + 4, (uint32_t)first_v);
                    ds_wr32(chp + 8, 0u);
                } else {
                    ds_buf_align(&pool, 4);
                    uint32_t off = pool.len;
                    for (uint32_t f = 0; f < sn; f++) {
                        if (kind == 5u) ds_buf_u32(&pool, (uint32_t)m->ch[k][f]);
                        else            ds_buf_u16(&pool, (uint16_t)m->ch[k][f]);
                    }
                    chp[0] = 3u; /* MODE_FRAMES */
                    ds_wr32(chp + 4, 0u);
                    ds_wr32(chp + 8, off);
                }
            }
        }
        ds_buf_append(out, pool.data, pool.len);
        ds_buf_free(&pool);

        uint8_t *ae = out->data + 20u + 32u * ai;
        size_t al = strlen(a->name); if (al > 15) al = 15;
        memcpy(ae, a->name, al);
        ds_wr16(ae + 16, (uint16_t)nf);
        ds_wr16(ae + 18, (uint16_t)a->nmats);
        ds_wr32(ae + 20, ofs_ch);
        ds_wr32(ae + 24, ofs_data);
        ds_wr32(ae + 28, name_ofs);
    }
    ds_buf_align(out, 4);
    memcpy(out->data, "DCA1", 4);
    ds_wr16(out->data + 4, 1u);
    ds_wr16(out->data + 6, kind);
    ds_wr32(out->data + 8, out->len);
    ds_wr16(out->data + 12, (uint16_t)n);
    ds_wr16(out->data + 14, 0u);
    ds_wr32(out->data + 16, 20u);
    return SRDC_OK;
}

int g3d_collect_pattern_pairs(const G3dModel *model, const G3dTexBlk *tb,
                              const G3dMatAnimSet *btps, uint32_t nbtps,
                              G3dTexPalPair **out_pairs, uint32_t *out_npairs) {
    *out_pairs = NULL; *out_npairs = 0;
    if (!tb || !btps || nbtps == 0) return SRDC_OK;

    G3dTexPalPair *pairs = NULL;
    uint32_t np = 0, cap = 0;

    for (uint32_t bi = 0; bi < nbtps; bi++) {
        for (uint32_t ai = 0; ai < btps[bi].nanims; ai++) {
            const G3dMatAnim *a = &btps[bi].anims[ai];
            for (uint32_t mi = 0; mi < a->nmats; mi++) {
                const G3dMatAnimMat *am = &a->mats[mi];
                /* Check if model has this material */
                const G3dMaterial *mm = NULL;
                for (uint32_t k = 0; k < model->nmats; k++) {
                    if (strcmp(model->mats[k].name, am->material) == 0) { mm = &model->mats[k]; break; }
                }
                if (!mm) continue;
                for (uint32_t f = 0; f < am->nframes; f++) {
                    uint8_t ti = (uint8_t)(am->ch[0][f] & 0xFF);
                    uint8_t pi = (uint8_t)((am->ch[0][f] >> 8) & 0xFF);
                    if (ti >= a->ntextures) continue;
                    const char *tn = a->textures[ti];
                    const char *pn = (pi != 0xFFu && pi < a->npalettes) ? a->palettes[pi] : mm->palette;
                    const G3dTex *tx = g3d_find_tex(tb, tn);
                    if (!tx) continue;
                    if (tx->format != 7 && !g3d_find_pal(tb, pn)) continue;

                    int dup = 0;
                    for (uint32_t k = 0; k < np; k++) {
                        if (strcmp(pairs[k].tex, tn) == 0 && strcmp(pairs[k].pal, pn) == 0) {
                            dup = 1; break;
                        }
                    }
                    if (!dup) {
                        if (np == cap) {
                            uint32_t nc = cap ? cap * 2u : 16u;
                            G3dTexPalPair *nn = (G3dTexPalPair *)realloc(pairs, nc * sizeof(G3dTexPalPair));
                            if (!nn) { free(pairs); return SRDC_ERR_NOMEM; }
                            pairs = nn; cap = nc;
                        }
                        snprintf(pairs[np].tex, 17, "%s", tn);
                        snprintf(pairs[np].pal, 17, "%s", pn ? pn : "");
                        np++;
                    }
                }
            }
        }
    }
    *out_pairs = pairs;
    *out_npairs = np;
    return SRDC_OK;
}
