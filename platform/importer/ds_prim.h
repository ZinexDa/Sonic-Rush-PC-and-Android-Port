/* Internal shared Nintendo DS compression, NARC, BBG, twiddle, and I/O helpers. */
#ifndef SRDC_DS_PRIM_H
#define SRDC_DS_PRIM_H

#include "srdc_importer.h"

#include <stddef.h>
#include <stdint.h>

#define SRDC_ARM9_BASE  0x02000000u
#define SRDC_OV_BASE    0x022C5C80u

static inline uint16_t ds_rd16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline int16_t ds_rds16(const uint8_t *p) {
    return (int16_t)ds_rd16(p);
}
static inline uint32_t ds_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void ds_wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static inline void ds_wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static inline uint16_t ds_bgr555_to_argb1555(uint16_t c, int opaque) {
    uint16_t r = c & 0x1Fu;
    uint16_t g = (c >> 5) & 0x1Fu;
    uint16_t b = (c >> 10) & 0x1Fu;
    return (uint16_t)((opaque ? 0x8000u : 0u) | (r << 10) | (g << 5) | b);
}

static inline uint16_t ds_rgba_to_argb1555(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (uint16_t)(((a >= 128u) ? 0x8000u : 0u) |
                      (((uint16_t)(r >> 3)) << 10) |
                      (((uint16_t)(g >> 3)) << 5) |
                      ((uint16_t)(b >> 3)));
}

static inline void ds_bgr555_to_rgba(uint16_t c, uint8_t out[4], int transparent) {
    uint8_t r = (uint8_t)((c & 0x1Fu) << 3);
    uint8_t g = (uint8_t)(((c >> 5) & 0x1Fu) << 3);
    uint8_t b = (uint8_t)(((c >> 10) & 0x1Fu) << 3);
    out[0] = (uint8_t)(r | (r >> 5));
    out[1] = (uint8_t)(g | (g >> 5));
    out[2] = (uint8_t)(b | (b >> 5));
    out[3] = transparent ? 0u : 255u;
}

static inline uint32_t ds_next_pow2(uint32_t n) {
    uint32_t p = 8;
    while (p < n) p <<= 1;
    return p;
}

/* Morton twiddle index for w x h power-of-two PVR texture (matches bac2dc/stage2dc/sprpal.h) */
uint32_t ds_twiddle_index(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
void     ds_twiddle_8(const uint8_t *src, uint32_t w, uint32_t h, uint8_t *dst);

/* DS BIOS-style decompression (0x00 stored, 0x10 LZ10, 0x11 LZ11, 0x24/0x28 Huff, 0x30 RLE) */
int ds_decompress(const uint8_t *src, uint32_t src_len, uint8_t **out, uint32_t *out_len);
int ds_maybe_decompress(const uint8_t *src, uint32_t src_len, uint8_t **out, uint32_t *out_len);

/* NARC container */
typedef struct {
    char    *name;
    uint32_t offset; /* offset into owner buffer */
    uint32_t size;
} DsNarcEntry;

typedef struct {
    uint8_t     *buf; /* owned copy of NARC bytes */
    uint32_t     buf_len;
    DsNarcEntry *entries;
    uint32_t     count;
} DsNarc;

int  ds_narc_open_mem(const uint8_t *raw, uint32_t raw_len, int auto_decompress, DsNarc *out);
int  ds_narc_open_rom(const SrdcNdsRom *rom, const char *nitro_path, int auto_decompress, DsNarc *out);
void ds_narc_free(DsNarc *n);
int  ds_narc_find(const DsNarc *n, const char *name);

/* BBG background image decoder */
typedef struct {
    uint32_t type;
    uint32_t bpp;
    uint32_t w_tiles, h_tiles;
    uint32_t w, h;
    uint32_t flags, unk1c;
    uint8_t *img;     /* w * h palette indices */
    uint8_t *pal;     /* raw BGR555 palette bytes */
    uint32_t pal_len;
} DsBbg;

int  ds_bbg_decode(const uint8_t *bbg, uint32_t bbg_len, DsBbg *out);
int  ds_bbg_palette(const uint8_t *bbg, uint32_t bbg_len, uint8_t **out_pal, uint32_t *out_len);
void ds_bbg_free(DsBbg *b);

/* Dynamic byte buffer */
typedef struct {
    uint8_t *data;
    uint32_t len;
    uint32_t cap;
} DsBuf;

int  ds_buf_reserve(DsBuf *b, uint32_t add);
int  ds_buf_append(DsBuf *b, const void *src, uint32_t n);
int  ds_buf_u8(DsBuf *b, uint8_t v);
int  ds_buf_u16(DsBuf *b, uint16_t v);
int  ds_buf_u32(DsBuf *b, uint32_t v);
int  ds_buf_zeros(DsBuf *b, uint32_t n);
int  ds_buf_align(DsBuf *b, uint32_t align);
void ds_buf_free(DsBuf *b);

/* Filesystem helpers */
int ds_mkdir_p(const char *path);
int ds_write_file(const char *path, const void *data, size_t len);
int ds_read_file(const char *path, uint8_t **out, uint32_t *out_len);

/* Virtual-memory slice helper for ARM9 / overlay binaries */
const uint8_t *ds_vmem_ptr(const uint8_t *bin, uint32_t bin_len, uint32_t base_addr,
                           uint32_t vaddr, uint32_t need);

/* Shared PAL4 atlas converter (exact C port of atlas_pal4.py) */
int ds_atlas_dir_to_pal4(const char *dir);

/* ----------------------------------------------------------------------------
 * Shared BAC sprite parser & converter (exact C port of bac_format.py + bac2dc.py)
 * ---------------------------------------------------------------------------- */
typedef struct {
    uint16_t slot;
    uint16_t flags;
    int16_t  rect[4]; /* left, top, right, bottom */
} DsBacHitbox;

typedef struct {
    uint32_t offset;
    uint16_t units;
} DsBacTilePart;

typedef struct {
    uint32_t offset;
    uint16_t count_hint;
    uint16_t slot;
} DsBacPalCmd;

typedef struct {
    int32_t        assembly_ofs; /* -1 if none */
    DsBacTilePart *tile_parts;
    uint32_t       num_tile_parts;
    DsBacPalCmd   *palettes;
    uint32_t       num_palettes;
    DsBacHitbox   *hitboxes;     /* CMD_CALLBACK_7 (ln==16) */
    uint32_t       num_hitboxes;
    uint16_t       duration;
    uint16_t       frame_no;
    uint16_t       frame_count;
    uint32_t       cmd_pos;
} DsBacFrame;

typedef struct {
    uint32_t    index;
    uint32_t    pos;
    uint16_t    fmt;
    uint16_t    pad;
    DsBacFrame *frames;
    uint32_t    num_frames;
    int32_t     loop_frame; /* -1 if none */
    int32_t     loop_anim;  /* -1 if none */
    int32_t     next_anim;  /* -1 if none */
} DsBacAnim;

typedef struct {
    const uint8_t *data;
    uint32_t       size;
    uint32_t       ofs_anims, sz_anims;
    uint32_t       ofs_cmds, sz_cmds;
    uint32_t       ofs_frames, sz_frames;
    uint32_t       ofs_pal, sz_pal;
    uint32_t       ofs_tiles, sz_tiles;
    DsBacAnim     *anims;
    uint32_t       num_anims;
} DsBac;

int  ds_bac_parse(const uint8_t *data, uint32_t size, DsBac *out);
void ds_bac_free(DsBac *b);

typedef struct {
    uint32_t num_anims;
    uint32_t num_images;
    uint32_t num_pages;
    uint32_t num_palettes;
} DsBacConvertStats;

int ds_bac_convert_mem(const uint8_t *data, uint32_t size, const char *ident,
                       const char *out_bac_dir, int mapping_shift,
                       int write_argb_for_pal4, DsBacConvertStats *stats_out);

/* Write a DSPR + atlas<N>.argb1555 sprite atlas from raw RGBA/ARGB1555 frames (for uibg/optart/padart) */
typedef struct {
    uint16_t        w, h;
    int16_t         ox, oy;
    uint16_t        duration;
    const uint16_t *argb1555; /* w * h pixels; NULL = empty frame */
} DsAtlasFrameIn;

int ds_write_argb_atlas_and_pal4(const char *out_dir, const DsAtlasFrameIn *frames,
                                 uint32_t num_frames, int single_page, int convert_pal4);

/* ----------------------------------------------------------------------------
 * Safe path join, extended BBG/MNBG/RUID writers, lightweight G3D & ROM maps
 * ---------------------------------------------------------------------------- */
void ds_path_join(char *dst, size_t cap, const char *a, const char *b);
void ds_path_join3(char *dst, size_t cap, const char *a, const char *b, const char *c);

typedef struct {
    uint16_t type;
    uint16_t flags;
    uint16_t w_tiles, h_tiles;
    uint16_t w, h;
    uint16_t pofs, pslot;
    uint8_t *px;       /* w * h palette indices (0 = transparent) */
    uint16_t *pal;     /* raw BGR555 palette entries */
    uint32_t npal;
    uint8_t *screen;   /* raw screen bytes (optional inspection) */
    uint32_t screen_len;
} DsBbgEx;

int  ds_bbg_load_ex(const uint8_t *data, uint32_t len, int tile_base, int wrap_tile_base, DsBbgEx *out);
void ds_bbg_ex_free(DsBbgEx *b);
int  ds_write_mnbg(const char *path, uint16_t w, uint16_t h, uint16_t type,
                   uint16_t pofs, uint16_t pslot, const uint16_t pal256[256], const uint8_t *px);

typedef struct {
    char          name[12];
    const uint8_t *data;
    uint32_t       size;
} DsSection;

int ds_write_section_table(const char magic[4], const DsSection *secs, uint32_t nsec, const char *path);

/* Lightweight NNS G3D header helpers (no geometry decoding) */
typedef struct {
    char     name[17];
    char   (*nodes)[17];
    uint32_t num_nodes;
} DsG3dModelMeta;

int  ds_g3d_bmd_meta(const uint8_t *data, uint32_t len, DsG3dModelMeta **out_models, uint32_t *out_count);
void ds_g3d_bmd_meta_free(DsG3dModelMeta *models, uint32_t count);
int  ds_g3d_anim_frame_counts(const uint8_t *data, uint32_t len, uint16_t **out_frames, uint32_t *out_count);

/* Canonical ROM sprite ID map (exact equivalent of bac2dc.py manifest.json) */
typedef struct {
    char *source;    /* e.g. "narc/z11_act_lz7.narc:act/ac_gmk_spring.bac" or "act/mnu_opti_eng.bac" */
    char *ident;     /* this source's own ident */
    char *canon;     /* canonical ident (first source with same SHA-1) */
} DsSpriteMapEnt;

typedef struct {
    DsSpriteMapEnt *entries;
    uint32_t        count;
} DsSpriteMap;

int         ds_sprite_map_build(const SrdcNdsRom *rom, DsSpriteMap *out);
const char *ds_sprite_map_find(const DsSpriteMap *m, const char *source);
void        ds_sprite_map_free(DsSpriteMap *m);

/* Canonical ROM 3D model output map (exact equivalent of nsbmd2dc.py manifest.json) */
typedef struct {
    char   *source;   /* e.g. "narc/z13_act_lz7.narc:eff_hit.nsbmd" or "mod/son.nsbmd" */
    char  **outputs;  /* canonical output filenames */
    uint32_t noutputs;
} DsModelMapEnt;

typedef struct {
    DsModelMapEnt *entries;
    uint32_t       count;
} DsModelMap;

int                  ds_model_map_build(const SrdcNdsRom *rom, DsModelMap *out);
const DsModelMapEnt *ds_model_map_find(const DsModelMap *m, const char *source);
const char          *ds_model_map_first_ext(const DsModelMap *m, const char *source, const char *ext);
void                 ds_model_map_free(DsModelMap *m);

/* Check if a NitroFS file exists or read a ROM virtual memory slice across arm9/ov000/ov001 */
const uint8_t *ds_rom_mem(const uint8_t *arm9, uint32_t arm9_len,
                          const uint8_t *ov, uint32_t ov_len,
                          uint32_t addr, uint32_t need);

/* Read DS ROM banner icon (32x32 4bpp tiles + 16 BGR555 palette) */
int srdc_nds_read_banner_icon(const SrdcNdsRom *rom, uint8_t bitmap512[512], uint16_t pal16[16]);

#endif /* SRDC_DS_PRIM_H */
