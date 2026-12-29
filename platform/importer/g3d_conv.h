/* Internal pure-C NNS G3D (BMD0/BTX0/BCA0/BVA0/BMA0/BTP0/BTA0) parser & converter types.
 * Exact port of tools/dreamcast/models/{g3d.py, matanim.py, nsbmd2dc.py}. */
#ifndef SRDC_G3D_CONV_H
#define SRDC_G3D_CONV_H

#include "ds_prim.h"

/* Portable arithmetic right shift (matches Python signed >>) */
static inline int32_t g3d_asr32(int32_t v, int sh) {
    return (v >= 0) ? (v >> sh) : ~((~v) >> sh);
}

static inline int32_t g3d_sext(uint32_t v, int bits) {
    uint32_t m = 1u << (bits - 1);
    v &= (1u << bits) - 1u;
    return (int32_t)((v ^ m) - m);
}

static inline void g3d_rgb555(uint16_t c, uint8_t out[3]) {
    uint8_t r = (uint8_t)(c & 31u);
    uint8_t g = (uint8_t)((c >> 5) & 31u);
    uint8_t b = (uint8_t)((c >> 10) & 31u);
    out[0] = (uint8_t)((r << 3) | (r >> 2));
    out[1] = (uint8_t)((g << 3) | (g >> 2));
    out[2] = (uint8_t)((b << 3) | (b >> 2));
}

static inline uint32_t g3d_rgb555_argb(uint16_t c, uint8_t a) {
    uint8_t rgb[3];
    g3d_rgb555(c, rgb);
    return ((uint32_t)a << 24) | ((uint32_t)rgb[0] << 16) | ((uint32_t)rgb[1] << 8) | (uint32_t)rgb[2];
}

int g3d_py_round(double x);

/* ============================================================================
 * BMD0 / MDL0 / TEX0 structures
 * ============================================================================ */
typedef struct {
    char     name[17];
    uint16_t flag;
    int      has_trans, has_rot, has_scale;
    int32_t  trans[3];
    int32_t  rot[9];
    int32_t  scale[3];
    int32_t  inv_scale[3];
} G3dNode;

typedef struct {
    uint8_t op;
    uint8_t opt;
    uint8_t a[5];     /* generic args: NODE(node,vis), MTX(slot), MAT(id), SHP(id), NODEDESC/BB/BBY */
    int     has_dst, has_src;
    uint8_t dst, src;
    /* For NODEMIX (op == 9) */
    uint8_t mix_num;
    struct { uint8_t src, node, ratio; } mix[32];
} G3dSbcOp;

typedef struct {
    char     name[17];
    uint16_t flag;
    uint32_t diff_amb, spec_emi;
    uint32_t poly_attr, poly_mask;
    uint32_t tex_param, tex_mask;
    uint16_t pltt_base;
    uint16_t orig_w, orig_h;
    int32_t  mag[2];
    int32_t  srt_scale[2];
    int16_t  srt_rot[2];
    int32_t  srt_trans[2];
    char     texture[17]; /* empty if none */
    char     palette[17]; /* empty if none */
} G3dMaterial;

typedef struct {
    char           name[17];
    uint32_t       flag;
    const uint8_t *dl;
    uint32_t       dl_len;
} G3dShape;

typedef struct {
    int32_t m[12];
    int32_t n[9];
} G3dEvp;

typedef struct {
    char         name[17];
    uint8_t      sbc_type, scaling_rule, texmtx_mode;
    uint8_t      num_node, num_mat, num_shp, first_unused_mtx;
    int32_t      pos_scale, inv_pos_scale;
    uint16_t     num_vertex, num_polygon, num_triangle, num_quad;
    G3dNode     *nodes;
    uint32_t     nnodes;
    G3dSbcOp    *sbc;
    uint32_t     nsbc;
    G3dMaterial *mats;
    uint32_t     nmats;
    G3dShape    *shapes;
    uint32_t     nshapes;
    G3dEvp      *evp;
    uint32_t     nevp;
} G3dModel;

typedef struct {
    char           name[17];
    uint32_t       param;
    uint8_t        format;
    uint16_t       width, height;
    int            color0_transparent;
    uint16_t       orig_w, orig_h;
    const uint8_t *data;
    uint32_t       data_len;
    const uint8_t *index; /* for fmt == 5 (4x4) */
    uint32_t       index_len;
} G3dTex;

typedef struct {
    char     name[17];
    uint32_t offset;
    uint16_t flag;
} G3dPal;

typedef struct {
    G3dTex  *textures;
    uint32_t ntextures;
    G3dPal  *palettes;
    uint32_t npalettes;
    uint8_t *palette_data; /* owned mutable copy so boss palette swaps can patch it in place */
    uint32_t palette_size;
} G3dTexBlk;

typedef struct {
    G3dModel  *models;
    uint32_t   nmodels;
    int        has_tex;
    G3dTexBlk  tex;
} G3dBmd;

int  g3d_parse_bmd(const uint8_t *d, uint32_t len, G3dBmd *out);
void g3d_bmd_free(G3dBmd *b);

const G3dTex *g3d_find_tex(const G3dTexBlk *tb, const char *name);
const G3dPal *g3d_find_pal(const G3dTexBlk *tb, const char *name);

int g3d_decode_texture(const G3dTex *t, const uint8_t *pal_data, uint32_t pal_len,
                       uint32_t pal_off, uint8_t **out_rgba);

/* ============================================================================
 * Display list decoder
 * ============================================================================ */
typedef struct {
    int32_t  pos[3];
    int32_t  mtx;
    int16_t  uv[2];
    int      has_nrm;
    int16_t  nrm[3];
    int      has_col;
    uint16_t col;
} G3dDlVert;

typedef struct {
    uint8_t    type; /* 0 tris, 1 quads, 2 tristrip, 3 quadstrip */
    G3dDlVert *verts;
    uint32_t   nverts;
} G3dDlPrim;

int  g3d_decode_dl(const uint8_t *dl, uint32_t dl_len, int32_t initial_mtx,
                   G3dDlPrim **out_prims, uint32_t *out_nprims);
void g3d_dl_free(G3dDlPrim *prims, uint32_t nprims);

/* ============================================================================
 * BCA0 (JointAnim) & BVA0 (Visibility)
 * ============================================================================ */
typedef struct {
    const uint8_t *d;
    uint32_t       d_len;
    uint32_t       o;
    char           name[17];
    uint16_t       num_frame;
    uint16_t       num_node;
    uint32_t       flag;
    uint32_t       ofs_rot3;
    uint32_t       ofs_rot5;
    uint16_t      *ofs_tag;
} G3dJointAnim;

typedef struct {
    int     identity;
    int     t_kind; /* 0 = bind, 1 = identity (None), 2 = explicit */
    int     r_kind;
    int     s_kind;
    int32_t trans[3];
    int32_t rot[9];
    int32_t scale[3];
} G3dNodePose;

int  g3d_parse_bca(const uint8_t *d, uint32_t len, G3dJointAnim **out_anims, uint32_t *out_n);
void g3d_bca_free(G3dJointAnim *anims, uint32_t n);
void g3d_bca_node_frame(const G3dJointAnim *a, uint32_t node, uint32_t frame, G3dNodePose *out);

typedef struct {
    char     name[17];
    uint16_t num_frame;
    uint16_t num_node;
    uint8_t *vis; /* num_frame * num_node bytes (0 or 1) */
} G3dVisAnim;

int  g3d_parse_bva(const uint8_t *d, uint32_t len, G3dVisAnim **out_anims, uint32_t *out_n);
void g3d_bva_free(G3dVisAnim *anims, uint32_t n);

/* ============================================================================
 * Material animations (BMA0 -> .dcc, BTP0 -> .dcp, BTA0 -> .dct)
 * ============================================================================ */
typedef struct {
    char      material[17];
    uint32_t  nframes;
    int32_t  *ch[5]; /* ch[k][f] */
    uint32_t  nch;
} G3dMatAnimMat;

typedef struct {
    char           name[17];
    uint16_t       num_frame;
    G3dMatAnimMat *mats;
    uint32_t       nmats;
    char         (*textures)[17];
    uint32_t       ntextures;
    char         (*palettes)[17];
    uint32_t       npalettes;
} G3dMatAnim;

typedef struct {
    G3dMatAnim *anims;
    uint32_t    nanims;
} G3dMatAnimSet;

int  g3d_parse_bma(const uint8_t *d, uint32_t len, G3dMatAnimSet *out);
int  g3d_parse_btp(const uint8_t *d, uint32_t len, G3dMatAnimSet *out);
int  g3d_parse_bta(const uint8_t *d, uint32_t len, G3dMatAnimSet *out);
void g3d_matanim_free(G3dMatAnimSet *s);

int  g3d_write_matanim_set(uint16_t kind, const G3dMatAnimSet *s, DsBuf *out);

typedef struct {
    char tex[17];
    char pal[17];
} G3dTexPalPair;

int g3d_collect_pattern_pairs(const G3dModel *model, const G3dTexBlk *tb,
                              const G3dMatAnimSet *btps, uint32_t nbtps,
                              G3dTexPalPair **out_pairs, uint32_t *out_npairs);

#endif /* SRDC_G3D_CONV_H */
