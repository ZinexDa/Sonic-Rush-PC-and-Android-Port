/* 3D model bridge for PC/Android (uses linker --wrap around dreamcast/game/model/model.c).
 *
 * Keeps model.c compiled without _arch_dreamcast (pure C skinning/lighting/clipping, zero SH-4 asm)
 * while still uploading DCM textures to VRAM and routing dcm_host_emit vertices into pvr_prim()
 * with exact OP/PT/TR list filtering, material states, UV wrap/flip, culling, and color shift. */
#include "../dreamcast/dreamcast/game/model/model.h"
#include "../dreamcast/dreamcast/game/engine/render.h"
#include <dc/pvr.h>

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Real functions inside libsrdc_model.a (model/model.c) */
int __real_dcm_model_load(dcm_model_t *m, const void *data, size_t size, int upload_textures);
void __real_dcm_model_free(dcm_model_t *m);
int __real_dcm_draw_ex(const dcm_model_t *m, const dcm_mtx_t *palette, const dcm_mtx_t *model_mtx,
                       const dcm_camera_t *cam, const uint8_t *vis, const dcm_lights_t *lights,
                       const dcm_draw_opts_t *opts, const dcm_matstate_t *states);
void __real_dcm_set_color_shift(int r, int g, int b);

static int s_shift_on = 0;
static uint32_t s_shift_oargb = 0;

void __wrap_dcm_set_color_shift(int r, int g, int b) {
    int c[3] = { r, g, b }, i;
    s_shift_on = (r | g | b) != 0;
    s_shift_oargb = 0;
    for (i = 0; i < 3; i++) {
        int v = c[i] < -31 ? -31 : c[i] > 31 ? 31 : c[i];
        if (v > 0)
            s_shift_oargb |= (uint32_t)(v * 255 / 31) << (16 - 8 * i);
    }
    __real_dcm_set_color_shift(r, g, b);
}

int __wrap_dcm_model_load(dcm_model_t *m, const void *data, size_t size, int upload_textures) {
    int r = __real_dcm_model_load(m, data, size, 0);
    if (r != 0)
        return r;
    if (upload_textures && m->hdr) {
        uint32_t i;
        for (i = 0; i < m->hdr->num_textures; i++) {
            const dcm_texture_t *t = &m->textures[i];
            pvr_ptr_t p = pvr_mem_malloc(t->size);
            if (!p) {
                /* Free already-allocated textures */
                uint32_t j;
                for (j = 0; j < i; j++) {
                    if (m->tex_vram[j]) {
                        pvr_mem_free((pvr_ptr_t)m->tex_vram[j]);
                        m->tex_vram[j] = NULL;
                    }
                }
                __real_dcm_model_free(m);
                return -3;
            }
            pvr_txr_load(m->base + t->ofs, p, t->size);
            m->tex_vram[i] = (void *)p;
        }
    }
    return 0;
}

void __wrap_dcm_model_free(dcm_model_t *m) {
    if (m && m->hdr) {
        uint32_t i;
        for (i = 0; i < m->hdr->num_textures; i++) {
            if (m->tex_vram[i]) {
                pvr_mem_free((pvr_ptr_t)m->tex_vram[i]);
                m->tex_vram[i] = NULL;
            }
        }
    }
    __real_dcm_model_free(m);
}

/* Active draw context for dcm_host_emit callback */
static const dcm_model_t *s_cur_m = NULL;
static const dcm_matstate_t *s_cur_st = NULL;
static const dcm_draw_opts_t *s_cur_opts = NULL;
static int s_last_mat = -1;
static int s_last_skip = 0;

static int mat_class(const dcm_model_t *m, const dcm_material_t *mat, int alpha, uint16_t texture) {
    if (alpha < 31 || ((mat->flags & DCM_MF_TRANSLUCENT) && texture == mat->texture))
        return DCM_CLASS_TR;
    if (texture != 0xFFFF && texture < m->hdr->num_textures)
        return m->tex_class[texture];
    return DCM_CLASS_OP;
}

static void submit_mat_header(const dcm_model_t *m, int material, int list) {
    static const int fmts[3] = { PVR_TXRFMT_ARGB1555, PVR_TXRFMT_RGB565, PVR_TXRFMT_ARGB4444 };
    const dcm_material_t *mat = &m->materials[material];
    uint16_t tex_idx = s_cur_st ? s_cur_st[material].texture : mat->texture;
    pvr_poly_cxt_t cxt;
    pvr_poly_hdr_t hdr;
    int cull;

    if (tex_idx != 0xFFFF && tex_idx < m->hdr->num_textures && m->tex_vram[tex_idx]) {
        const dcm_texture_t *t = &m->textures[tex_idx];
        int fl = mat->flags;
        int clamp = 0, flip = 0;
        if (!(fl & DCM_MF_REPEAT_S))
            clamp |= PVR_UVCLAMP_U;
        else if (fl & DCM_MF_FLIP_S)
            flip |= PVR_UVFLIP_U;
        if (!(fl & DCM_MF_REPEAT_T))
            clamp |= PVR_UVCLAMP_V;
        else if (fl & DCM_MF_FLIP_T)
            flip |= PVR_UVFLIP_V;
        pvr_poly_cxt_txr(&cxt, (pvr_list_t)list, fmts[t->format % 3] | PVR_TXRFMT_NONTWIDDLED,
                         t->width, t->height, (pvr_ptr_t)m->tex_vram[tex_idx], PVR_FILTER_NONE);
        cxt.txr.uv_clamp = (pvr_uv_clamp_t)clamp;
        cxt.txr.uv_flip = (pvr_uv_flip_t)flip;
    } else {
        pvr_poly_cxt_col(&cxt, (pvr_list_t)list);
    }

    if ((mat->flags & (DCM_MF_CULL_BACK | DCM_MF_CULL_FRONT)) == DCM_MF_CULL_BACK)
        cull = PVR_CULLING_CW;
    else if ((mat->flags & (DCM_MF_CULL_BACK | DCM_MF_CULL_FRONT)) == DCM_MF_CULL_FRONT)
        cull = PVR_CULLING_CCW;
    else
        cull = PVR_CULLING_NONE;
    cxt.gen.culling = cull;
    if (s_shift_on && s_shift_oargb)
        cxt.gen.specular = PVR_SPECULAR_ENABLE;

    pvr_poly_compile(&hdr, &cxt);
    render_hdr_clip(&hdr);
    pvr_prim(&hdr, sizeof(hdr));
}

static void gl_model_emit(int material, const float *xyzuv, uint32_t argb, int eol) {
    pvr_vertex_t pv;
    if (!s_cur_m || !s_cur_opts || material < 0 || material >= (int)s_cur_m->hdr->num_materials)
        return;

    if (material != s_last_mat) {
        const dcm_material_t *mat = &s_cur_m->materials[material];
        int alpha = s_cur_st ? s_cur_st[material].alpha : mat->alpha;
        uint16_t tex = s_cur_st ? s_cur_st[material].texture : mat->texture;
        int cls = mat_class(s_cur_m, mat, alpha, tex);
        int want = (cls == DCM_CLASS_OP) ? PVR_LIST_OP_POLY
                 : (cls == DCM_CLASS_TR) ? PVR_LIST_TR_POLY
                                         : s_cur_opts->pt_list;
        s_last_mat = material;
        s_last_skip = (want != s_cur_opts->list);
        if (!s_last_skip)
            submit_mat_header(s_cur_m, material, s_cur_opts->list);
    }

    if (s_last_skip)
        return;

    pv.flags = eol ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
    pv.x = xyzuv[0];
    pv.y = xyzuv[1];
    pv.z = xyzuv[2];
    pv.u = xyzuv[3];
    pv.v = xyzuv[4];
    pv.argb = argb;
    pv.oargb = s_shift_on ? s_shift_oargb : 0;
    pvr_prim(&pv, sizeof(pv));
}

int __wrap_dcm_draw_ex(const dcm_model_t *m, const dcm_mtx_t *palette, const dcm_mtx_t *model_mtx,
                       const dcm_camera_t *cam, const uint8_t *vis, const dcm_lights_t *lights,
                       const dcm_draw_opts_t *opts, const dcm_matstate_t *states) {
    dcm_emit_hook_t prev_hook = dcm_host_emit;
    const dcm_model_t *prev_m = s_cur_m;
    const dcm_matstate_t *prev_st = s_cur_st;
    const dcm_draw_opts_t *prev_opts = s_cur_opts;
    int prev_mat = s_last_mat;
    int prev_skip = s_last_skip;
    int sent;

    s_cur_m = m;
    s_cur_st = states;
    s_cur_opts = opts;
    s_last_mat = -1;
    s_last_skip = 0;
    dcm_host_emit = gl_model_emit;

    sent = __real_dcm_draw_ex(m, palette, model_mtx, cam, vis, lights, opts, states);

    dcm_host_emit = prev_hook;
    s_cur_m = prev_m;
    s_cur_st = prev_st;
    s_cur_opts = prev_opts;
    s_last_mat = prev_mat;
    s_last_skip = prev_skip;
    return sent;
}

int __wrap_dcm_draw(const dcm_model_t *m, const dcm_mtx_t *palette, const dcm_mtx_t *model_mtx,
                    const dcm_camera_t *cam, const uint8_t *vis, const dcm_lights_t *lights,
                    const dcm_draw_opts_t *opts) {
    return __wrap_dcm_draw_ex(m, palette, model_mtx, cam, vis, lights, opts, NULL);
}
