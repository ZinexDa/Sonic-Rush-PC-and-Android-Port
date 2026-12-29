/* Simple binary table converters: player (extract_physics), zonefx (zonefxdata), demo (demodata). */
#include "ds_prim.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ----------------------------------------------------------------------------
 * Player tables (extract_physics.py + assemble_disc.py animmap.bin)
 * Writes:
 *   <out_dir>/player/physics.bin  (96 B: 2 chars x 0x30 from ov000 @ 0x02368B7C)
 *   <out_dir>/player/trig.bin     (16642 B: 8192 s16 sincos + 129 s16 atan from arm9)
 *   <out_dir>/player/animtab.bin  (416 B: 4 x 0x68 from ov000 @ 0x02368BDC)
 *   <out_dir>/player/animmap.bin  (104 B: 0x68 from ov000 @ 0x02368BDC)
 *   <out_dir>/player/lights.bin   (162 B: 9 x 3 x 3 u16 from arm9 @ 0x02074960)
 * ---------------------------------------------------------------------------- */
int srdc_convert_player(const SrdcNdsRom *rom, const char *out_dir) {
    uint8_t *arm9 = NULL, *ov0 = NULL;
    uint32_t arm9_sz = 0, ov0_sz = 0;
    const uint8_t *phys, *animtab, *lights, *sin_tab, *atan_tab;
    uint8_t *trig = NULL;
    char dir[1024], path[1024];
    int err = SRDC_OK;

    if (!rom || !out_dir) return SRDC_ERR_ARG;
    err = srdc_nds_read_arm9(rom, &arm9, &arm9_sz);
    if (err != SRDC_OK) goto cleanup;
    err = srdc_nds_read_overlay(rom, 0, &ov0, &ov0_sz);
    if (err != SRDC_OK) goto cleanup;

    phys     = ds_vmem_ptr(ov0,  ov0_sz,  SRDC_OV_BASE,   0x02368B7Cu, 0x60u);
    animtab  = ds_vmem_ptr(ov0,  ov0_sz,  SRDC_OV_BASE,   0x02368BDCu, 4u * 0x68u);
    sin_tab  = ds_vmem_ptr(arm9, arm9_sz, SRDC_ARM9_BASE, 0x0206E470u, 8192u * 2u);
    atan_tab = ds_vmem_ptr(arm9, arm9_sz, SRDC_ARM9_BASE, 0x02072470u, 129u * 2u);
    lights   = ds_vmem_ptr(arm9, arm9_sz, SRDC_ARM9_BASE, 0x02074960u, 9u * 3u * 3u * 2u);
    if (!phys || !animtab || !sin_tab || !atan_tab || !lights) {
        err = SRDC_ERR_FORMAT;
        goto cleanup;
    }

    /* Sanity checks matching extract_physics.py */
    {
        int16_t top0 = ds_rds16(phys + 2), jump0 = ds_rds16(phys + 38);
        uint16_t l0 = ds_rd16(lights), l1 = ds_rd16(lights + 2), l2 = ds_rd16(lights + 4);
        if (top0 < 0x400 || top0 > 0x1000 || jump0 < 0x200 || jump0 > 0x800 ||
            animtab[0x68 + 0x31] != 1 || l0 != 0x7FFF || l1 != 0x4631 || l2 != 0x2108) {
            err = SRDC_ERR_FORMAT;
            goto cleanup;
        }
    }

    ds_path_join(dir, sizeof(dir), out_dir, "player");
    if ((err = ds_mkdir_p(dir)) != SRDC_OK) goto cleanup;

    trig = (uint8_t *)malloc(8192u * 2u + 129u * 2u);
    if (!trig) { err = SRDC_ERR_NOMEM; goto cleanup; }
    memcpy(trig, sin_tab, 8192u * 2u);
    memcpy(trig + 8192u * 2u, atan_tab, 129u * 2u);

    ds_path_join(path, sizeof(path), dir, "physics.bin");
    if ((err = ds_write_file(path, phys, 0x60u)) != SRDC_OK) goto cleanup;
    ds_path_join(path, sizeof(path), dir, "trig.bin");
    if ((err = ds_write_file(path, trig, 8192u * 2u + 129u * 2u)) != SRDC_OK) goto cleanup;
    ds_path_join(path, sizeof(path), dir, "animtab.bin");
    if ((err = ds_write_file(path, animtab, 4u * 0x68u)) != SRDC_OK) goto cleanup;
    ds_path_join(path, sizeof(path), dir, "animmap.bin");
    if ((err = ds_write_file(path, animtab, 0x68u)) != SRDC_OK) goto cleanup;
    ds_path_join(path, sizeof(path), dir, "lights.bin");
    if ((err = ds_write_file(path, lights, 9u * 3u * 3u * 2u)) != SRDC_OK) goto cleanup;

cleanup:
    free(trig);
    srdc_free(arm9);
    srdc_free(ov0);
    return err;
}

/* ----------------------------------------------------------------------------
 * Zone effects (zonefxdata.py -> zonefx/zonefx.bin "RZFX" v1, 0x174 bytes)
 * ---------------------------------------------------------------------------- */
int srdc_convert_zonefx(const SrdcNdsRom *rom, const char *out_dir) {
    uint8_t *arm9 = NULL, *ov0 = NULL;
    uint32_t arm9_sz = 0, ov0_sz = 0;
    DsBuf b = {0};
    char dir[1024], path[1024];
    int err = SRDC_OK;

    if (!rom || !out_dir) return SRDC_ERR_ARG;
    if ((err = srdc_nds_read_arm9(rom, &arm9, &arm9_sz)) != SRDC_OK) goto cleanup;
    if ((err = srdc_nds_read_overlay(rom, 0, &ov0, &ov0_sz)) != SRDC_OK) goto cleanup;

    {
        const uint8_t *p1  = ds_vmem_ptr(arm9, arm9_sz, SRDC_ARM9_BASE, 0x0207323Cu, 4);
        const uint8_t *p2  = ds_vmem_ptr(arm9, arm9_sz, SRDC_ARM9_BASE, 0x02073240u, 12);
        const uint8_t *p3  = ds_vmem_ptr(arm9, arm9_sz, SRDC_ARM9_BASE, 0x0207324Cu, 22);
        const uint8_t *p4  = ds_vmem_ptr(ov0,  ov0_sz,  SRDC_OV_BASE,   0x02364DF0u, 24 * 8);
        const uint8_t *p5  = ds_vmem_ptr(ov0,  ov0_sz,  SRDC_OV_BASE,   0x02364DD0u, 16);
        const uint8_t *p6  = ds_vmem_ptr(ov0,  ov0_sz,  SRDC_OV_BASE,   0x02364DE0u, 16);
        const uint8_t *p7  = ds_vmem_ptr(ov0,  ov0_sz,  SRDC_OV_BASE,   0x02364DB4u, 8);
        const uint8_t *p8  = ds_vmem_ptr(ov0,  ov0_sz,  SRDC_OV_BASE,   0x02364DC4u, 16);
        const uint8_t *p9  = ds_vmem_ptr(ov0,  ov0_sz,  SRDC_OV_BASE,   0x02364DB0u, 4);
        const uint8_t *p10 = ds_vmem_ptr(ov0,  ov0_sz,  SRDC_OV_BASE,   0x0236881Cu, 60);
        const uint8_t *p11 = ds_vmem_ptr(arm9, arm9_sz, SRDC_ARM9_BASE, 0x02074990u, 6);
        const uint8_t *p12 = ds_vmem_ptr(ov0,  ov0_sz,  SRDC_OV_BASE,   0x02364DBCu, 6);
        if (!p1 || !p2 || !p3 || !p4 || !p5 || !p6 || !p7 || !p8 || !p9 || !p10 || !p11 || !p12) {
            err = SRDC_ERR_FORMAT;
            goto cleanup;
        }
        ds_buf_append(&b, "RZFX", 4);
        ds_buf_u16(&b, 1);
        ds_buf_u16(&b, 0x174);
        ds_buf_append(&b, p1, 4);
        ds_buf_append(&b, p2, 12);
        ds_buf_append(&b, p3, 22);
        ds_buf_zeros(&b, 2);
        ds_buf_append(&b, p4, 24 * 8);
        ds_buf_append(&b, p5, 16);
        ds_buf_append(&b, p6, 16);
        ds_buf_append(&b, p7, 8);
        ds_buf_append(&b, p8, 16);
        ds_buf_append(&b, p9, 4);
        ds_buf_append(&b, p10, 60);
        ds_buf_append(&b, p11, 6);
        ds_buf_append(&b, p12, 6);
    }
    if (b.len != 0x174u) { err = SRDC_ERR_FORMAT; goto cleanup; }

    ds_path_join(dir, sizeof(dir), out_dir, "zonefx");
    if ((err = ds_mkdir_p(dir)) != SRDC_OK) goto cleanup;
    ds_path_join(path, sizeof(path), dir, "zonefx.bin");
    err = ds_write_file(path, b.data, b.len);

cleanup:
    ds_buf_free(&b);
    srdc_free(arm9);
    srdc_free(ov0);
    return err;
}

/* ----------------------------------------------------------------------------
 * Attract demos (demodata.py -> demo/demotab.bin "RDMO" v1 + demo/key/keyNN.bin)
 * ---------------------------------------------------------------------------- */
int srdc_convert_demo(const SrdcNdsRom *rom, const char *out_dir) {
    uint8_t *arm9 = NULL;
    uint32_t arm9_sz = 0, i;
    const uint8_t *tab;
    DsBuf b = {0};
    char dir[1024], kdir[1024], path[1024];
    int err = SRDC_OK;

    if (!rom || !out_dir) return SRDC_ERR_ARG;
    if ((err = srdc_nds_read_arm9(rom, &arm9, &arm9_sz)) != SRDC_OK) goto cleanup;

    tab = ds_vmem_ptr(arm9, arm9_sz, SRDC_ARM9_BASE, 0x02073BD0u, 4u * 0x22u);
    if (!tab) { err = SRDC_ERR_FORMAT; goto cleanup; }

    ds_path_join(dir, sizeof(dir), out_dir, "demo");
    ds_path_join(kdir, sizeof(kdir), dir, "key");
    if ((err = ds_mkdir_p(kdir)) != SRDC_OK) goto cleanup;

    ds_buf_append(&b, "RDMO", 4);
    ds_buf_u16(&b, 1);
    ds_buf_u16(&b, 4);

    for (i = 0; i < 4; i++) {
        const uint8_t *e = tab + i * 0x22u;
        char kpath[32];
        const char *base;
        uint8_t *kdata = NULL;
        uint32_t ksz = 0;
        memcpy(kpath, e + 10, 24);
        kpath[24] = '\0';
        err = srdc_nds_read_file(rom, kpath, &kdata, &ksz);
        if (err != SRDC_OK) goto cleanup;
        base = strrchr(kpath, '/');
        base = base ? base + 1 : kpath;
        ds_path_join(path, sizeof(path), kdir, base);
        err = ds_write_file(path, kdata, ksz);
        srdc_free(kdata);
        if (err != SRDC_OK) goto cleanup;
        ds_buf_append(&b, e, 0x22u);
    }

    ds_path_join(path, sizeof(path), dir, "demotab.bin");
    err = ds_write_file(path, b.data, b.len);

cleanup:
    ds_buf_free(&b);
    srdc_free(arm9);
    return err;
}
