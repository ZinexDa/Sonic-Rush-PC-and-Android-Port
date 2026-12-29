/* Portable PowerVR2 (KOS dc/pvr.h) compatibility definitions for PC/Android.
 * Backed by OpenGL 2.1 / OpenGL ES 2.0 in platform/render_gl.c. */
#ifndef SRPC_COMPAT_DC_PVR_H
#define SRPC_COMPAT_DC_PVR_H

#include <stddef.h>
#include <stdint.h>

typedef void *pvr_ptr_t;
typedef uint32_t pvr_list_t;

enum {
    PVR_LIST_OP_POLY = 0,
    PVR_LIST_OP_MOD  = 1,
    PVR_LIST_TR_POLY = 2,
    PVR_LIST_TR_MOD  = 3,
    PVR_LIST_PT_POLY = 4
};

enum {
    PVR_BINSIZE_0  = 0,
    PVR_BINSIZE_8  = 8,
    PVR_BINSIZE_16 = 16,
    PVR_BINSIZE_32 = 32
};

enum {
    PVR_TXRFMT_NONE         = 0x00000000,
    PVR_TXRFMT_ARGB1555     = (0 << 20),
    PVR_TXRFMT_RGB565       = (1 << 20),
    PVR_TXRFMT_ARGB4444     = (2 << 20),
    PVR_TXRFMT_YUV422       = (3 << 20),
    PVR_TXRFMT_BUMP         = (4 << 20),
    PVR_TXRFMT_PAL4BPP      = (5 << 20),
    PVR_TXRFMT_PAL8BPP      = (6 << 20),
    PVR_TXRFMT_TWIDDLED     = (0 << 16),
    PVR_TXRFMT_NONTWIDDLED  = (1 << 16),
    PVR_TXRFMT_VQ_ENABLE    = (1 << 17),
    PVR_TXRFMT_STRIDE       = (1 << 18)
};

#define PVR_TXRFMT_FMT_MASK     (7 << 20)
#define PVR_TXRFMT_BASE_MASK    (PVR_TXRFMT_FMT_MASK | PVR_TXRFMT_NONTWIDDLED | PVR_TXRFMT_VQ_ENABLE)
#define PVR_TXRFMT_4BPP_PAL(n)  ((int)((uint32_t)(n) & 0x3fu))
#define PVR_TXRFMT_8BPP_PAL(n)  ((int)((uint32_t)(n) & 0x03u))
#define PVR_TXRFMT_PAL_BANK(f)  ((int)((uint32_t)(f) & 0x3fu))

enum {
    PVR_FILTER_NONE       = 0,
    PVR_FILTER_NEAREST    = 0,
    PVR_FILTER_BILINEAR   = 2,
    PVR_FILTER_TRILINEAR1 = 4,
    PVR_FILTER_TRILINEAR2 = 6
};

enum {
    PVR_CULLING_NONE  = 0,
    PVR_CULLING_SMALL = 1,
    PVR_CULLING_CCW   = 2,
    PVR_CULLING_CW    = 3
};

enum {
    PVR_SPECULAR_DISABLE = 0,
    PVR_SPECULAR_ENABLE  = 1
};

enum {
    PVR_USERCLIP_DISABLE = 0,
    PVR_USERCLIP_INSIDE  = 2,
    PVR_USERCLIP_OUTSIDE = 3
};

typedef enum {
    PVR_UVCLAMP_NONE = 0,
    PVR_UVCLAMP_V    = 1,
    PVR_UVCLAMP_U    = 2,
    PVR_UVCLAMP_UV   = 3
} pvr_uv_clamp_t;

typedef enum {
    PVR_UVFLIP_NONE = 0,
    PVR_UVFLIP_V    = 1,
    PVR_UVFLIP_U    = 2,
    PVR_UVFLIP_UV   = 3
} pvr_uv_flip_t;

enum {
    PVR_CMD_USERCLIP   = 0x20000000u,
    PVR_CMD_POLYHDR    = 0x80840000u,
    PVR_CMD_VERTEX     = 0xe0000000u,
    PVR_CMD_VERTEX_EOL = 0xf0000000u
};

#define PVR_BGPLANE_Z 0.0001f

typedef struct {
    int opb_sizes[5];
    int vertex_buf_size;
    int dma_enabled;
    int fsaa_enabled;
    int autosort_disabled;
    int opb_overflow_count;
    int vbuf_doublebuf_disabled;
} pvr_init_params_t;

typedef struct {
    pvr_list_t list_type;
    struct {
        int alpha;
        int shading;
        int fog_type;
        int culling;
        int color_clamp;
        int clip_mode;
        int modifier_mode;
        int specular;
        int alpha2;
        int fog_type2;
        int color_clamp2;
    } gen;
    struct {
        int src;
        int dst;
        int src_enable;
        int dst_enable;
        int src2;
        int dst2;
        int src_enable2;
        int dst_enable2;
    } blend;
    struct {
        int format;
        int env;
        int width;
        int height;
        int filter;
        int mipmap;
        int mipmap_bias;
        pvr_uv_flip_t uv_flip;
        pvr_uv_clamp_t uv_clamp;
        int alpha;
        pvr_ptr_t base;
    } txr;
    struct {
        int comparison;
        int write;
    } depth;
} pvr_poly_cxt_t;

typedef struct {
    uint32_t cmd;
    struct {
        uint32_t clip_mode;
    } m0;
    pvr_list_t list_type;
    pvr_ptr_t txr_base;
    int txr_w;
    int txr_h;
    int txr_fmt;
    int txr_filter;
    int uv_clamp;
    int uv_flip;
    int culling;
    int specular;
    int textured;
} pvr_poly_hdr_t;

typedef struct {
    uint32_t flags;
    float x, y, z;
    float u, v;
    uint32_t argb;
    uint32_t oargb;
} pvr_vertex_t;

int pvr_init(const pvr_init_params_t *params);
int pvr_wait_ready(void);
void pvr_scene_begin(void);
int pvr_scene_finish(void);
int pvr_list_begin(pvr_list_t list);
int pvr_list_finish(void);

pvr_ptr_t pvr_mem_malloc(size_t size);
void pvr_mem_free(pvr_ptr_t chunk);
uint32_t pvr_mem_available(void);
void pvr_txr_load(const void *src, pvr_ptr_t dst, uint32_t count);

void pvr_poly_cxt_col(pvr_poly_cxt_t *dst, pvr_list_t list);
void pvr_poly_cxt_txr(pvr_poly_cxt_t *dst, pvr_list_t list, int textureformat,
                      int tw, int th, pvr_ptr_t textureaddr, int filtering);
void pvr_poly_compile(pvr_poly_hdr_t *dst, const pvr_poly_cxt_t *src);
int pvr_prim(const void *data, size_t size);

void pvr_set_pal_entry(uint32_t idx, uint32_t value);
uint32_t pvr_get_vbl_count(void);

#endif /* SRPC_COMPAT_DC_PVR_H */
