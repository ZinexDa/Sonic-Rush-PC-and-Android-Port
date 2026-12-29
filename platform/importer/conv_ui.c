/* Pure-C Sonic Rush UI-module data & background converter.
 * Exact port of dreamcast/game/ui/tools/{uidata.py, uibg.py} + atlas_pal4.py. */
#include "ds_prim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const kLangs[6] = {"jpn", "eng", "fra", "deu", "ita", "spa"};

/* ============================================================================
 * 1. uidata.bin ("RUID" v1)
 * ============================================================================ */
static int add_raw_sec(DsSection *secs, uint32_t *nsec, const char *name,
                       const uint8_t *arm9, uint32_t a9len,
                       const uint8_t *ov0, uint32_t ov0len,
                       uint32_t addr, uint32_t size) {
    const uint8_t *p = ds_rom_mem(arm9, a9len, ov0, ov0len, addr, size);
    if (!p) return SRDC_ERR_FORMAT;
    memset(secs[*nsec].name, 0, 12);
    snprintf(secs[*nsec].name, 12, "%s", name);
    secs[*nsec].data = p;
    secs[*nsec].size = size;
    (*nsec)++;
    return SRDC_OK;
}

static int build_uidata(const uint8_t *arm9, uint32_t a9len,
                        const uint8_t *ov0, uint32_t ov0len,
                        const char *ui_dir) {
    DsSection secs[48];
    uint32_t nsec = 0;
    DsBuf tb_thr = {0}, sb_thr = {0}, ta_anim = {0};
    int rc = SRDC_OK;

    /* Helper macro */
    #define RAW(NM, AD, SZ) do { \
        rc = add_raw_sec(secs, &nsec, (NM), arm9, a9len, ov0, ov0len, (AD), (SZ)); \
        if (rc != SRDC_OK) goto cleanup; \
    } while (0)

    RAW("gauge_pal", 0x02364D60u, 16);
    RAW("time_div",  0x02364D70u, 28);

    /* tb_thr: 27 pointers @ 0x020791D0 -> u32[10] */
    for (uint32_t i = 0; i < 27u; i++) {
        const uint8_t *pp = ds_rom_mem(arm9, a9len, ov0, ov0len, 0x020791D0u + 4u * i, 4);
        if (!pp) { rc = SRDC_ERR_FORMAT; goto cleanup; }
        const uint8_t *tp = ds_rom_mem(arm9, a9len, ov0, ov0len, ds_rd32(pp), 40);
        if (!tp) { rc = SRDC_ERR_FORMAT; goto cleanup; }
        ds_buf_append(&tb_thr, tp, 40);
    }
    snprintf(secs[nsec].name, 12, "tb_thr");
    secs[nsec].data = tb_thr.data; secs[nsec].size = tb_thr.len; nsec++;

    RAW("tb_norm", 0x02078F90u, 40);
    RAW("tb_boss", 0x02079008u, 40);

    /* sb_thr: 41 pointers @ 0x02079198 -> u32[10] */
    for (uint32_t i = 0; i < 41u; i++) {
        const uint8_t *pp = ds_rom_mem(arm9, a9len, ov0, ov0len, 0x02079198u + 4u * i, 4);
        if (!pp) { rc = SRDC_ERR_FORMAT; goto cleanup; }
        const uint8_t *tp = ds_rom_mem(arm9, a9len, ov0, ov0len, ds_rd32(pp), 40);
        if (!tp) { rc = SRDC_ERR_FORMAT; goto cleanup; }
        ds_buf_append(&sb_thr, tp, 40);
    }
    snprintf(secs[nsec].name, 12, "sb_thr");
    secs[nsec].data = sb_thr.data; secs[nsec].size = sb_thr.len; nsec++;

    RAW("sb_bonus",  0x02078EF0u, 40);
    RAW("rank_boss", 0x02078B48u, 16);
    RAW("rank_norm", 0x02078B58u, 16);
    RAW("lbl_boss",  0x02078B30u, 12);
    RAW("lbl_norm",  0x02078B3Cu, 12);
    RAW("cd_name_s", 0x020732E8u, 18);
    RAW("cd_name_b", 0x020732B8u, 13);
    RAW("cd_gw",     0x020733DCu, 40);
    RAW("cd_actx",   0x020732D8u, 16);
    RAW("cd_act_ex", 0x020732C8u, 14);
    RAW("cd_act_bs", 0x02073294u, 10);
    RAW("cd_act_1",  0x020732A0u, 11);
    RAW("cd_act_2",  0x020732ACu, 11);
    RAW("cd_model",  0x0207346Cu, 160);
    RAW("tc_char_a", 0x02076B4Cu, 4);
    RAW("tc_char_b", 0x02076B50u, 4);
    RAW("tc_text2",  0x02076B54u, 6);
    RAW("tc_text1",  0x02076B68u, 12);
    RAW("tc_lang",   0x02076B74u, 12);
    RAW("tc_gw",     0x02076B80u, 16);
    RAW("tc_p180x",  0x02076B90u, 36);
    RAW("tc_p180y",  0x02076BB4u, 72);
    RAW("zone_ord_s",0x02074BC4u, 9);
    RAW("zone_ord_b",0x02074BD0u, 9);
    RAW("go_str",    0x0207A0CCu, 120);
    RAW("go_w",      0x0207A09Cu, 24);
    RAW("to_str",    0x0207A144u, 120);
    RAW("to_w",      0x0207A0B4u, 24);
    RAW("shake",     0x0207323Cu, 38);

    for (uint32_t i = 0; i < 6u; i++) {
        const uint8_t *pp = ds_rom_mem(arm9, a9len, ov0, ov0len, 0x02078B68u + 4u * i, 4);
        if (!pp) { rc = SRDC_ERR_FORMAT; goto cleanup; }
        const uint8_t *tp = ds_rom_mem(arm9, a9len, ov0, ov0len, ds_rd32(pp), 30);
        if (!tp) { rc = SRDC_ERR_FORMAT; goto cleanup; }
        ds_buf_append(&ta_anim, tp, 30);
    }
    snprintf(secs[nsec].name, 12, "ta_anim");
    secs[nsec].data = ta_anim.data; secs[nsec].size = ta_anim.len; nsec++;

    RAW("ta_dx",     0x02078B24u, 10);
    RAW("ta_pal",    0x020732FCu, 30);
    RAW("pause_lut", 0x0207BA24u, 16);
    #undef RAW

    {
        char path[1024];
        ds_path_join(path, sizeof(path), ui_dir, "uidata.bin");
        rc = ds_write_section_table("RUID", secs, nsec, path);
    }

cleanup:
    ds_buf_free(&tb_thr);
    ds_buf_free(&sb_thr);
    ds_buf_free(&ta_anim);
    return rc;
}

/* ============================================================================
 * 2. uibg.py exact shelf packer & BBG helpers
 * ============================================================================ */
typedef struct {
    uint16_t  w, h;
    int16_t   ox, oy;
    uint16_t *px; /* w * h ARGB1555 */
} UiImg;

static void ui_img_free(UiImg *im) {
    free(im->px);
    memset(im, 0, sizeof(*im));
}

static void slot_pal256(uint16_t out[256], const uint16_t *pal, uint32_t npal, uint16_t pofs,
                        const uint16_t *extra16, int has_extra16) {
    memset(out, 0, 256 * sizeof(uint16_t));
    for (uint32_t i = 0; i < npal; i++) {
        if ((uint32_t)pofs + i < 256u) out[pofs + i] = pal[i];
    }
    if (has_extra16) {
        for (uint32_t i = 0; i < 16u; i++) out[i] = extra16[i];
    }
}

static int expand_rect(const DsBbgEx *b, const uint16_t pal256[256],
                       int x0, int y0, int x1, int y1, UiImg *out) {
    memset(out, 0, sizeof(*out));
    int w = x1 - x0, h = y1 - y0;
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    out->w = (uint16_t)w;
    out->h = (uint16_t)h;
    out->px = (uint16_t *)calloc((w && h) ? (size_t)w * (size_t)h : 1u, sizeof(uint16_t));
    if (!out->px) return SRDC_ERR_NOMEM;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            uint8_t p = (x >= 0 && x < (int)b->w && y >= 0 && y < (int)b->h) ? b->px[y * b->w + x] : 0u;
            out->px[(y - y0) * w + (x - x0)] = p ? ds_bgr555_to_argb1555(pal256[p], 1) : 0u;
        }
    }
    return SRDC_OK;
}

static void px_bbox(const DsBbgEx *b, int x0, int y0, int x1, int y1,
                    int *ox0, int *oy0, int *ox1, int *oy1) {
    int bx0 = x1, by0 = y1, bx1 = -1, by1 = -1;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            if (b->px[y * b->w + x]) {
                if (x < bx0) bx0 = x;
                if (y < by0) by0 = y;
                if (x + 1 > bx1) bx1 = x + 1;
                if (y + 1 > by1) by1 = y + 1;
            }
        }
    }
    if (bx1 < 0) { *ox0 = x0; *oy0 = y0; *ox1 = x0; *oy1 = y0; }
    else         { *ox0 = bx0; *oy0 = by0; *ox1 = bx1; *oy1 = by1; }
}

static int find_vperiod(const DsBbgEx *b, int maxp) {
    for (int p = 1; p <= maxp; p++) {
        int ok = 1;
        for (int y = 0; y < (int)b->h - p && ok; y++) {
            if (memcmp(b->px + y * b->w, b->px + (y + p) * b->w, b->w) != 0) ok = 0;
        }
        if (ok) return p;
    }
    return 0;
}

static int find_hperiod(const DsBbgEx *b, int xstart, int maxp) {
    int len = (int)b->w - xstart;
    for (int p = 1; p <= maxp; p++) {
        int ok = 1;
        for (int i = 0; i < len - p && ok; i++) {
            for (int y = 0; y < (int)b->h; y++) {
                if (b->px[y * b->w + xstart + i] != b->px[y * b->w + xstart + i + p]) {
                    ok = 0; break;
                }
            }
        }
        if (ok) return p;
    }
    return 0;
}

/* Exact port of uibg.py cut_border */
static void cut_border(UiImg *im) {
    int w = im->w, h = im->h;
    if (w <= 0 || h <= 0) return;
    int corners[4][2] = {{0, 0}, {0, w - 1}, {h - 1, 0}, {h - 1, w - 1}};
    int *qx = (int *)malloc((size_t)w * (size_t)h * sizeof(int));
    int *qy = (int *)malloc((size_t)w * (size_t)h * sizeof(int));
    if (!qx || !qy) { free(qx); free(qy); return; }
    for (int ci = 0; ci < 4; ci++) {
        int cy = corners[ci][0], cx = corners[ci][1];
        uint16_t c = im->px[cy * w + cx];
        if (!c || c == im->px[w / 2]) continue;
        int top = 0;
        qx[top] = cx; qy[top] = cy; top++;
        while (top > 0) {
            top--;
            int x = qx[top], y = qy[top];
            if (x >= 0 && x < w && y >= 0 && y < h && im->px[y * w + x] == c) {
                im->px[y * w + x] = 0;
                if (y + 1 < h && im->px[(y + 1) * w + x] == c) { qx[top] = x; qy[top] = y + 1; top++; }
                if (y - 1 >= 0 && im->px[(y - 1) * w + x] == c) { qx[top] = x; qy[top] = y - 1; top++; }
                if (x + 1 < w && im->px[y * w + (x + 1)] == c) { qx[top] = x + 1; qy[top] = y; top++; }
                if (x - 1 >= 0 && im->px[y * w + (x - 1)] == c) { qx[top] = x - 1; qy[top] = y; top++; }
            }
        }
    }
    free(qx);
    free(qy);
}

/* Exact port of uibg.py shelf pack() + write_res() + atlas_pal4.convert() */
typedef struct { uint16_t idx, h; } ShelfOrder;
static int cmp_shelf_order(const void *a, const void *b) {
    const ShelfOrder *x = (const ShelfOrder *)a, *y = (const ShelfOrder *)b;
    if (x->h != y->h) return (x->h > y->h) ? -1 : 1;
    return (x->idx < y->idx) ? -1 : 1; /* stable */
}

static int write_uibg_res(const char *out_dir, const UiImg *imgs, uint32_t n) {
    const uint32_t max_page = 512u;
    int rc = ds_mkdir_p(out_dir);
    if (rc != SRDC_OK) return rc;

    ShelfOrder *ord = (ShelfOrder *)malloc(n * sizeof(ShelfOrder));
    uint8_t  *pl_pg = (uint8_t *)calloc(n, 1);
    uint16_t *pl_x  = (uint16_t *)calloc(n, sizeof(uint16_t));
    uint16_t *pl_y  = (uint16_t *)calloc(n, sizeof(uint16_t));
    if (!ord || !pl_pg || !pl_x || !pl_y) {
        free(ord); free(pl_pg); free(pl_x); free(pl_y);
        return SRDC_ERR_NOMEM;
    }

    uint32_t maxw = 1;
    for (uint32_t i = 0; i < n; i++) {
        ord[i].idx = (uint16_t)i;
        ord[i].h = imgs[i].h;
        if (imgs[i].w > maxw) maxw = imgs[i].w;
    }
    qsort(ord, n, sizeof(ShelfOrder), cmp_shelf_order);

    uint32_t pw = 8;
    while (pw < maxw) pw <<= 1;
    if (pw < 256u) pw = 256u;

    typedef struct { uint32_t w, h, x, y, rowh, used_w, used_h; } ShelfPage;
    ShelfPage pages[4];
    uint32_t npages = 1;
    pages[0] = (ShelfPage){pw, max_page, 0, 0, 0, 0, 0};

    for (uint32_t oi = 0; oi < n; oi++) {
        uint32_t i = ord[oi].idx;
        uint32_t w = imgs[i].w ? imgs[i].w : 1u;
        uint32_t h = imgs[i].h ? imgs[i].h : 1u;
        ShelfPage *pg = &pages[npages - 1u];
        if (pg->x + w > pg->w) {
            pg->x = 0;
            pg->y += pg->rowh + 1u;
            pg->rowh = 0;
        }
        if (pg->y + h > pg->h) {
            if (npages >= 4u) { rc = SRDC_ERR_FORMAT; goto done; }
            pages[npages] = (ShelfPage){pw, max_page, 0, 0, 0, 0, 0};
            pg = &pages[npages++];
        }
        pl_pg[i] = (uint8_t)(npages - 1u);
        pl_x[i] = (uint16_t)pg->x;
        pl_y[i] = (uint16_t)pg->y;
        if (pg->x + w > pg->used_w) pg->used_w = pg->x + w;
        pg->x += w + 1u;
        if (h > pg->rowh) pg->rowh = h;
        if (pg->y + h > pg->used_h) pg->used_h = pg->y + h;
    }

    for (uint32_t k = 0; k < npages; k++) {
        uint32_t vw = 8, vh = 8;
        while (vw < pages[k].used_w) vw <<= 1;
        while (vh < pages[k].used_h) vh <<= 1;
        pages[k].w = vw;
        pages[k].h = vh;
    }

    /* frames.bin (DSPR v1) */
    {
        DsBuf fb = {0};
        ds_buf_append(&fb, "DSPR", 4);
        ds_buf_u16(&fb, 1);
        ds_buf_u16(&fb, (uint16_t)npages);
        ds_buf_u16(&fb, (uint16_t)n);
        ds_buf_u16(&fb, (uint16_t)n);
        ds_buf_u16(&fb, (uint16_t)n);
        ds_buf_u16(&fb, 0);
        for (uint32_t k = 0; k < npages; k++) {
            ds_buf_u16(&fb, (uint16_t)pages[k].w);
            ds_buf_u16(&fb, (uint16_t)pages[k].h);
        }
        for (uint32_t i = 0; i < n; i++) {
            ds_buf_u8(&fb, pl_pg[i]);
            ds_buf_u8(&fb, 0);
            ds_buf_u16(&fb, pl_x[i]);
            ds_buf_u16(&fb, pl_y[i]);
            ds_buf_u16(&fb, imgs[i].w);
            ds_buf_u16(&fb, imgs[i].h);
            ds_buf_u16(&fb, (uint16_t)imgs[i].ox);
            ds_buf_u16(&fb, (uint16_t)imgs[i].oy);
            ds_buf_u16(&fb, 0);
        }
        for (uint32_t i = 0; i < n; i++) {
            ds_buf_u16(&fb, (uint16_t)i);
            ds_buf_u16(&fb, 1);
            ds_buf_u16(&fb, 0);
            ds_buf_u16(&fb, 0xFFFFu);
            ds_buf_u8(&fb, 0);
            ds_buf_u8(&fb, 0);
            ds_buf_u16(&fb, 0);
        }
        for (uint32_t i = 0; i < n; i++) {
            ds_buf_u16(&fb, (uint16_t)i);
            ds_buf_u16(&fb, 1);
        }
        char fpath[1024];
        ds_path_join(fpath, sizeof(fpath), out_dir, "frames.bin");
        rc = ds_write_file(fpath, fb.data, fb.len);
        ds_buf_free(&fb);
        if (rc != SRDC_OK) goto done;
    }

    for (uint32_t k = 0; k < npages; k++) {
        uint32_t W = pages[k].w, H = pages[k].h;
        uint8_t *buf = (uint8_t *)calloc((size_t)W * (size_t)H * 2u, 1);
        if (!buf) { rc = SRDC_ERR_NOMEM; goto done; }
        for (uint32_t i = 0; i < n; i++) {
            if (pl_pg[i] != k) continue;
            for (uint32_t yy = 0; yy < imgs[i].h; yy++) {
                for (uint32_t xx = 0; xx < imgs[i].w; xx++) {
                    ds_wr16(buf + ((size_t)(pl_y[i] + yy) * W + (pl_x[i] + xx)) * 2u,
                            imgs[i].px[yy * imgs[i].w + xx]);
                }
            }
        }
        char fname[32], fpath[1024];
        snprintf(fname, sizeof(fname), "atlas%u.argb1555", k);
        ds_path_join(fpath, sizeof(fpath), out_dir, fname);
        rc = ds_write_file(fpath, buf, (size_t)W * (size_t)H * 2u);
        free(buf);
        if (rc != SRDC_OK) goto done;
    }

done:
    free(ord); free(pl_pg); free(pl_x); free(pl_y);
    return rc;
}

static const char *rom_cstr(const uint8_t *arm9, uint32_t a9len, uint32_t addr) {
    const uint8_t *p = ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, addr, 1);
    return (const char *)p;
}

int srdc_convert_ui(const SrdcNdsRom *rom, const char *out_dir) {
    if (!rom || !out_dir) return SRDC_ERR_ARG;

    uint8_t *arm9 = NULL, *ov0 = NULL;
    uint32_t a9len = 0, ov0len = 0;
    int rc = srdc_nds_read_arm9(rom, &arm9, &a9len);
    if (rc != SRDC_OK) return rc;
    rc = srdc_nds_read_overlay(rom, 0, &ov0, &ov0len);
    if (rc != SRDC_OK) { free(arm9); return rc; }

    char ui_dir[1024], res_dir[1024], dpath[1024];
    ds_path_join(ui_dir, sizeof(ui_dir), out_dir, "ui");
    ds_path_join(res_dir, sizeof(res_dir), ui_dir, "res");
    rc = ds_mkdir_p(res_dir);
    if (rc != SRDC_OK) goto cleanup;

    /* 1. uidata.bin */
    rc = build_uidata(arm9, a9len, ov0, ov0len, ui_dir);
    if (rc != SRDC_OK) goto cleanup;

    /* 2. title_bgs & results_bgs from narc/act_com_lz7.narc */
    DsNarc act_com;
    rc = ds_narc_open_rom(rom, "narc/act_com_lz7.narc", 1, &act_com);
    if (rc != SRDC_OK) goto cleanup;

    for (int boss = 0; boss <= 1; boss++) {
        int zidx = ds_narc_find(&act_com, boss ? "stdm_bs_zigzag.bbg" : "stdm_zigzag.bbg");
        if (zidx < 0) { rc = SRDC_ERR_NOT_FOUND; ds_narc_free(&act_com); goto cleanup; }
        DsBbgEx zb;
        rc = ds_bbg_load_ex(act_com.buf + act_com.entries[zidx].offset, act_com.entries[zidx].size,
                            boss ? 0 : 416, 1, &zb);
        if (rc != SRDC_OK) { ds_narc_free(&act_com); goto cleanup; }
        int vp = find_vperiod(&zb, 64);
        int fill_p = boss ? 0 : find_hperiod(&zb, 64, 64);
        if (vp <= 0 || (!boss && fill_p != 1)) {
            ds_bbg_ex_free(&zb); ds_narc_free(&act_com); rc = SRDC_ERR_FORMAT; goto cleanup;
        }
        for (int zone = 0; zone < 9; zone++) {
            uint32_t idx = (uint32_t)((boss ? 0x10 : 6) + zone);
            if (idx >= act_com.count) { ds_bbg_ex_free(&zb); ds_narc_free(&act_com); rc = SRDC_ERR_FORMAT; goto cleanup; }
            DsBbgEx bg;
            rc = ds_bbg_load_ex(act_com.buf + act_com.entries[idx].offset, act_com.entries[idx].size,
                                boss ? 14 : 430, 1, &bg);
            if (rc != SRDC_OK) { ds_bbg_ex_free(&zb); ds_narc_free(&act_com); goto cleanup; }

            UiImg imgs[3];
            memset(imgs, 0, sizeof(imgs));
            uint32_t nimg = 0;
            for (int chara = 0; chara < 2; chara++) {
                uint16_t p16[16];
                memset(p16, 0, sizeof(p16));
                for (uint32_t i = 0; i < 16u; i++) {
                    if ((uint32_t)(16 * chara) + i < bg.npal) p16[i] = bg.pal[16 * chara + i];
                }
                uint16_t ps[256], zps[256];
                slot_pal256(ps, bg.pal, bg.npal, bg.pofs, p16, 1);
                if (chara == 0) {
                    int rx1 = 256, ry1 = 192;
                    if (boss) {
                        int bx0, by0, bx1, by1;
                        px_bbox(&bg, 0, 0, bg.w, bg.h, &bx0, &by0, &bx1, &by1);
                        ry1 = by1;
                    }
                    rc = expand_rect(&bg, ps, 0, 0, rx1, ry1, &imgs[nimg++]);
                    if (rc != SRDC_OK) break;
                }
                slot_pal256(zps, NULL, 0, 0, p16, 1);
                int zw = boss ? 64 : (64 + fill_p * ((8 / fill_p > 1) ? (8 / fill_p) : 1));
                rc = expand_rect(&zb, zps, 0, 0, zw, vp, &imgs[nimg++]);
                if (rc != SRDC_OK) break;
            }
            ds_bbg_ex_free(&bg);
            if (rc == SRDC_OK) {
                char sub[32];
                snprintf(sub, sizeof(sub), "tcbg_%u", idx);
                ds_path_join(dpath, sizeof(dpath), res_dir, sub);
                rc = write_uibg_res(dpath, imgs, nimg);
            }
            for (uint32_t k = 0; k < nimg; k++) ui_img_free(&imgs[k]);
            if (rc != SRDC_OK) { ds_bbg_ex_free(&zb); ds_narc_free(&act_com); goto cleanup; }
        }
        ds_bbg_ex_free(&zb);
    }

    /* results_bgs: cldm_0, cldm_1 */
    {
        int fi = ds_narc_find(&act_com, "cldm_far.bbg");
        int bi = ds_narc_find(&act_com, "cldm_bg.bbg");
        if (fi < 0 || bi < 0) { ds_narc_free(&act_com); rc = SRDC_ERR_NOT_FOUND; goto cleanup; }
        DsBbgEx fb, bb;
        rc = ds_bbg_load_ex(act_com.buf + act_com.entries[fi].offset, act_com.entries[fi].size, 0, 1, &fb);
        if (rc != SRDC_OK) { ds_narc_free(&act_com); goto cleanup; }
        rc = ds_bbg_load_ex(act_com.buf + act_com.entries[bi].offset, act_com.entries[bi].size, 416, 1, &bb);
        if (rc != SRDC_OK) { ds_bbg_ex_free(&fb); ds_narc_free(&act_com); goto cleanup; }

        int vp = find_vperiod(&bb, 64);
        int hp = find_hperiod(&bb, 0, 64);
        int nsz = 8;
        if (hp > nsz) nsz = hp;
        if (vp > nsz) nsz = vp;

        for (int chara = 0; chara < 2; chara++) {
            uint16_t fp16[16], bp16[16], fps[256], bps[256];
            memset(fp16, 0, sizeof(fp16));
            memset(bp16, 0, sizeof(bp16));
            for (int i = 0; i < 16; i++) {
                if ((uint32_t)(16 * chara + i) < fb.npal) fp16[i] = fb.pal[16 * chara + i];
                if ((uint32_t)(16 * chara + i) < bb.npal) bp16[i] = bb.pal[16 * chara + i];
            }
            slot_pal256(fps, fb.pal, fb.npal, fb.pofs, fp16, 1);
            slot_pal256(bps, bb.pal, bb.npal, bb.pofs, bp16, 1);
            UiImg imgs[2];
            memset(imgs, 0, sizeof(imgs));
            rc = expand_rect(&fb, fps, 0, 0, 256, 192, &imgs[0]);
            if (rc == SRDC_OK) rc = expand_rect(&bb, bps, 0, 0, nsz, nsz, &imgs[1]);
            if (rc == SRDC_OK) {
                char sub[32];
                snprintf(sub, sizeof(sub), "cldm_%d", chara);
                ds_path_join(dpath, sizeof(dpath), res_dir, sub);
                rc = write_uibg_res(dpath, imgs, 2);
            }
            ui_img_free(&imgs[0]); ui_img_free(&imgs[1]);
            if (rc != SRDC_OK) break;
        }
        ds_bbg_ex_free(&fb);
        ds_bbg_ex_free(&bb);
    }
    ds_narc_free(&act_com);
    if (rc != SRDC_OK) goto cleanup;

    /* 3. Boss navigator (navi_<c>_<lang>, navifaces_<c>.bin, navidata.bin) */
    {
        static const int kBossSeqs[7] = {0, 1, 9, 10, 11, 12, 13};
        static const int kBossMsgs[5] = {15, 16, 17, 18, 19};
        const int panel[4] = {16, 80, 120, 133};
        const int frect[4] = {12, 0, 116, 80};
        const int fpos[2]  = {128, 48};

        DsBuf seq_buf[2] = {{0}, {0}}, geo_buf[2] = {{0}}, voice_buf = {0};
        DsSection nsecs[16];
        uint32_t nnsec = 0;

        for (int idx = 0; idx < 2; idx++) {
            char ch = (idx == 0) ? 't' : 'c';
            char rpath[128];
            uint8_t *braw = NULL, *lraw = NULL;
            uint32_t blen = 0, llen = 0;
            snprintf(rpath, sizeof(rpath), "bg2/navi/%c_b_b.bbg", ch);
            rc = srdc_nds_read_file(rom, rpath, &braw, &blen);
            if (rc != SRDC_OK) goto navi_done;
            rc = srdc_nds_read_file(rom, "bg2/navi/b_bal.bbg", &lraw, &llen);
            if (rc != SRDC_OK) { free(braw); goto navi_done; }

            DsBbgEx bb, lb;
            rc = ds_bbg_load_ex(braw, blen, 176, 1, &bb);
            free(braw);
            if (rc != SRDC_OK) { free(lraw); goto navi_done; }
            rc = ds_bbg_load_ex(lraw, llen, 376, 1, &lb);
            free(lraw);
            if (rc != SRDC_OK) { ds_bbg_ex_free(&bb); goto navi_done; }

            uint16_t sub[256];
            slot_pal256(sub, bb.pal, bb.npal, bb.pofs, NULL, 0);
            int bal[4];
            px_bbox(&lb, 0, 0, 256, 64, &bal[0], &bal[1], &bal[2], &bal[3]);

            /* Face sequences from arm9 */
            uint32_t tbl     = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x0207B8D4u + 4u * idx, 4));
            uint32_t n_faces = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x02075674u + 4u * idx, 4));
            uint32_t ntbl    = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x0207B8CCu + 4u * idx, 4));
            (void)n_faces;

            uint8_t used[64];
            uint32_t nused = 0;
            typedef struct { uint16_t cnt, fl; uint8_t d[64], f[64]; } SeqRec;
            SeqRec seqs[14];
            memset(seqs, 0, sizeof(seqs));

            for (int a = 0; a < 14; a++) {
                uint32_t p = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, tbl + 4u * a, 4));
                const uint8_t *sh = ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, p, 8);
                seqs[a].cnt = ds_rd16(sh);
                seqs[a].fl  = ds_rd16(sh + 2);
                uint32_t fp = ds_rd32(sh + 4);
                const uint8_t *fr = ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, fp, 2u * seqs[a].cnt);
                int is_boss = 0;
                for (int bi = 0; bi < 7; bi++) if (kBossSeqs[bi] == a) is_boss = 1;
                for (uint32_t k = 0; k < seqs[a].cnt && k < 64u; k++) {
                    seqs[a].d[k] = fr[2u * k];
                    seqs[a].f[k] = fr[2u * k + 1u];
                    if (is_boss) {
                        int dup = 0;
                        for (uint32_t u = 0; u < nused; u++) if (used[u] == seqs[a].f[k]) { dup = 1; break; }
                        if (!dup && nused < 64u) used[nused++] = seqs[a].f[k];
                    }
                }
            }

            /* navifaces_<c>.bin ("NVFC") */
            {
                DsBuf nf = {0};
                int fw = frect[2] - frect[0], fh = frect[3] - frect[1];
                ds_buf_append(&nf, "NVFC", 4);
                ds_buf_u16(&nf, (uint16_t)nused);
                ds_buf_u16(&nf, (uint16_t)fw);
                ds_buf_u16(&nf, (uint16_t)fh);
                ds_buf_u16(&nf, 0);
                for (uint32_t u = 0; u < nused; u++) {
                    uint32_t fi = used[u];
                    uint32_t na = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, ntbl + 4u * fi, 4));
                    const char *fn = rom_cstr(arm9, a9len, na);
                    snprintf(rpath, sizeof(rpath), "bg2/navi/act_%c/%s.bbg", ch, fn);
                    uint8_t *fraw = NULL; uint32_t flen = 0;
                    rc = srdc_nds_read_file(rom, rpath, &fraw, &flen);
                    if (rc != SRDC_OK) { ds_buf_free(&nf); ds_bbg_ex_free(&bb); ds_bbg_ex_free(&lb); goto navi_done; }
                    DsBbgEx fb;
                    rc = ds_bbg_load_ex(fraw, flen, 0, 1, &fb);
                    free(fraw);
                    if (rc != SRDC_OK) { ds_buf_free(&nf); ds_bbg_ex_free(&bb); ds_bbg_ex_free(&lb); goto navi_done; }
                    uint16_t fps[256];
                    slot_pal256(fps, fb.pal, fb.npal, fb.pofs, NULL, 0);
                    for (int k = 0; k < 256; k++) ds_buf_u16(&nf, fps[k]);
                    for (int y = frect[1]; y < frect[3]; y++)
                        for (int x = frect[0]; x < frect[2]; x++)
                            ds_buf_u8(&nf, fb.px[y * fb.w + x]);
                    ds_bbg_ex_free(&fb);
                }
                char nfname[32], nfpath[1024];
                snprintf(nfname, sizeof(nfname), "navifaces_%c.bin", ch);
                ds_path_join(nfpath, sizeof(nfpath), res_dir, nfname);
                rc = ds_write_file(nfpath, nf.data, nf.len);
                ds_buf_free(&nf);
                if (rc != SRDC_OK) { ds_bbg_ex_free(&bb); ds_bbg_ex_free(&lb); goto navi_done; }
            }

            /* navi_<c>_<lang> atlases */
            for (int li = 0; li < 6; li++) {
                UiImg imgs[8];
                memset(imgs, 0, sizeof(imgs));
                rc = expand_rect(&bb, sub, panel[0], panel[1], panel[2], panel[3], &imgs[0]);
                if (rc == SRDC_OK) cut_border(&imgs[0]);
                if (rc == SRDC_OK) rc = expand_rect(&lb, sub, bal[0], bal[1], bal[2], bal[3], &imgs[1]);
                for (int mi = 0; mi < 5 && rc == SRDC_OK; mi++) {
                    snprintf(rpath, sizeof(rpath), "bg2/navi/msg_%c/%s%02d.bbg", ch, kLangs[li], kBossMsgs[mi]);
                    uint8_t *mraw = NULL; uint32_t mlen = 0;
                    rc = srdc_nds_read_file(rom, rpath, &mraw, &mlen);
                    if (rc == SRDC_OK) {
                        DsBbgEx mb;
                        rc = ds_bbg_load_ex(mraw, mlen, 400, 1, &mb);
                        free(mraw);
                        if (rc == SRDC_OK) {
                            uint16_t mps[256];
                            slot_pal256(mps, mb.pal, mb.npal, mb.pofs, NULL, 0);
                            rc = expand_rect(&mb, mps, 0, 0, mb.w, mb.h, &imgs[2 + mi]);
                            ds_bbg_ex_free(&mb);
                        }
                    }
                }
                if (rc == SRDC_OK) {
                    rc = expand_rect(&bb, sub,
                                     fpos[0] + frect[0], fpos[1] + frect[1],
                                     fpos[0] + frect[2], fpos[1] + frect[3], &imgs[7]);
                }
                if (rc == SRDC_OK) {
                    char subn[32];
                    snprintf(subn, sizeof(subn), "navi_%c_%s", ch, kLangs[li]);
                    ds_path_join(dpath, sizeof(dpath), res_dir, subn);
                    rc = write_uibg_res(dpath, imgs, 8);
                }
                for (int k = 0; k < 8; k++) ui_img_free(&imgs[k]);
                if (rc != SRDC_OK) { ds_bbg_ex_free(&bb); ds_bbg_ex_free(&lb); goto navi_done; }
            }

            ds_bbg_ex_free(&bb);
            ds_bbg_ex_free(&lb);

            /* seq_<c> and geo_<c> */
            for (int a = 0; a < 14; a++) {
                int is_boss = 0;
                for (int bi = 0; bi < 7; bi++) if (kBossSeqs[bi] == a) is_boss = 1;
                uint16_t cnt = is_boss ? seqs[a].cnt : 0u;
                ds_buf_u16(&seq_buf[idx], cnt);
                ds_buf_u16(&seq_buf[idx], seqs[a].fl);
                for (int k = 0; k < 40; k++) {
                    if (is_boss && k < cnt) {
                        uint8_t mapped = 0;
                        for (uint32_t u = 0; u < nused; u++) if (used[u] == seqs[a].f[k]) { mapped = (uint8_t)u; break; }
                        ds_buf_u8(&seq_buf[idx], seqs[a].d[k]);
                        ds_buf_u8(&seq_buf[idx], mapped);
                    } else {
                        ds_buf_u8(&seq_buf[idx], 0);
                        ds_buf_u8(&seq_buf[idx], 0);
                    }
                }
            }
            int16_t geo[16] = {
                (int16_t)panel[0], (int16_t)panel[1], (int16_t)panel[2], (int16_t)panel[3],
                (int16_t)bal[0],   (int16_t)bal[1],   (int16_t)bal[2],   (int16_t)bal[3],
                (int16_t)frect[0], (int16_t)frect[1], (int16_t)frect[2], (int16_t)frect[3],
                (int16_t)fpos[0],  (int16_t)fpos[1],  16, 16
            };
            for (int k = 0; k < 16; k++) ds_buf_u16(&geo_buf[idx], (uint16_t)geo[k]);

            snprintf(nsecs[nnsec].name, 12, "seq_%c", ch);
            nsecs[nnsec].data = seq_buf[idx].data; nsecs[nnsec].size = seq_buf[idx].len; nnsec++;
            snprintf(nsecs[nnsec].name, 12, "geo_%c", ch);
            nsecs[nnsec].data = geo_buf[idx].data; nsecs[nnsec].size = geo_buf[idx].len; nnsec++;
        }

        /* navi_voice */
        {
            static const uint32_t kVAddrs[6] = {
                0x0207567Cu, 0x02075680u, 0x02075684u, 0x02075688u, 0x0207568Cu, 0x02075690u
            };
            for (int idx = 0; idx < 2; idx++) {
                ds_buf_append(&voice_buf, ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x0207566Cu + 4u * idx, 4), 4);
                for (int k = 0; k < 6; k++)
                    ds_buf_append(&voice_buf, ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, kVAddrs[k] + 24u * idx, 4), 4);
            }
            snprintf(nsecs[nnsec].name, 12, "navi_voice");
            nsecs[nnsec].data = voice_buf.data; nsecs[nnsec].size = voice_buf.len; nnsec++;
        }
        add_raw_sec(nsecs, &nnsec, "navib_icon", arm9, a9len, ov0, ov0len, 0x02073264u, 16);
        add_raw_sec(nsecs, &nnsec, "navib_pos",  arm9, a9len, ov0, ov0len, 0x02073274u, 32);
        add_raw_sec(nsecs, &nnsec, "er_shake",   arm9, a9len, ov0, ov0len, 0x02077944u, 8);
        add_raw_sec(nsecs, &nnsec, "bhelp_pal",  arm9, a9len, ov0, ov0len, 0x02364D8Cu, 4);

        ds_path_join(dpath, sizeof(dpath), ui_dir, "navidata.bin");
        rc = ds_write_section_table("RUID", nsecs, nnsec, dpath);

navi_done:
        ds_buf_free(&seq_buf[0]); ds_buf_free(&seq_buf[1]);
        ds_buf_free(&geo_buf[0]); ds_buf_free(&geo_buf[1]);
        ds_buf_free(&voice_buf);
    }

cleanup:
    free(arm9);
    free(ov0);
    return rc;
}
