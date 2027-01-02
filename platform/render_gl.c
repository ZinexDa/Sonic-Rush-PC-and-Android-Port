/* OpenGL 2.1 / OpenGL ES 2.0 graphics backend for Sonic Rush native port.
 * Replaces engine/render.c, engine/loading.c, engine/frameprof.c and backs dc/pvr.h.
 *
 * Features:
 * - Unified GLSL shaders compatible with OpenGL 2.1 (#version 120) and OpenGL ES 2.0 (#version 100)
 * - 3 PVR lists in order (OP -> PT -> TR) with back-to-front TR autosort and PVR_BGPLANE_Z depth floor
 * - Hardware LUT palette shader (16x64 RGBA texture) for instant PAL4/PAL8 zonefx palette cycles & water tint
 * - Untwiddling for PAL4, PAL8, twiddled direct color, and VQ ARGB4444 textures
 * - Centred stage viewport, classic 640x480 canvas and Battle Play scissor clipping
 */
#include "platform.h"
#include "compat/rush_display.h"
#include "gl_loader.h"
#include "../dreamcast/dreamcast/game/engine/render.h"
#include "../dreamcast/dreamcast/game/engine/pak.h"
#include "../dreamcast/dreamcast/game/engine/loading.h"
#include "../dreamcast/dreamcast/game/engine/frameprof.h"

#include <kos.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- vid_mode ---- */
static const vid_mode_t s_vid_mode = { 640, 480 };
const vid_mode_t *vid_mode = &s_vid_mode;

/* ---- View & camera globals (engine/render.h) ---- */
float g_cam_x = 0.0f, g_cam_y = 0.0f;
float g_view_x = 0.0f, g_view_y = 0.0f, g_view_w = 640.0f, g_view_h = 480.0f, g_view_scale = 2.5f;
int g_view_row_ofs = 0;
float g_bg_zoom = 0.0f;
int g_render_clip = 0;
int srpc_hud_scale = 100, srpc_hud_position, srpc_hud_mode;

float srpc_stage_aspect(void) {
    int w = 640, h = 480;
    if (srpc_display.wide == SR_AUTO) platform_sdl_get_drawable_size(&w, &h);
    return srpc_aspect(srpc_display.wide, w, h);
}

int srpc_is_portrait(void) {
    int w = 640, h = 480;
    platform_sdl_get_drawable_size(&w, &h);
    return h > w;
}

/* Battle Play screen-space transform (draw_rect_screen*) */
static int s_sx_on = 0;
static float s_sx_k = 1.0f, s_sx_ox = 0.0f, s_sx_oy = 0.0f, s_sx_vw = 640.0f;

static uint32_t s_vbl_count = 0;
static uint32_t s_frame = 0;
static int s_gl_ok = 0;

/* Logical 4:3 (or optional fill-screen) viewport in physical drawable pixels */
static int s_win_w = 640, s_win_h = 480;
static int s_vp_x = 0, s_vp_y = 0, s_vp_w = 640, s_vp_h = 480;
static volatile int s_fill_screen = 0;
static volatile int s_touch_visible = 0;

void platform_gl_set_fill_screen(int fill) {
    __atomic_store_n(&s_fill_screen, fill ? 1 : 0, __ATOMIC_RELAXED);
}

void platform_gl_set_touch_visible(int visible) {
    __atomic_store_n(&s_touch_visible, visible ? 1 : 0, __ATOMIC_RELAXED);
}

/* ---- Color conversion helpers ---- */
static inline void argb1555_to_rgba8(uint16_t c, uint8_t dst[4]) {
    uint32_t r = (c >> 10) & 31u;
    uint32_t g = (c >> 5) & 31u;
    uint32_t b = c & 31u;
    dst[0] = (uint8_t)((r << 3) | (r >> 2));
    dst[1] = (uint8_t)((g << 3) | (g >> 2));
    dst[2] = (uint8_t)((b << 3) | (b >> 2));
    dst[3] = (c & 0x8000u) ? 255u : 0u;
}

static inline void rgb565_to_rgba8(uint16_t c, uint8_t dst[4]) {
    uint32_t r = (c >> 11) & 31u;
    uint32_t g = (c >> 5) & 63u;
    uint32_t b = c & 31u;
    dst[0] = (uint8_t)((r << 3) | (r >> 2));
    dst[1] = (uint8_t)((g << 2) | (g >> 4));
    dst[2] = (uint8_t)((b << 3) | (b >> 2));
    dst[3] = 255u;
}

static inline void argb4444_to_rgba8(uint16_t c, uint8_t dst[4]) {
    dst[0] = (uint8_t)(((c >> 8) & 15u) * 17u);
    dst[1] = (uint8_t)(((c >> 4) & 15u) * 17u);
    dst[2] = (uint8_t)((c & 15u) * 17u);
    dst[3] = (uint8_t)(((c >> 12) & 15u) * 17u);
}

/* ---- Palette RAM (1024 ARGB1555 entries -> 16x64 GL_RGBA LUT texture) ---- */
static uint16_t s_pal_ram[1024];
static uint8_t s_pal_rgba[1024 * 4];
static int s_pal_dirty = 1;
static GLuint s_pal_tex = 0;

void pvr_set_pal_entry(uint32_t idx, uint32_t value) {
    if (idx >= 1024)
        return;
    uint16_t v = (uint16_t)value;
    if (s_pal_ram[idx] != v) {
        s_pal_ram[idx] = v;
        argb1555_to_rgba8(v, &s_pal_rgba[idx * 4]);
        s_pal_dirty = 1;
    }
}

static void gl_sync_palette(void) {
    if (!s_gl_ok || !s_pal_dirty || !s_pal_tex)
        return;
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_pal_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 16, 64, GL_RGBA, GL_UNSIGNED_BYTE, s_pal_rgba);
    glActiveTexture(GL_TEXTURE0);
    s_pal_dirty = 0;
}

/* ---- VRAM allocation & lazy OpenGL texture cache ---- */
typedef struct VramAlloc {
    uint8_t *base;
    size_t size;
    uint64_t dirty_gen;
    uint64_t uploaded_gen;
    int loaded_via_txr_load;
    int pending_free;
    uint32_t direct_hash;
    uint32_t direct_hash_frame;
    GLuint gl_tex;
    int cached_w;
    int cached_h;
    int cached_base_fmt;
    int last_filter;
    int last_wrap_s;
    int last_wrap_t;
    struct VramAlloc *prev, *next;
} VramAlloc;

#define VRAM_PREFIX_MAGIC 0x5652414D414C4C4FULL

typedef struct {
    VramAlloc *alloc;
    uint64_t magic; /* keeps 16-byte alignment and validates live VRAM pointers */
} VramPrefix;

static VramAlloc *s_vram_head = NULL;
static uint32_t s_vram_used = 0;
static int s_in_scene = 0;

static void vram_free_now(VramAlloc *a) {
    VramPrefix *p = ((VramPrefix *)a->base) - 1;
    if (s_gl_ok && a->gl_tex)
        glDeleteTextures(1, &a->gl_tex);
    if (a->prev)
        a->prev->next = a->next;
    else
        s_vram_head = a->next;
    if (a->next)
        a->next->prev = a->prev;
    if (!a->pending_free && s_vram_used >= (uint32_t)a->size)
        s_vram_used -= (uint32_t)a->size;
    p->magic = 0;
    p->alloc = NULL;
    free(a);
    free(p);
}

static void vram_flush_deferred_frees(void) {
    VramAlloc *a = s_vram_head;
    while (a) {
        VramAlloc *next = a->next;
        if (a->pending_free)
            vram_free_now(a);
        a = next;
    }
}

pvr_ptr_t pvr_mem_malloc(size_t size) {
    size_t alloc_sz = size ? size : 4;
    VramPrefix *p = (VramPrefix *)calloc(1, sizeof(VramPrefix) + alloc_sz);
    VramAlloc *a;
    if (!p)
        return NULL;
    a = (VramAlloc *)calloc(1, sizeof(VramAlloc));
    if (!a) {
        free(p);
        return NULL;
    }
    p->alloc = a;
    p->magic = VRAM_PREFIX_MAGIC;
    a->base = (uint8_t *)(p + 1);
    a->size = size;
    a->dirty_gen = 1;
    a->last_filter = -1;
    a->last_wrap_s = -1;
    a->last_wrap_t = -1;
    a->next = s_vram_head;
    if (s_vram_head)
        s_vram_head->prev = a;
    s_vram_head = a;
    s_vram_used += (uint32_t)size;
    return (pvr_ptr_t)a->base;
}

void pvr_mem_free(pvr_ptr_t chunk) {
    VramPrefix *p;
    VramAlloc *a;
    if (!chunk)
        return;
    p = ((VramPrefix *)chunk) - 1;
    if (p->magic != VRAM_PREFIX_MAGIC || !p->alloc)
        return;
    a = p->alloc;
    if (a->pending_free)
        return;
    /* If freed mid-frame/mid-list (e.g. spr_atlas page_expand during deferred TR list),
     * keep the allocation and GL texture alive until pvr_scene_finish(). */
    if (s_in_scene) {
        if (s_vram_used >= (uint32_t)a->size)
            s_vram_used -= (uint32_t)a->size;
        a->pending_free = 1;
        return;
    }
    vram_free_now(a);
}

uint32_t pvr_mem_available(void) {
    const uint32_t cap = 64u * 1024u * 1024u;
    return s_vram_used < cap ? cap - s_vram_used : 0;
}

void pvr_txr_load(const void *src, pvr_ptr_t dst, uint32_t count) {
    uint8_t *d = (uint8_t *)dst;
    VramAlloc *a;
    if (!src || !d || !count)
        return;
    memcpy(d, src, count);
    /* Support both base pointers and interior offsets (e.g. cutscene/cs_draw.c partial row uploads). */
    for (a = s_vram_head; a; a = a->next) {
        if (d >= a->base && d < a->base + a->size) {
            a->loaded_via_txr_load = 1;
            a->dirty_gen++;
            return;
        }
    }
}

static uint32_t hash_bytes32(const uint8_t *p, size_t n) {
    uint32_t h = 2166136261u;
    size_t i;
    const uint32_t *w = (const uint32_t *)p;
    size_t nw = n >> 2;
    for (i = 0; i < nw; i++)
        h = (h ^ w[i]) * 16777619u;
    for (i = nw << 2; i < n; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

static inline VramAlloc *vram_find_exact(pvr_ptr_t ptr) {
    VramPrefix *p;
    if (!ptr)
        return NULL;
    p = ((VramPrefix *)ptr) - 1;
    if (p->magic != VRAM_PREFIX_MAGIC)
        return NULL;
    return p->alloc;
}

/* ---- PVR texture decoding / untwiddling -> GL texture ---- */
static uint8_t *s_tex_scratch = NULL;
static size_t s_tex_scratch_cap = 0;

static uint8_t *tex_scratch_get(size_t need) {
    if (need > s_tex_scratch_cap) {
        size_t cap = need < 65536 ? 65536 : need;
        uint8_t *p = (uint8_t *)realloc(s_tex_scratch, cap);
        if (!p)
            return NULL;
        s_tex_scratch = p;
        s_tex_scratch_cap = cap;
    }
    return s_tex_scratch;
}

static GLuint gl_bind_vram_texture(pvr_ptr_t base, int w, int h, int txr_fmt, int filter, int uv_clamp, int uv_flip) {
    VramAlloc *a = vram_find_exact(base);
    int base_fmt = txr_fmt & PVR_TXRFMT_BASE_MASK;
    int px_fmt = txr_fmt & PVR_TXRFMT_FMT_MASK;
    int is_vq = (txr_fmt & PVR_TXRFMT_VQ_ENABLE) != 0;
    int is_nontwid = (txr_fmt & PVR_TXRFMT_NONTWIDDLED) != 0;
    GLint gl_filter, wrap_s, wrap_t;

    if (!a || !s_gl_ok || w <= 0 || h <= 0)
        return 0;

    if (!a->gl_tex)
        glGenTextures(1, &a->gl_tex);

    glBindTexture(GL_TEXTURE_2D, a->gl_tex);

    /* Detect direct CPU writes into pvr_mem_malloc() buffers (e.g. ui/ui_draw.c s_vc_tex) */
    if (!a->loaded_via_txr_load && a->direct_hash_frame != s_frame) {
        uint32_t h32 = hash_bytes32(a->base, a->size);
        a->direct_hash_frame = s_frame;
        if (h32 != a->direct_hash) {
            a->direct_hash = h32;
            a->dirty_gen++;
        }
    }

    if (a->uploaded_gen != a->dirty_gen || a->cached_w != w || a->cached_h != h || a->cached_base_fmt != base_fmt) {
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

        if (px_fmt == PVR_TXRFMT_PAL4BPP) {
            /* Untwiddle 4-bit indices -> 1-byte GL_LUMINANCE (values 0..15) */
            size_t npx = (size_t)w * (size_t)h;
            uint8_t *dst = tex_scratch_get(npx);
            if (dst && a->size >= npx / 2) {
                int x, y;
                for (y = 0; y < h; y++) {
                    uint8_t *row = dst + (size_t)y * (size_t)w;
                    for (x = 0; x < w; x++) {
                        uint32_t m = sprpal_twiddle(x, y, w, h);
                        row[x] = (uint8_t)((a->base[m >> 1] >> ((m & 1) * 4)) & 15u);
                    }
                }
                glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, w, h, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, dst);
            }
        } else if (px_fmt == PVR_TXRFMT_PAL8BPP) {
            /* Untwiddle 8-bit indices -> 1-byte GL_LUMINANCE (values 0..255) */
            size_t npx = (size_t)w * (size_t)h;
            uint8_t *dst = tex_scratch_get(npx);
            if (dst && a->size >= npx) {
                if (is_nontwid) {
                    memcpy(dst, a->base, npx);
                } else {
                    int x, y;
                    for (y = 0; y < h; y++) {
                        uint8_t *row = dst + (size_t)y * (size_t)w;
                        for (x = 0; x < w; x++) {
                            row[x] = a->base[sprpal_twiddle(x, y, w, h)];
                        }
                    }
                }
                glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, w, h, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, dst);
            }
        } else if (is_vq) {
            /* VQ: 2048-byte codebook (256 entries x 4 u16 pixels in twiddled 2x2 order) + twiddled (w/2)x(h/2) indices */
            size_t npx = (size_t)w * (size_t)h;
            uint8_t *dst = tex_scratch_get(npx * 4);
            int bw = w / 2, bh = h / 2;
            if (dst && a->size >= 2048 + (size_t)bw * (size_t)bh) {
                const uint16_t *book = (const uint16_t *)a->base;
                const uint8_t *idx = a->base + 2048;
                int bx, by;
                for (by = 0; by < bh; by++) {
                    for (bx = 0; bx < bw; bx++) {
                        uint8_t code = idx[sprpal_twiddle(bx, by, bw, bh)];
                        const uint16_t *blk = book + (size_t)code * 4;
                        /* blk order: (0,0), (0,1), (1,0), (1,1) */
                        int i, j;
                        for (i = 0; i < 2; i++) {
                            for (j = 0; j < 2; j++) {
                                uint16_t c = blk[i * 2 + j];
                                uint8_t *out = dst + (((size_t)(by * 2 + j) * (size_t)w + (size_t)(bx * 2 + i)) * 4);
                                if (px_fmt == PVR_TXRFMT_RGB565)
                                    rgb565_to_rgba8(c, out);
                                else if (px_fmt == PVR_TXRFMT_ARGB4444)
                                    argb4444_to_rgba8(c, out);
                                else
                                    argb1555_to_rgba8(c, out);
                            }
                        }
                    }
                }
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, dst);
            }
        } else {
            /* Direct 16-bit color: ARGB1555, RGB565, ARGB4444 (linear or twiddled) -> RGBA8 */
            size_t npx = (size_t)w * (size_t)h;
            uint8_t *dst = tex_scratch_get(npx * 4);
            if (dst && a->size >= npx * 2) {
                const uint16_t *src16 = (const uint16_t *)a->base;
                if (is_nontwid) {
                    size_t i;
                    if (px_fmt == PVR_TXRFMT_RGB565) {
                        for (i = 0; i < npx; i++) rgb565_to_rgba8(src16[i], dst + i * 4);
                    } else if (px_fmt == PVR_TXRFMT_ARGB4444) {
                        for (i = 0; i < npx; i++) argb4444_to_rgba8(src16[i], dst + i * 4);
                    } else {
                        for (i = 0; i < npx; i++) argb1555_to_rgba8(src16[i], dst + i * 4);
                    }
                } else {
                    int x, y;
                    for (y = 0; y < h; y++) {
                        for (x = 0; x < w; x++) {
                            uint16_t c = src16[sprpal_twiddle(x, y, w, h)];
                            uint8_t *out = dst + ((size_t)y * (size_t)w + (size_t)x) * 4;
                            if (px_fmt == PVR_TXRFMT_RGB565)
                                rgb565_to_rgba8(c, out);
                            else if (px_fmt == PVR_TXRFMT_ARGB4444)
                                argb4444_to_rgba8(c, out);
                            else
                                argb1555_to_rgba8(c, out);
                        }
                    }
                }
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, dst);
            }
        }

        a->uploaded_gen = a->dirty_gen;
        a->cached_w = w;
        a->cached_h = h;
        a->cached_base_fmt = base_fmt;
        a->last_filter = -1;
        a->last_wrap_s = -1;
        a->last_wrap_t = -1;
    }

    /* Paletted index textures MUST always use GL_NEAREST so indices are not interpolated. */
    if (px_fmt == PVR_TXRFMT_PAL4BPP || px_fmt == PVR_TXRFMT_PAL8BPP)
        gl_filter = GL_NEAREST;
    else
        gl_filter = (filter == PVR_FILTER_BILINEAR) ? GL_LINEAR : GL_NEAREST;

    wrap_s = (uv_clamp & PVR_UVCLAMP_U) ? GL_CLAMP_TO_EDGE
           : (uv_flip & PVR_UVFLIP_U)   ? GL_MIRRORED_REPEAT
                                        : GL_REPEAT;
    wrap_t = (uv_clamp & PVR_UVCLAMP_V) ? GL_CLAMP_TO_EDGE
           : (uv_flip & PVR_UVFLIP_V)   ? GL_MIRRORED_REPEAT
                                        : GL_REPEAT;

    if (a->last_filter != gl_filter) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, gl_filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, gl_filter);
        a->last_filter = gl_filter;
    }
    if (a->last_wrap_s != wrap_s) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_s);
        a->last_wrap_s = wrap_s;
    }
    if (a->last_wrap_t != wrap_t) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_t);
        a->last_wrap_t = wrap_t;
    }

    return a->gl_tex;
}

/* ---- Shaders (GL 2.1 #version 120 / GLES 2.0 #version 100) ---- */
static GLuint s_prog = 0;
static GLuint s_vbo = 0;
static GLint s_u_tex = -1, s_u_pal = -1, s_u_mode = -1, s_u_pal_bank = -1;
static GLint s_u_alpha_test = -1, s_u_use_offset = -1, s_u_horizontal = -1, s_u_vertical = -1;

#if SRPC_USE_GLES2
#define GLSL_VS_HDR "#version 100\nprecision highp float;\n"
#define GLSL_FS_HDR "#version 100\n#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
#else
#define GLSL_VS_HDR "#version 120\n"
#define GLSL_FS_HDR "#version 120\n"
#endif

static const char *s_vs_src =
    GLSL_VS_HDR
    "attribute vec3 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec4 a_col;\n"
    "attribute vec3 a_off;\n"
    "uniform float u_horizontal;\n"
    "uniform float u_vertical;\n"
    "varying vec2 v_uv;\n"
    "varying vec4 v_col;\n"
    "varying vec3 v_off;\n"
    "void main() {\n"
    "    float nx = ((a_pos.x / 320.0) - 1.0) * u_horizontal;\n"
    "    float ny = (1.0 - (a_pos.y / 240.0)) * u_vertical;\n"
    "    float pz = max(a_pos.z, 1e-6);\n"
    "    float lz = log2(pz);\n"
    "    float nz = 1.0 - 2.0 * clamp((lz + 18.0) / 30.0, 0.0, 1.0);\n"
    "    float w = 1.0 / pz;\n"
    "    gl_Position = vec4(nx * w, ny * w, nz * w, w);\n"
    "    v_uv = a_uv;\n"
    "    v_col = a_col;\n"
    "    v_off = a_off;\n"
    "}\n";

static const char *s_fs_src =
    GLSL_FS_HDR
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_pal;\n"
    "uniform int u_mode;\n"
    "uniform float u_pal_bank;\n"
    "uniform float u_alpha_test;\n"
    "uniform float u_use_offset;\n"
    "varying vec2 v_uv;\n"
    "varying vec4 v_col;\n"
    "varying vec3 v_off;\n"
    "void main() {\n"
    "    vec4 texel = vec4(1.0);\n"
    "    if (u_mode == 1) {\n"
    "        texel = texture2D(u_tex, v_uv);\n"
    "    } else if (u_mode == 2) {\n"
    "        float idx = floor(texture2D(u_tex, v_uv).r * 255.0 + 0.5);\n"
    "        texel = texture2D(u_pal, vec2((idx + 0.5) / 16.0, (u_pal_bank + 0.5) / 64.0));\n"
    "    } else if (u_mode == 3) {\n"
    "        float idx = floor(texture2D(u_tex, v_uv).r * 255.0 + 0.5);\n"
    "        float col = mod(idx, 16.0);\n"
    "        float row = u_pal_bank * 16.0 + floor(idx / 16.0);\n"
    "        texel = texture2D(u_pal, vec2((col + 0.5) / 16.0, (row + 0.5) / 64.0));\n"
    "    }\n"
    "    vec4 out_col = texel * v_col;\n"
    "    if (u_use_offset > 0.5) {\n"
    "        out_col.rgb = min(out_col.rgb + v_off, vec3(1.0));\n"
    "    }\n"
    "    if (u_alpha_test > 0.5 && out_col.a < 0.5) {\n"
    "        discard;\n"
    "    }\n"
    "    gl_FragColor = out_col;\n"
    "}\n";

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint sh = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(sh, sizeof(log), NULL, log);
        SRPC_LOGE("render_gl: shader compile error: %s", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

int platform_gl_init(void) {
    GLuint vs, fs;
    GLint ok = 0;
    if (!platform_sdl_has_gl())
        return -1;
    if (srpc_gl_load_procs() != 0) {
        SRPC_LOGE("render_gl: failed to load OpenGL 2.1 entry points");
        return -1;
    }
    vs = compile_shader(GL_VERTEX_SHADER, s_vs_src);
    fs = compile_shader(GL_FRAGMENT_SHADER, s_fs_src);
    if (!vs || !fs)
        return -1;

    s_prog = glCreateProgram();
    glAttachShader(s_prog, vs);
    glAttachShader(s_prog, fs);
    glBindAttribLocation(s_prog, 0, "a_pos");
    glBindAttribLocation(s_prog, 1, "a_uv");
    glBindAttribLocation(s_prog, 2, "a_col");
    glBindAttribLocation(s_prog, 3, "a_off");
    glLinkProgram(s_prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    glGetProgramiv(s_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(s_prog, sizeof(log), NULL, log);
        SRPC_LOGE("render_gl: program link error: %s", log);
        glDeleteProgram(s_prog);
        s_prog = 0;
        return -1;
    }

    s_u_tex        = glGetUniformLocation(s_prog, "u_tex");
    s_u_pal        = glGetUniformLocation(s_prog, "u_pal");
    s_u_mode       = glGetUniformLocation(s_prog, "u_mode");
    s_u_pal_bank   = glGetUniformLocation(s_prog, "u_pal_bank");
    s_u_alpha_test = glGetUniformLocation(s_prog, "u_alpha_test");
    s_u_use_offset = glGetUniformLocation(s_prog, "u_use_offset");
    s_u_horizontal = glGetUniformLocation(s_prog, "u_horizontal");
    s_u_vertical   = glGetUniformLocation(s_prog, "u_vertical");

    glGenBuffers(1, &s_vbo);

    glGenTextures(1, &s_pal_tex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_pal_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, s_pal_rgba);
    glActiveTexture(GL_TEXTURE0);
    s_pal_dirty = 1;

    glUseProgram(s_prog);
    glUniform1i(s_u_tex, 0);
    glUniform1i(s_u_pal, 1);

    s_gl_ok = 1;
    diagnostics_write("GL vendor=%s GLSL=%s", (const char *)glGetString(GL_VENDOR),
                      (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION));
    SRPC_LOGI("render_gl: OpenGL ready (%s | %s)",
              (const char *)glGetString(GL_VERSION),
              (const char *)glGetString(GL_RENDERER));
    return 0;
}

void platform_gl_shutdown(void) {
    s_in_scene = 0;
    vram_flush_deferred_frees();
    if (s_gl_ok) {
        VramAlloc *a;
        for (a = s_vram_head; a; a = a->next) {
            if (a->gl_tex) {
                glDeleteTextures(1, &a->gl_tex);
                a->gl_tex = 0;
            }
        }
        if (s_pal_tex) {
            glDeleteTextures(1, &s_pal_tex);
            s_pal_tex = 0;
        }
        if (s_vbo) {
            glDeleteBuffers(1, &s_vbo);
            s_vbo = 0;
        }
        if (s_prog) {
            glDeleteProgram(s_prog);
            s_prog = 0;
        }
        s_gl_ok = 0;
    }
    free(s_tex_scratch);
    s_tex_scratch = NULL;
    s_tex_scratch_cap = 0;
}

int platform_gl_save_screenshot(const char *bmp_path) {
    int w = s_win_w, h = s_win_h;
    uint8_t *px;
    SDL_Surface *surf;
    int y, res = -1;
    if (!s_gl_ok || !bmp_path || w <= 0 || h <= 0)
        return -1;
    px = (uint8_t *)malloc((size_t)w * (size_t)h * 4);
    if (!px)
        return -1;
    glFinish();
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);

    /* Flip vertically from OpenGL bottom-up to top-down BMP */
    for (y = 0; y < h / 2; y++) {
        uint8_t *r0 = px + (size_t)y * (size_t)w * 4;
        uint8_t *r1 = px + (size_t)(h - 1 - y) * (size_t)w * 4;
        int x;
        for (x = 0; x < w * 4; x++) {
            uint8_t t = r0[x];
            r0[x] = r1[x];
            r1[x] = t;
        }
    }

    surf = SDL_CreateRGBSurfaceFrom(px, w, h, 32, w * 4,
                                    0x000000ffu, 0x0000ff00u, 0x00ff0000u, 0xff000000u);
    if (surf) {
        res = SDL_SaveBMP(surf, bmp_path);
        SDL_FreeSurface(surf);
    }
    free(px);
    return res;
}

/* ---- Geometry batching + TR back-to-front sorting ---- */
typedef struct {
    float x, y, z;
    float u, v;
    float r, g, b, a;
    float or_, og, ob;
} GlVert;

typedef struct {
    pvr_ptr_t txr_base;
    int txr_w, txr_h, txr_fmt, txr_filter;
    int uv_clamp, uv_flip;
    int culling, specular, textured;
    int screen;
    int clip_on;
    int clip_x0, clip_y0, clip_x1, clip_y1;
} GlDrawState;

typedef struct {
    GlVert v[3];
    GlDrawState st;
    float sort_z;
    uint32_t seq;
} TrTri;

static pvr_list_t s_cur_list = PVR_LIST_OP_POLY;
static int s_in_list = 0;
static GlDrawState s_cur_state;
static int s_clip_x0 = 0, s_clip_y0 = 0, s_clip_x1 = 640, s_clip_y1 = 480;

/* Triangle strip builder */
static GlVert s_strip_prev[2];
static int s_strip_len = 0;

/* Immediate batch buffer (OP / PT, and reused to flush sorted TR runs) */
static GlVert *s_batch = NULL;
static size_t s_batch_count = 0;
static size_t s_batch_cap = 0;
static GlDrawState s_batch_state;
static int s_batch_has_state = 0;

/* Translucent list triangle queue (sorted back-to-front at end of TR list) */
static TrTri *s_tr_tris = NULL;
static size_t s_tr_count = 0;
static size_t s_tr_cap = 0;
static uint32_t s_tr_seq = 0;

static int state_equal(const GlDrawState *a, const GlDrawState *b) {
    return a->screen == b->screen && a->textured == b->textured &&
           a->txr_base == b->txr_base &&
           a->txr_w == b->txr_w &&
           a->txr_h == b->txr_h &&
           a->txr_fmt == b->txr_fmt &&
           a->txr_filter == b->txr_filter &&
           a->uv_clamp == b->uv_clamp &&
           a->uv_flip == b->uv_flip &&
           a->culling == b->culling &&
           a->specular == b->specular &&
           a->clip_on == b->clip_on &&
           (!a->clip_on || (a->clip_x0 == b->clip_x0 && a->clip_y0 == b->clip_y0 &&
                            a->clip_x1 == b->clip_x1 && a->clip_y1 == b->clip_y1));
}

static void apply_scissor(const GlDrawState *st) {
    if (st->clip_on) {
        int sx0 = s_vp_x + (int)floorf((float)st->clip_x0 * (float)s_vp_w / 640.0f);
        int sx1 = s_vp_x + (int)ceilf((float)st->clip_x1 * (float)s_vp_w / 640.0f);
        int sy0_top = (int)floorf((float)st->clip_y0 * (float)s_vp_h / 480.0f);
        int sy1_top = (int)ceilf((float)st->clip_y1 * (float)s_vp_h / 480.0f);
        int sy = s_vp_y + s_vp_h - sy1_top;
        int sw = sx1 - sx0;
        int sh = sy1_top - sy0_top;
        if (sw < 0) sw = 0;
        if (sh < 0) sh = 0;
        glScissor(sx0, sy, sw, sh);
    } else {
        glScissor(s_vp_x, s_vp_y, s_vp_w, s_vp_h);
    }
}

static int s_screen;
void srpc_screen(int slot) { s_screen = slot; }

/* Keep each camera at its original 4:3 aspect. Landscape displays show
 * top/left and bottom/right. A stacked layout is available for tall windows. */
static void apply_screen(int slot) {
    if (!slot) return;
    int row = srpc_dual_requested() != 2;
    int gap = 2;
    int w = row ? (s_win_w-gap)/2 : s_win_w;
    int h = row ? s_win_h : (s_win_h-gap)/2;
    if (w * 3 > h * 4) w = h*4/3;
    else h = w*3/4;
    s_vp_w = w > 0 ? w : 1;
    s_vp_h = h > 0 ? h : 1;
    s_vp_x = row ? (s_win_w - 2*w - gap)/2 + (slot-1)*(w+gap) : (s_win_w-w)/2;
    s_vp_y = row ? (s_win_h-h)/2 : (s_win_h - 2*h - gap)/2 + (2-slot)*(h+gap);
    glViewport(s_vp_x, s_vp_y, s_vp_w, s_vp_h);
}

static void draw_now(pvr_list_t list, const GlDrawState *st, const GlVert *verts, size_t nverts) {
    int mode = 0;
    float pal_bank = 0.0f;
    if (!s_gl_ok || !nverts)
        return;

    gl_sync_palette();
    glUseProgram(s_prog);
    apply_screen(st->screen);
    apply_scissor(st);

    if (list == PVR_LIST_OP_POLY) {
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
        glUniform1f(s_u_alpha_test, 0.0f);
    } else if (list == PVR_LIST_PT_POLY) {
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
        glUniform1f(s_u_alpha_test, 1.0f);
    } else {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        glUniform1f(s_u_alpha_test, 0.0f);
    }

    if (st->culling == PVR_CULLING_CW) {
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
    } else if (st->culling == PVR_CULLING_CCW) {
        glEnable(GL_CULL_FACE);
        glCullFace(GL_FRONT);
    } else {
        glDisable(GL_CULL_FACE);
    }

    if (st->textured && st->txr_base) {
        int px_fmt = st->txr_fmt & PVR_TXRFMT_FMT_MASK;
        glActiveTexture(GL_TEXTURE0);
        if (gl_bind_vram_texture(st->txr_base, st->txr_w, st->txr_h, st->txr_fmt,
                                 st->txr_filter, st->uv_clamp, st->uv_flip)) {
            if (px_fmt == PVR_TXRFMT_PAL4BPP) {
                mode = 2;
                pal_bank = (float)(PVR_TXRFMT_PAL_BANK(st->txr_fmt) & 63);
            } else if (px_fmt == PVR_TXRFMT_PAL8BPP) {
                mode = 3;
                pal_bank = (float)(PVR_TXRFMT_PAL_BANK(st->txr_fmt) & 3);
            } else {
                mode = 1;
            }
        }
    }

    glUniform1i(s_u_mode, mode);
    glUniform1f(s_u_pal_bank, pal_bank);
    glUniform1f(s_u_use_offset, st->specular ? 1.0f : 0.0f);

    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nverts * sizeof(GlVert)), verts, GL_STREAM_DRAW);

    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GlVert), (const void *)offsetof(GlVert, x));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GlVert), (const void *)offsetof(GlVert, u));
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(GlVert), (const void *)offsetof(GlVert, r));
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(GlVert), (const void *)offsetof(GlVert, or_));

    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)nverts);
}

static float pvr_z_to_depth01(float pz);
static void clear_target(void) {
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, s_win_w, s_win_h);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    /* Clear depth to PVR_BGPLANE_Z (0.0001): matches KOS background-plane depth floor */
    SRPC_GL_CLEAR_DEPTH(pvr_z_to_depth01(PVR_BGPLANE_Z));
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glViewport(s_vp_x, s_vp_y, s_vp_w, s_vp_h);
    glEnable(GL_SCISSOR_TEST);
    glScissor(s_vp_x, s_vp_y, s_vp_w, s_vp_h);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glFrontFace(GL_CCW);
}

#include "frame_interpolation.inc"

static void batch_reserve(size_t add) {
    if (s_batch_count + add > s_batch_cap) {
        size_t cap = s_batch_cap ? s_batch_cap * 2 : 4096;
        while (cap < s_batch_count + add)
            cap *= 2;
        GlVert *p = (GlVert *)realloc(s_batch, cap * sizeof(GlVert));
        if (!p)
            return;
        s_batch = p;
        s_batch_cap = cap;
    }
}

static void batch_flush(void) {
    if (s_batch_count > 0 && s_batch_has_state) {
        gl_draw_verts(s_cur_list, &s_batch_state, s_batch, s_batch_count);
    }
    s_batch_count = 0;
    s_batch_has_state = 0;
}

static void emit_triangle(const GlVert *v0, const GlVert *v1, const GlVert *v2) {
    if (!s_gl_ok || !s_in_list)
        return;

    if (s_cur_list == PVR_LIST_TR_POLY) {
        if (s_tr_count >= s_tr_cap) {
            size_t cap = s_tr_cap ? s_tr_cap * 2 : 2048;
            TrTri *p = (TrTri *)realloc(s_tr_tris, cap * sizeof(TrTri));
            if (!p)
                return;
            s_tr_tris = p;
            s_tr_cap = cap;
        }
        TrTri *t = &s_tr_tris[s_tr_count++];
        t->v[0] = *v0;
        t->v[1] = *v1;
        t->v[2] = *v2;
        t->st = s_cur_state;
        t->sort_z = (v0->z + v1->z + v2->z) * (1.0f / 3.0f);
        t->seq = s_tr_seq++;
        return;
    }

    if (!s_batch_has_state) {
        s_batch_state = s_cur_state;
        s_batch_has_state = 1;
    } else if (!state_equal(&s_batch_state, &s_cur_state)) {
        batch_flush();
        s_batch_state = s_cur_state;
        s_batch_has_state = 1;
    }
    batch_reserve(3);
    if (s_batch_count + 3 <= s_batch_cap) {
        s_batch[s_batch_count++] = *v0;
        s_batch[s_batch_count++] = *v1;
        s_batch[s_batch_count++] = *v2;
    }
}

static int tr_tri_cmp(const void *pa, const void *pb) {
    const TrTri *a = (const TrTri *)pa;
    const TrTri *b = (const TrTri *)pb;
    if (a->sort_z < b->sort_z) return -1;
    if (a->sort_z > b->sort_z) return 1;
    return a->seq < b->seq ? -1 : (a->seq > b->seq ? 1 : 0);
}

static void flush_tr_sorted(void) {
    size_t i;
    if (s_tr_count == 0)
        return;
    qsort(s_tr_tris, s_tr_count, sizeof(TrTri), tr_tri_cmp);

    s_batch_count = 0;
    s_batch_has_state = 0;
    for (i = 0; i < s_tr_count; i++) {
        const TrTri *t = &s_tr_tris[i];
        if (!s_batch_has_state) {
            s_batch_state = t->st;
            s_batch_has_state = 1;
        } else if (!state_equal(&s_batch_state, &t->st)) {
            gl_draw_verts(PVR_LIST_TR_POLY, &s_batch_state, s_batch, s_batch_count);
            s_batch_count = 0;
            s_batch_state = t->st;
        }
        batch_reserve(3);
        if (s_batch_count + 3 <= s_batch_cap) {
            s_batch[s_batch_count++] = t->v[0];
            s_batch[s_batch_count++] = t->v[1];
            s_batch[s_batch_count++] = t->v[2];
        }
    }
    if (s_batch_count > 0 && s_batch_has_state) {
        gl_draw_verts(PVR_LIST_TR_POLY, &s_batch_state, s_batch, s_batch_count);
    }
    s_batch_count = 0;
    s_batch_has_state = 0;
    s_tr_count = 0;
    s_tr_seq = 0;
}

/* ---- PVR API implementation (dc/pvr.h) ---- */
int pvr_init(const pvr_init_params_t *params) {
    (void)params;
    return 0;
}

int pvr_wait_ready(void) {
    return 0;
}

static float pvr_z_to_depth01(float pz) {
    float lz = log2f(pz > 1e-6f ? pz : 1e-6f);
    float t = (lz + 18.0f) / 30.0f;
    float nz;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    nz = 1.0f - 2.0f * t;
    return (nz + 1.0f) * 0.5f;
}

void pvr_scene_begin(void) {
    s_in_scene = 1;
    if (!s_gl_ok)
        return;

    platform_sdl_get_drawable_size(&s_win_w, &s_win_h);
    /* Keep the same projection through all three PVR lists and both 120 Hz
     * passes. The view set before scene_begin is the single-player one. */
    float canvas_w = g_view_w > 640.0f && !s_screen ? g_view_w : 640.0f;
    float canvas_h = g_view_h > 480.0f && !s_screen ? g_view_h : 480.0f;
    static float last_canvas_w, last_canvas_h;
    static int last_win_w, last_win_h;
    if (last_canvas_w != canvas_w || last_canvas_h != canvas_h ||
        last_win_w != s_win_w || last_win_h != s_win_h)
        previous.count = 0;
    last_canvas_w = canvas_w;
    last_canvas_h = canvas_h;
    last_win_w = s_win_w;
    last_win_h = s_win_h;
    glUseProgram(s_prog);
    glUniform1f(s_u_horizontal, 640.0f / canvas_w);
    glUniform1f(s_u_vertical, 480.0f / canvas_h);
    if (s_win_h > s_win_w && !s_screen) {
        /* Portrait orientation: keep exact aspect ratio (2:3 for Seamless Portrait
         * gameplay, 4:3 for menus/bosses/cutscenes). When touch controls are shown,
         * frame the viewport cleanly in the upper gameplay area above the touch deck. */
        float scale = fminf(s_win_w / canvas_w, s_win_h / canvas_h);
        s_vp_w = (int)(canvas_w * scale + 0.5f);
        s_vp_h = (int)(canvas_h * scale + 0.5f);
        s_vp_x = (s_win_w - s_vp_w) / 2;
        if (__atomic_load_n(&s_touch_visible, __ATOMIC_RELAXED)) {
            int top_pad = (int)(s_win_h * 0.038f);
            int deck_h = (int)(s_win_w * 0.62f);
            int avail = s_win_h - top_pad - deck_h;
            int top_y;
            if (avail >= s_vp_h) {
                top_y = top_pad + (avail - s_vp_h) / 2;
            } else if (s_win_h - s_vp_h >= top_pad) {
                top_y = top_pad;
            } else {
                top_y = (s_win_h - s_vp_h) / 2;
            }
            s_vp_y = s_win_h - top_y - s_vp_h;
        } else {
            s_vp_y = (s_win_h - s_vp_h) / 2;
        }
    } else if (canvas_w > 640.0f || canvas_h > 480.0f) {
        float scale = fminf(s_win_w / canvas_w, s_win_h / canvas_h);
        s_vp_w = (int)(canvas_w * scale + 0.5f);
        s_vp_h = (int)(canvas_h * scale + 0.5f);
        s_vp_x = (s_win_w - s_vp_w) / 2;
        s_vp_y = (s_win_h - s_vp_h) / 2;
    } else if (!srpc_display.wide && !srpc_dual_requested() &&
               __atomic_load_n(&s_fill_screen, __ATOMIC_RELAXED)) {
        s_vp_x = 0;
        s_vp_y = 0;
        s_vp_w = s_win_w;
        s_vp_h = s_win_h;
    } else if (s_win_w * 3 >= s_win_h * 4) {
        s_vp_h = s_win_h;
        s_vp_w = (s_win_h * 4) / 3;
        s_vp_x = (s_win_w - s_vp_w) / 2;
        s_vp_y = 0;
    } else {
        s_vp_w = s_win_w;
        s_vp_h = (s_win_w * 3) / 4;
        s_vp_x = 0;
        s_vp_y = (s_win_h - s_vp_h) / 2;
    }

    clear_target();
    interpolate = platform_fast_frames();
    if (previous_pair != !!s_screen) previous.count = 0;
    previous_pair = !!s_screen;
    current.count = current.used = 0;
}

int pvr_scene_finish(void) {
    if (s_gl_ok) finish_interpolation();
    s_in_scene = 0;
    vram_flush_deferred_frees();
    s_vbl_count++;
    return 0;
}

int pvr_list_begin(pvr_list_t list) {
    s_cur_list = list;
    s_in_list = 1;
    s_strip_len = 0;
    s_batch_count = 0;
    s_batch_has_state = 0;
    if (list == PVR_LIST_TR_POLY) {
        s_tr_count = 0;
        s_tr_seq = 0;
    }
    return 0;
}

int pvr_list_finish(void) {
    if (!s_in_list)
        return 0;
    if (s_cur_list == PVR_LIST_TR_POLY)
        flush_tr_sorted();
    else
        batch_flush();
    s_in_list = 0;
    s_strip_len = 0;
    return 0;
}

void pvr_poly_cxt_col(pvr_poly_cxt_t *dst, pvr_list_t list) {
    memset(dst, 0, sizeof(*dst));
    dst->list_type = list;
    dst->gen.culling = PVR_CULLING_NONE;
}

void pvr_poly_cxt_txr(pvr_poly_cxt_t *dst, pvr_list_t list, int textureformat,
                      int tw, int th, pvr_ptr_t textureaddr, int filtering) {
    memset(dst, 0, sizeof(*dst));
    dst->list_type = list;
    dst->gen.culling = PVR_CULLING_NONE;
    dst->txr.format = textureformat;
    dst->txr.width = tw;
    dst->txr.height = th;
    dst->txr.base = textureaddr;
    dst->txr.filter = filtering;
    dst->txr.uv_clamp = PVR_UVCLAMP_NONE;
    dst->txr.uv_flip = PVR_UVFLIP_NONE;
}

void pvr_poly_compile(pvr_poly_hdr_t *dst, const pvr_poly_cxt_t *src) {
    memset(dst, 0, sizeof(*dst));
    dst->cmd = PVR_CMD_POLYHDR;
    dst->m0.clip_mode = (uint32_t)src->gen.clip_mode;
    dst->list_type = src->list_type;
    dst->txr_base = src->txr.base;
    dst->txr_w = src->txr.width;
    dst->txr_h = src->txr.height;
    dst->txr_fmt = src->txr.format;
    dst->txr_filter = src->txr.filter;
    dst->uv_clamp = (int)src->txr.uv_clamp;
    dst->uv_flip = (int)src->txr.uv_flip;
    dst->culling = src->gen.culling;
    dst->specular = src->gen.specular;
    dst->textured = (src->txr.base != NULL && src->txr.width > 0 && src->txr.height > 0);
}

int pvr_prim(const void *data, size_t size) {
    uint32_t cmd;
    if (!data || size < 4)
        return -1;
    cmd = *(const uint32_t *)data;

    if (cmd == PVR_CMD_POLYHDR && size >= sizeof(pvr_poly_hdr_t)) {
        const pvr_poly_hdr_t *h = (const pvr_poly_hdr_t *)data;
        s_strip_len = 0;
        s_cur_state.screen = s_screen;
        s_cur_state.txr_base = h->txr_base;
        s_cur_state.txr_w = h->txr_w;
        s_cur_state.txr_h = h->txr_h;
        s_cur_state.txr_fmt = h->txr_fmt;
        s_cur_state.txr_filter = h->txr_filter;
        s_cur_state.uv_clamp = h->uv_clamp;
        s_cur_state.uv_flip = h->uv_flip;
        s_cur_state.culling = h->culling;
        s_cur_state.specular = h->specular;
        s_cur_state.textured = h->textured;
        s_cur_state.clip_on = (h->m0.clip_mode == PVR_USERCLIP_INSIDE);
        s_cur_state.clip_x0 = s_clip_x0;
        s_cur_state.clip_y0 = s_clip_y0;
        s_cur_state.clip_x1 = s_clip_x1;
        s_cur_state.clip_y1 = s_clip_y1;
        return 0;
    }

    if (cmd == PVR_CMD_USERCLIP && size >= 32) {
        const uint32_t *w = (const uint32_t *)data;
        s_clip_x0 = (int)(w[4] * 32u);
        s_clip_y0 = (int)(w[5] * 32u);
        s_clip_x1 = (int)((w[6] + 1u) * 32u);
        s_clip_y1 = (int)((w[7] + 1u) * 32u);
        s_cur_state.clip_x0 = s_clip_x0;
        s_cur_state.clip_y0 = s_clip_y0;
        s_cur_state.clip_x1 = s_clip_x1;
        s_cur_state.clip_y1 = s_clip_y1;
        return 0;
    }

    if ((cmd == PVR_CMD_VERTEX || cmd == PVR_CMD_VERTEX_EOL) && size >= sizeof(pvr_vertex_t)) {
        const pvr_vertex_t *pv = (const pvr_vertex_t *)data;
        GlVert v;
        v.x = pv->x;
        v.y = pv->y;
        v.z = pv->z;
        v.u = pv->u;
        v.v = pv->v;
        v.a = (float)((pv->argb >> 24) & 0xffu) * (1.0f / 255.0f);
        v.r = (float)((pv->argb >> 16) & 0xffu) * (1.0f / 255.0f);
        v.g = (float)((pv->argb >> 8) & 0xffu) * (1.0f / 255.0f);
        v.b = (float)(pv->argb & 0xffu) * (1.0f / 255.0f);
        v.or_ = (float)((pv->oargb >> 16) & 0xffu) * (1.0f / 255.0f);
        v.og  = (float)((pv->oargb >> 8) & 0xffu) * (1.0f / 255.0f);
        v.ob  = (float)(pv->oargb & 0xffu) * (1.0f / 255.0f);

        if (s_strip_len == 0) {
            s_strip_prev[0] = v;
            s_strip_len = 1;
        } else if (s_strip_len == 1) {
            s_strip_prev[1] = v;
            s_strip_len = 2;
        } else {
            if ((s_strip_len & 1) == 0)
                emit_triangle(&s_strip_prev[0], &s_strip_prev[1], &v);
            else
                emit_triangle(&s_strip_prev[1], &s_strip_prev[0], &v);
            s_strip_prev[0] = s_strip_prev[1];
            s_strip_prev[1] = v;
            s_strip_len++;
        }

        if (cmd == PVR_CMD_VERTEX_EOL)
            s_strip_len = 0;
        return 0;
    }

    return 0;
}

uint32_t pvr_get_vbl_count(void) {
    return s_vbl_count;
}

/* ---- Render API (engine/render.h) ---- */
void render_set_view(float x, float y, float w, float h, float scale, int clip) {
    g_view_x = x;
    g_view_y = y;
    g_view_w = w;
    g_view_h = h;
    g_view_scale = scale;
    g_render_clip = clip != 0;
}

void render_reset_view(void) {
    render_set_view(0.0f, 0.0f, 640.0f, 480.0f, 2.5f, 0);
}

int render_clip_on(void) {
    return g_render_clip;
}

void render_emit_clip(void) {
    uint32_t w[8];
    int x0 = (int)g_view_x >> 5;
    int y0 = (int)g_view_y >> 5;
    int x1 = ((int)(g_view_x + g_view_w) >> 5) - 1;
    int y1 = ((int)(g_view_y + g_view_h) >> 5) - 1;
    if (!g_render_clip)
        return;
    memset(w, 0, sizeof(w));
    w[0] = PVR_CMD_USERCLIP;
    w[4] = (uint32_t)(x0 < 0 ? 0 : x0);
    w[5] = (uint32_t)(y0 < 0 ? 0 : y0);
    w[6] = (uint32_t)(x1 < 0 ? 0 : x1);
    w[7] = (uint32_t)(y1 < 0 ? 0 : y1);
    pvr_prim(w, sizeof(w));
}

void render_set_screen_xform(float k, float ox, float oy, float vw) {
    s_sx_on = 1;
    s_sx_k = k;
    s_sx_ox = ox;
    s_sx_oy = oy;
    s_sx_vw = vw;
}

void render_reset_screen_xform(void) {
    s_sx_on = 0;
}

static void sx_apply(float *x, float *y, float *w, float *h) {
    float cx = *x + *w * 0.5f;
    if (cx < 320.0f)
        *x = s_sx_ox + *x * s_sx_k;
    else
        *x = s_sx_ox + s_sx_vw - (640.0f - *x) * s_sx_k;
    *y = s_sx_oy + *y * s_sx_k;
    *w *= s_sx_k;
    *h *= s_sx_k;
}

void render_begin_frame(void) {
    pvr_wait_ready();
    pvr_scene_begin();
    s_frame++;
}

void render_end_frame(void) {
    pvr_scene_finish();
    if (s_gl_ok && s_frame % 60 == 1) {
        GLenum error = glGetError();
        if (error != GL_NO_ERROR)
            SRPC_LOGE("GL error 0x%04x at frame %u (texture allocations %u bytes)",
                      (unsigned)error, (unsigned)s_frame, s_vram_used);
    }
    platform_on_frame_end();
}

void render_begin_list(pvr_list_t list) {
    pvr_list_begin(list);
}

void render_end_list(void) {
    pvr_list_finish();
}

uint32_t render_vram_free(void) {
    return pvr_mem_available();
}

int tex_txr_format(const Texture *t, int bank) {
    int f = t->fmt | (t->twiddled ? PVR_TXRFMT_TWIDDLED : PVR_TXRFMT_NONTWIDDLED);
    if (bank < 0)
        bank = 0;
    if (t->fmt == PVR_TXRFMT_PAL4BPP)
        f |= PVR_TXRFMT_4BPP_PAL(bank & 63);
    else if (t->fmt == PVR_TXRFMT_PAL8BPP)
        f |= PVR_TXRFMT_8BPP_PAL(bank & 3);
    return f;
}

static void quad(const Texture *t, int bank, pvr_list_t list, float x, float y, float w, float h,
                 float u0, float v0, float u1, float v1, float z, uint32_t argb) {
    pvr_poly_cxt_t cxt;
    pvr_poly_hdr_t hdr;
    pvr_vertex_t v;
    if (t && t->ptr) {
        pvr_poly_cxt_txr(&cxt, list, tex_txr_format(t, bank), t->w, t->h, t->ptr, PVR_FILTER_NONE);
        u0 /= (float)t->w;
        u1 /= (float)t->w;
        v0 /= (float)t->h;
        v1 /= (float)t->h;
    } else {
        pvr_poly_cxt_col(&cxt, list);
    }
    pvr_poly_compile(&hdr, &cxt);
    render_hdr_clip(&hdr);
    pvr_prim(&hdr, sizeof(hdr));

    v.flags = PVR_CMD_VERTEX;
    v.argb = argb;
    v.oargb = 0;
    v.z = z;
    v.x = x;     v.y = y + h; v.u = u0; v.v = v1; pvr_prim(&v, sizeof(v));
    v.x = x;     v.y = y;     v.u = u0; v.v = v0; pvr_prim(&v, sizeof(v));
    v.x = x + w; v.y = y + h; v.u = u1; v.v = v1; pvr_prim(&v, sizeof(v));
    v.flags = PVR_CMD_VERTEX_EOL;
    v.x = x + w; v.y = y;     v.u = u1; v.v = v0; pvr_prim(&v, sizeof(v));
}

void draw_sprite_world(const Texture *t, pvr_list_t list, float wx, float wy, float w, float h,
                       float u0, float v0, float u1, float v1, int flip, float z, uint32_t argb) {
    draw_sprite_world_pal(t, -1, list, wx, wy, w, h, u0, v0, u1, v1, flip, z, argb);
}

void draw_sprite_world_pal(const Texture *t, int bank, pvr_list_t list, float wx, float wy, float w, float h,
                           float u0, float v0, float u1, float v1, int flip, float z, uint32_t argb) {
    float sx = VIEW_OX + (wx - g_cam_x) * VIEW_SCALE;
    float sy = VIEW_OY + (wy - g_cam_y) * VIEW_SCALE;
    float sw = w * VIEW_SCALE;
    float sh = h * VIEW_SCALE;
    float tmp;
    if (sx > VIEW_OX + g_view_w || sy > VIEW_OY + g_view_h || sx + sw < VIEW_OX || sy + sh < VIEW_OY)
        return;
    if (flip & 1) { tmp = u0; u0 = u1; u1 = tmp; }
    if (flip & 2) { tmp = v0; v0 = v1; v1 = tmp; }
    quad(t, bank, list, sx, sy, sw, sh, u0, v0, u1, v1, z, argb);
}

void draw_rect_screen(const Texture *t, pvr_list_t list, float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1, float z, uint32_t argb) {
    if (s_sx_on)
        sx_apply(&x, &y, &w, &h);
    quad(t, -1, list, x, y, w, h, u0, v0, u1, v1, z, argb);
}

void draw_rect_screen_pal(const Texture *t, int bank, pvr_list_t list, float x, float y, float w, float h,
                          float u0, float v0, float u1, float v1, float z, uint32_t argb) {
    if (s_sx_on)
        sx_apply(&x, &y, &w, &h);
    quad(t, bank, list, x, y, w, h, u0, v0, u1, v1, z, argb);
}

/* ---- File loader helper (pak_load + fs_open) ---- */
static uint8_t *read_all(const char *path, uint32_t *size) {
    file_t f;
    uint8_t *b;
    void *pb;
    switch (pak_load(path, &pb, size)) {
    case PAK_FOUND:
        return (uint8_t *)pb;
    case PAK_MISSING:
        return NULL;
    default:
        break;
    }
    f = fs_open(path, O_RDONLY);
    if (f == FILEHND_INVALID)
        return NULL;
    *size = (uint32_t)fs_total(f);
    b = (uint8_t *)malloc(*size ? *size : 4);
    if (b && loading_read(f, b, *size) != (ssize_t)*size) {
        free(b);
        b = NULL;
    }
    fs_close(f);
    return b;
}

int tex_load(Texture *t, const char *path) {
    static const int fmts[4] = {
        PVR_TXRFMT_ARGB1555,
        PVR_TXRFMT_RGB565,
        PVR_TXRFMT_ARGB4444,
        PVR_TXRFMT_ARGB4444 | PVR_TXRFMT_VQ_ENABLE
    };
    uint32_t n = 0;
    uint8_t *file = read_all(path, &n);
    if (!file)
        return -1;
    if (n < 12 || memcmp(file, "DCTX", 4) != 0) {
        free(file);
        return -1;
    }
    t->w = file[4] | (file[5] << 8);
    t->h = file[6] | (file[7] << 8);
    t->fmt = fmts[(file[8] | (file[9] << 8)) & 3];
    t->twiddled = (t->fmt & PVR_TXRFMT_VQ_ENABLE) != 0;
    t->bytes = t->twiddled ? (uint32_t)(2048 + t->w * t->h / 4) : (uint32_t)(t->w * t->h * 2);
    if (n < 12 + t->bytes) {
        free(file);
        return -1;
    }
    t->ptr = pvr_mem_malloc(t->bytes);
    if (!t->ptr) {
        free(file);
        return -1;
    }
    pvr_txr_load(file + 12, t->ptr, t->bytes);
    free(file);
    return 0;
}

void tex_free(Texture *t) {
    if (t->ptr)
        pvr_mem_free(t->ptr);
    t->ptr = NULL;
}

/* ---- Shared 64-row palette RAM allocator (writes into s_pal_ram / s_pal_tex) ---- */
enum { ROW_FREE = 0, ROW_PAL8 = 1, ROW_PAL4 = 2 };
static struct {
    uint8_t kind;
    uint16_t refs;
    uint16_t gen;
    uint16_t mask;
    uint16_t col[16];
    uint32_t last;
    uint8_t used_lazy;
} s_rows[PAL_ROWS];

static void write_pal_row(int row, const uint16_t col[16]) {
    int i;
    for (i = 0; i < 16; i++)
        pvr_set_pal_entry((uint32_t)(row * 16 + i), col[i]);
}

uint16_t pal8_rowmask(const uint8_t *texels, uint32_t n) {
    uint16_t m = 0;
    uint32_t i;
    for (i = 0; i < n; i++)
        m |= (uint16_t)(1u << (texels[i] >> 4));
    return m;
}

static int row_idle(int r) {
    return s_rows[r].kind == ROW_PAL4 && s_rows[r].refs == 0 &&
           (!s_rows[r].used_lazy || (s_frame - s_rows[r].last) >= 3);
}

static void row_release(int r) {
    s_rows[r].kind = ROW_FREE;
    s_rows[r].refs = 0;
    s_rows[r].mask = 0;
    s_rows[r].used_lazy = 0;
    s_rows[r].gen++;
}

/* pass 0: free rows and idle PAL4 rows (>= 3 frames unused);
 * pass 1: also any unreferenced PAL4 row (lazy UI takes another row on its next draw) */
static int pal8_row_ok(int r, int pass) {
    if (s_rows[r].kind == ROW_FREE)
        return 1;
    if (pass == 0)
        return row_idle(r);
    return s_rows[r].kind == ROW_PAL4 && s_rows[r].refs == 0;
}

int pal8_alloc(const uint16_t *pal, uint16_t rowmask) {
    int pass, bank, r;
    for (pass = 0; pass < 2; pass++) {
        for (bank = 0; bank < 4; bank++) {
            int ok = 1;
            for (r = 0; r < 16; r++) {
                /* Count expired (and on pass 1, any unreferenced) PAL4 rows as available.
                 * Otherwise menus/transitions block full-bank BGs like z61/z62 (0xFFFF)
                 * or Water Palace's underwater BG. */
                int row = bank * 16 + r;
                if ((rowmask & (1u << r)) && !pal8_row_ok(row, pass)) {
                    ok = 0;
                    break;
                }
            }
            if (ok) {
                for (r = 0; r < 16; r++) {
                    if (rowmask & (1u << r)) {
                        int row = bank * 16 + r;
                        if (s_rows[row].kind != ROW_FREE)
                            row_release(row);
                        s_rows[row].kind = ROW_PAL8;
                        s_rows[row].refs = 1;
                        memcpy(s_rows[row].col, pal + r * 16, 32);
                        write_pal_row(row, pal + r * 16);
                    }
                }
                return bank;
            }
        }
    }
    return -1;
}

void pal8_free(int bank, uint16_t rowmask) {
    int r;
    if (bank < 0 || bank >= 4)
        return;
    for (r = 0; r < 16; r++) {
        if ((rowmask & (1u << r)) && s_rows[bank * 16 + r].kind == ROW_PAL8)
            row_release(bank * 16 + r);
    }
}

static int row_fits(int r, const uint16_t col[16], uint16_t mask) {
    uint16_t both = s_rows[r].mask & mask;
    int i;
    for (i = 1; i < 16; i++)
        if ((both & (1u << i)) && s_rows[r].col[i] != col[i])
            return 0;
    return 1;
}

static int row_find(const uint16_t col[16], uint16_t mask) {
    int r, best = -1, free_r = -1;
    mask &= 0xfffe;
    for (r = 0; r < PAL_ROWS; r++) {
        if (s_rows[r].kind == ROW_PAL4 && row_fits(r, col, mask)) {
            if (best < 0 || __builtin_popcount(mask & s_rows[r].mask) > __builtin_popcount(mask & s_rows[best].mask))
                best = r;
        }
    }
    if (best >= 0) {
        int i;
        for (i = 1; i < 16; i++) {
            if ((mask & (1u << i)) && !(s_rows[best].mask & (1u << i))) {
                s_rows[best].col[i] = col[i];
                pvr_set_pal_entry((uint32_t)(best * 16 + i), col[i]);
            }
        }
        s_rows[best].mask |= mask;
        return best;
    }
    for (r = PAL_ROWS - 1; r >= 0; r--) {
        if (s_rows[r].kind == ROW_FREE) {
            free_r = r;
            break;
        }
    }
    if (free_r < 0) {
        for (r = PAL_ROWS - 1; r >= 0; r--) {
            if (row_idle(r)) {
                free_r = r;
                break;
            }
        }
    }
    /* Fallback: evict the least-recently-used unreferenced PAL4 row from an earlier frame
     * to avoid transient PAL4 starvation after a full-bank PAL8 allocation. */
    if (free_r < 0) {
        uint32_t best_age = 0;
        for (r = PAL_ROWS - 1; r >= 0; r--) {
            if (s_rows[r].kind == ROW_PAL4 && s_rows[r].refs == 0) {
                uint32_t age = s_frame - s_rows[r].last;
                if (age >= 1 && (free_r < 0 || age > best_age)) {
                    free_r = r;
                    best_age = age;
                }
            }
        }
    }
    /* Last resort: evict any unreferenced PAL4 row (different palette; step 1 checked row_fits). */
    if (free_r < 0) {
        for (r = PAL_ROWS - 1; r >= 0; r--) {
            if (s_rows[r].kind == ROW_PAL4 && s_rows[r].refs == 0) {
                free_r = r;
                break;
            }
        }
    }
    if (free_r < 0)
        return -1;
    r = free_r;
    s_rows[r].kind = ROW_PAL4;
    s_rows[r].refs = 0;
    s_rows[r].used_lazy = 0;
    s_rows[r].last = s_frame;
    s_rows[r].gen++;
    s_rows[r].mask = mask;
    memcpy(s_rows[r].col, col, 32);
    s_rows[r].col[0] = 0;
    write_pal_row(r, s_rows[r].col);
    return r;
}

int pal4_get(const uint16_t col[16], uint16_t mask) {
    int r = row_find(col, mask);
    if (r >= 0)
        s_rows[r].refs++;
    return r;
}

void pal4_put(int row) {
    if (row < 0 || row >= PAL_ROWS || s_rows[row].kind != ROW_PAL4 || s_rows[row].refs == 0)
        return;
    if (--s_rows[row].refs == 0 && !s_rows[row].used_lazy) {
        s_rows[row].kind = ROW_FREE;
        s_rows[row].mask = 0;
    }
}

int pal4_use(PalRef *ref, const uint16_t col[16], uint16_t mask) {
    int r = ref->row;
    if (r < 0 || r >= PAL_ROWS || s_rows[r].kind != ROW_PAL4 || s_rows[r].gen != ref->gen ||
        !row_fits(r, col, mask & 0xfffe) || (mask & 0xfffe & ~s_rows[r].mask)) {
        r = row_find(col, mask);
        if (r < 0) {
            ref->row = -1;
            return -1;
        }
        ref->row = (int16_t)r;
        ref->gen = s_rows[r].gen;
    }
    s_rows[r].used_lazy = 1;
    s_rows[r].last = s_frame;
    return r;
}

int pal_rows_used(int *pal8, int *pal4) {
    int r, a = 0, b = 0;
    for (r = 0; r < PAL_ROWS; r++) {
        if (s_rows[r].kind == ROW_PAL8) a++;
        else if (s_rows[r].kind == ROW_PAL4 && !row_idle(r)) b++;
    }
    if (pal8) *pal8 = a;
    if (pal4) *pal4 = b;
    return a + b;
}

int pal_rows_free(void) {
    return PAL_ROWS - pal_rows_used(NULL, NULL);
}

uint32_t pal_queued_writes(void) {
    return 0;
}

void pal_write_rows(int bank, uint16_t rowmask, const uint16_t *pal) {
    int r;
    if (bank < 0 || bank >= 4 || !pal)
        return;
    for (r = 0; r < 16; r++) {
        if (rowmask & (1u << r))
            write_pal_row(bank * 16 + r, pal + r * 16);
    }
}

/* ---- Sprite atlases (DSPR / DCPL / pt4 / argb1555) ---- */
static const uint8_t *dspr_image(const uint8_t *dspr, int i) {
    int np = dspr[6] | (dspr[7] << 8);
    return dspr + 16 + 4 * np + 16 * i;
}

static int dspr_count(const uint8_t *dspr, int field) {
    return dspr[field] | (dspr[field + 1] << 8);
}

static int page_upload(Texture *t, int fmt, int twiddled, int w, int h, const void *data, uint32_t bytes) {
    memset(t, 0, sizeof(*t));
    t->ptr = pvr_mem_malloc(bytes);
    if (!t->ptr)
        return -1;
    t->w = w;
    t->h = h;
    t->fmt = fmt;
    t->twiddled = twiddled;
    t->bytes = bytes;
    pvr_txr_load(data, t->ptr, bytes);
    return 0;
}

static int page_expand(SprAtlas *a, int page, const uint8_t *pt4) {
    int w = a->tex[page].w, h = a->tex[page].h, n = dspr_count(a->dspr, 8), i, x, y;
    uint32_t bytes = (uint32_t)w * (uint32_t)h * 2u;
    uint16_t *buf = (uint16_t *)calloc(1, bytes ? bytes : 2);
    Texture old = a->tex[page];
    if (!buf)
        return -1;
    for (i = 0; i < n; i++) {
        const uint8_t *im = dspr_image(a->dspr, i);
        int ix = im[2] | (im[3] << 8), iy = im[4] | (im[5] << 8);
        int iw = im[6] | (im[7] << 8), ih = im[8] | (im[9] << 8);
        const uint16_t *pal;
        if (im[0] != page || a->pal.image_pal[i] == SPRPAL_NONE)
            continue;
        pal = a->pal.pal + 16 * a->pal.image_pal[i];
        for (y = iy; y < iy + ih && y < h; y++)
            for (x = ix; x < ix + iw && x < w; x++)
                buf[y * w + x] = pal[sprpal_texel(pt4, w, h, x, y)];
    }
    if (old.ptr) {
        pvr_mem_free(old.ptr);
        a->vram -= old.bytes;
    }
    if (page_upload(&a->tex[page], PVR_TXRFMT_ARGB1555, 0, w, h, buf, bytes) != 0) {
        memset(&a->tex[page], 0, sizeof(a->tex[page]));
        free(buf);
        return -1;
    }
    a->vram += bytes;
    a->pal4[page] = 0;
    if ((a->flags & SPR_ATLAS_KEEP) && !(a->flags & SPR_ATLAS_BORROWED)) {
        free(a->argb[page]);
        a->argb[page] = buf;
    } else {
        free(buf);
    }
    return 0;
}

static int atlas_build(SprAtlas *a, int n_images) {
    int p, i, ok = 0;
    uint8_t *fail = NULL;
    if (a->pal.n_pal) {
        a->row = (int16_t *)malloc(sizeof(int16_t) * a->pal.n_pal);
        a->ref = (PalRef *)calloc(a->pal.n_pal, sizeof(PalRef));
        fail = (uint8_t *)calloc(a->pal.n_pal, 1);
        if (!a->row || !a->ref || !fail) {
            free(a->row); free(a->ref); free(fail);
            a->row = NULL; a->ref = NULL; fail = NULL;
        } else {
            for (i = 0; i < a->pal.n_pal; i++) {
                a->row[i] = -1;
                a->ref[i].row = -1;
            }
        }
    }
    for (p = 0; p < a->n_pages; p++) {
        const uint8_t *pg = a->dspr + 16 + 4 * p;
        int w = pg[0] | (pg[1] << 8), h = pg[2] | (pg[3] << 8);
        if (a->texels[p] && a->row &&
            page_upload(&a->tex[p], PVR_TXRFMT_PAL4BPP, 1, w, h, a->texels[p], (uint32_t)w * (uint32_t)h / 2u) == 0) {
            a->vram += (uint32_t)w * (uint32_t)h / 2u;
            a->pal4[p] = 1;
            ok++;
        } else if (a->argb[p] &&
                   page_upload(&a->tex[p], PVR_TXRFMT_ARGB1555, 0, w, h, a->argb[p], (uint32_t)w * (uint32_t)h * 2u) == 0) {
            a->vram += (uint32_t)w * (uint32_t)h * 2u;
            ok++;
        }
    }
    if (!(a->flags & SPR_ATLAS_LAZY) && a->row) {
        for (i = 0; i < n_images; i++) {
            int pal = a->pal.image_pal[i], pg = dspr_image(a->dspr, i)[0];
            if (pal == SPRPAL_NONE || pg >= a->n_pages || !a->pal4[pg] || a->row[pal] >= 0 || fail[pal])
                continue;
            a->row[pal] = (int16_t)pal4_get(a->pal.pal + 16 * pal, a->pal.pal_mask[pal]);
            if (a->row[pal] < 0)
                fail[pal] = 1;
        }
        for (p = 0; p < a->n_pages; p++) {
            int bad = 0;
            if (!a->pal4[p])
                continue;
            for (i = 0; i < n_images; i++) {
                int pal = a->pal.image_pal[i];
                if (dspr_image(a->dspr, i)[0] == p && pal != SPRPAL_NONE && fail[pal])
                    bad = 1;
            }
            if (bad)
                page_expand(a, p, a->texels[p]);
        }
        for (i = 0; i < a->pal.n_pal; i++) {
            int k, need = 0;
            if (a->row[i] < 0)
                continue;
            for (k = 0; k < n_images && !need; k++) {
                int pg = dspr_image(a->dspr, k)[0];
                need = a->pal.image_pal[k] == i && pg < a->n_pages && a->pal4[pg];
            }
            if (!need) {
                pal4_put(a->row[i]);
                a->row[i] = -1;
            }
        }
    }
    free(fail);
    return ok;
}

int spr_atlas_load(SprAtlas *a, const char *dir, const uint8_t *dspr, int flags) {
    char path[200];
    uint32_t sz;
    int p, n_images, ok;
    memset(a, 0, sizeof(*a));
    a->dspr = dspr;
    a->flags = flags | ((flags & SPR_ATLAS_LAZY) ? SPR_ATLAS_KEEP : 0);
    a->n_pages = dspr_count(dspr, 6);
    if (a->n_pages > SPR_ATLAS_PAGES)
        a->n_pages = SPR_ATLAS_PAGES;
    n_images = dspr_count(dspr, 8);
    snprintf(path, sizeof(path), "%s/palettes.bin", dir);
    a->palblob = read_all(path, &sz);
    if (a->palblob && sprpal_parse(&a->pal, a->palblob, sz, dspr_count(dspr, 6), n_images, dspr_count(dspr, 10)) != 0) {
        free(a->palblob);
        a->palblob = NULL;
        memset(&a->pal, 0, sizeof(a->pal));
    }
    for (p = 0; p < a->n_pages; p++) {
        const uint8_t *pg = dspr + 16 + 4 * p;
        int w = pg[0] | (pg[1] << 8), h = pg[2] | (pg[3] << 8);
        uint8_t *d;
        if (sprpal_page_is_pal4(&a->pal, p)) {
            snprintf(path, sizeof(path), "%s/atlas%d.pt4", dir, p);
            d = read_all(path, &sz);
            if (d && sz == (uint32_t)w * (uint32_t)h / 2u) {
                a->texels[p] = d;
                continue;
            }
            free(d);
        }
        snprintf(path, sizeof(path), "%s/atlas%d.argb1555", dir, p);
        d = read_all(path, &sz);
        if (d && sz == (uint32_t)w * (uint32_t)h * 2u)
            a->argb[p] = (uint16_t *)d;
        else
            free(d);
    }
    ok = atlas_build(a, n_images);
    if (!(a->flags & SPR_ATLAS_KEEP)) {
        for (p = 0; p < SPR_ATLAS_PAGES; p++) {
            free(a->texels[p]); a->texels[p] = NULL;
            free(a->argb[p]); a->argb[p] = NULL;
        }
    }
    return ok;
}

int spr_atlas_adopt(SprAtlas *a, const uint8_t *dspr, const SprPal *pal, uint8_t *const *texels,
                    uint16_t *const *argb, int flags) {
    int p;
    memset(a, 0, sizeof(*a));
    a->dspr = dspr;
    a->flags = flags | SPR_ATLAS_BORROWED | ((flags & SPR_ATLAS_LAZY) ? SPR_ATLAS_KEEP : 0);
    a->n_pages = dspr_count(dspr, 6);
    if (a->n_pages > SPR_ATLAS_PAGES)
        a->n_pages = SPR_ATLAS_PAGES;
    if (pal && pal->blob)
        a->pal = *pal;
    for (p = 0; p < a->n_pages; p++) {
        a->texels[p] = sprpal_page_is_pal4(&a->pal, p) ? texels[p] : NULL;
        a->argb[p] = a->texels[p] ? NULL : argb[p];
    }
    return atlas_build(a, dspr_count(dspr, 8));
}

void spr_atlas_free(SprAtlas *a) {
    int p, i;
    for (p = 0; p < SPR_ATLAS_PAGES; p++) {
        if (a->tex[p].ptr)
            pvr_mem_free(a->tex[p].ptr);
        if (!(a->flags & SPR_ATLAS_BORROWED)) {
            free(a->texels[p]);
            free(a->argb[p]);
        } else if (a->own_argb[p]) {
            free(a->argb[p]);
        }
    }
    if (a->row)
        for (i = 0; i < a->pal.n_pal; i++)
            if (a->row[i] >= 0)
                pal4_put(a->row[i]);
    free(a->row);
    free(a->ref);
    if (!(a->flags & SPR_ATLAS_BORROWED))
        free(a->palblob);
    memset(a, 0, sizeof(*a));
}

int spr_atlas_pal_row(SprAtlas *a, int pal) {
    if (!a->row || pal < 0 || pal >= a->pal.n_pal)
        return -1;
    if (a->flags & SPR_ATLAS_LAZY)
        return pal4_use(&a->ref[pal], a->pal.pal + 16 * pal, 0xfffe);
    if (a->row[pal] < 0)
        a->row[pal] = (int16_t)pal4_get(a->pal.pal + 16 * pal, 0xfffe);
    return a->row[pal];
}

int spr_atlas_bank(SprAtlas *a, int image, int pal) {
    int page, own, r;
    if (image < 0 || image >= dspr_count(a->dspr, 8))
        return -1;
    page = dspr_image(a->dspr, image)[0];
    if (page >= a->n_pages || !a->pal4[page])
        return -1;
    own = a->pal.image_pal[image];
    if (pal >= 0 && pal != own) {
        r = spr_atlas_pal_row(a, pal);
        if (r >= 0)
            return r;
    }
    if (own == SPRPAL_NONE)
        return -1;
    if (a->flags & SPR_ATLAS_LAZY) {
        r = pal4_use(&a->ref[own], a->pal.pal + 16 * own, a->pal.pal_mask[own]);
        if (r < 0 && a->texels[page] && page_expand(a, page, a->texels[page]) == 0)
            return -1;
        return r;
    }
    return a->row[own];
}

/* ---- Loading indicator (engine/loading.h) ---- */
static int s_loading_active = 0;

void loading_begin(void) { s_loading_active = 1; }
void loading_tick(void) {}
void loading_end(void) { s_loading_active = 0; }
int loading_active(void) { return s_loading_active; }

ssize_t loading_read(file_t f, void *buf, size_t n) {
    return fs_read(f, buf, n);
}

/* ---- Frame profiler stubs (engine/frameprof.h) ---- */
static char s_fp_scene[64] = "";
static int s_fp_gameplay = 0;

void frameprof_init(void) {}
int frameprof_enabled(void) { return 0; }

void frameprof_scene(const char *name, int gameplay) {
    if (name) {
        strncpy(s_fp_scene, name, sizeof(s_fp_scene) - 1);
        s_fp_scene[sizeof(s_fp_scene) - 1] = '\0';
        diagnostics_write("Scene %s (gameplay=%d)", s_fp_scene, gameplay);
    }
    s_fp_gameplay = gameplay;
}

const char *frameprof_scene_name(int *gameplay) {
    if (gameplay)
        *gameplay = s_fp_gameplay;
    return s_fp_scene;
}

void frameprof_work_end(void) {}
void frameprof_frame(void) {}
void frameprof_add(int section, uint32_t us) { (void)section; (void)us; }
void frameprof_flush(void) {}

/* Returns the active viewport in top-left drawable pixel coordinates (SDL convention),
 * converted from OpenGL's bottom-left origin via s_win_h - (s_vp_y + s_vp_h).
 * In single-screen mode (including Special Stage), this is the viewport computed by
 * pvr_scene_begin(). In dual-screen mode, apply_screen() overwrites s_vp_* per draw
 * call, so this reflects the viewport of whichever screen slot drew last. */
void platform_gl_get_viewport(int *x, int *y, int *w, int *h) {
    if (x) *x = s_vp_x;
    if (y) *y = s_win_h - (s_vp_y + s_vp_h);
    if (w) *w = s_vp_w;
    if (h) *h = s_vp_h;
}
