/* Pure-C Sonic Rush boss & extra-boss data converter.
 * Exact port of dreamcast/game/boss/tools/{bossdata.py, bossexdata.py} (tables, 2D BGs, sprites, boss7bac). */
#include "ds_prim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t addr; uint32_t size; } AddrChunk;

static const AddrChunk kBossChunks[] = {
    {0x02362B58u, 0x02362DC4u - 0x02362B58u},
    {0x0207323Cu, 4u + 12u + 22u},
    {0x02362DC4u, 0x0236306Cu - 0x02362DC4u},
    {0x023650FCu, 0x02365414u - 0x023650FCu},
    {0x02367B38u, 0x02367B9Cu - 0x02367B38u},
    {0x020748BCu, 0x02074A04u - 0x020748BCu},
    {0x0236306Cu, 0x02363504u - 0x0236306Cu},
    {0x02365414u, 0x023655E8u - 0x02365414u},
    {0x02363504u, 0x023636E8u - 0x02363504u},
    {0x023655E8u, 0x023657E0u - 0x023655E8u},
    {0x023636E8u, 0x02363B18u - 0x023636E8u},
    {0x023657E0u, 0x023659C4u - 0x023657E0u},
    {0x02363B18u, 0x02363DA4u - 0x02363B18u},
    {0x02368B7Cu, 0x02368D7Cu - 0x02368B7Cu},
    {0x02363DA4u, 0x023643D4u - 0x02363DA4u},
    {0x02365C54u, 0x023661A4u - 0x02365C54u},
};

typedef struct { uint32_t addr; const char *arc; const char *member; } ArcChunk;
static const ArcChunk kBossArcChunks[] = {
    {0x7F000000u, "narc/zf3_act_lz7.narc", "bsf_st_r.df"},
    {0x7F010000u, "narc/zf3_act_lz7.narc", "bsf_st_r.di"},
};

typedef struct { const char *model; const char *node; } BossJoint;
static const BossJoint kBossJoints[] = {
    {"bs1_neck", "neck_ham"},
    {"bs1_hammer", "hammer"},
    {"bs1_base", "base_battery01"},
    {"bs1_base", "base_battery02"},
    {"bs2_body", "body0"},
    {"bs2_body", "body_neck"},
    {"bs2_body", "prop"},
    {"bs2_neck", "neck_head"},
    {"bs2_head", "head_01"},
    {"bs3_body", "body_ball"},
    {"bs5_base", "base_battery01"},
    {"bs5_base", "base_battery02"},
    {"bs4_rod", "rod_arm"},
    {"bs4_rod", "rod_body"},
    {"bs4_arm", "arm_gun"},
    {"bs4_body", "body_exit"},
    {"bs6_body", "body_pro_r"},
    {"bs6_body", "body_pro_l"},
    {"bs6_body", "pelvis"},
    {"bs6_body", "body_core"},
    {"bsf_body", "body_core"},
    {"bsf_body", "body_sh_l"},
    {"bsf_body", "body_sh_r"},
    {"bsf_body", "body_fist_l"},
    {"bsf_body", "body_fist_r"},
};

typedef struct { const char *arc; const char *member; } AnimLenSpec;
static const AnimLenSpec kAnimLengths[] = {
    {"narc/z23_act_lz7.narc", "bs2.nsbta"},
    {"narc/z33_act_lz7.narc", "bs3.nsbta"},
    {"narc/z53_act_lz7.narc", "eff_bomb_up.nsbma"},
    {"narc/z53_act_lz7.narc", "eff_bomb_up.nsbta"},
    {"narc/z53_act_lz7.narc", "eff_bomb_up.nsbtp"},
    {"narc/z43_act_lz7.narc", "bs4.nsbma"},
    {"narc/z43_act_lz7.narc", "bs4.nsbtp"},
    {"narc/z43_act_lz7.narc", "eff_ele_stay.nsbma"},
    {"narc/z43_act_lz7.narc", "eff_ele_flash.nsbma"},
    {"narc/z43_act_lz7.narc", "eff_wave_disap.nsbma"},
    {"narc/z63_act_lz7.narc", "eff_plate.nsbma"},
    {"narc/z63_act_lz7.narc", "eff_shoot.nsbma"},
    {"narc/z63_act_lz7.narc", "eff_shoot_bomb.nsbma"},
    {"narc/z63_act_lz7.narc", "eff_shoot_bomb.nsbtp"},
    {"narc/z73_act_lz7.narc", "eff_tornado01.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_tornado02.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_tornado03.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_tornado01.nsbtp"},
    {"narc/z73_act_lz7.narc", "eff_tornado02.nsbtp"},
    {"narc/z73_act_lz7.narc", "eff_tornado03.nsbtp"},
    {"narc/z73_act_lz7.narc", "eff_flame01.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_flame02.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_flame03.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_flame01.nsbtp"},
    {"narc/z73_act_lz7.narc", "eff_flame02.nsbtp"},
    {"narc/z73_act_lz7.narc", "eff_flame03.nsbtp"},
    {"narc/z73_act_lz7.narc", "eff_aura_son01.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_aura_son02.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_aura_son03.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_aura_blz01.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_aura_blz02.nsbma"},
    {"narc/z73_act_lz7.narc", "eff_aura_blz03.nsbma"},
    {"narc/zf3_act_lz7.narc", "bsf.nsbta"},
    {"narc/zf3_act_lz7.narc", "bsf.nsbma"},
    {"narc/zf3_act_lz7.narc", "eff_laser_fin_b.nsbma"},
    {"narc/zf3_act_lz7.narc", "eff_laser_fin_b.nsbtp"},
    {"narc/zf3_act_lz7.narc", "eff_beam_fin.nsbtp"},
};

static const char *const kEffects[] = {
    "eff_base_dest", "eff_beam_fin_b", "eff_blast", "eff_blast1", "eff_blast3", "eff_blast4", "eff_blast5",
    "eff_blastf", "eff_bomb_ball", "eff_boost", "eff_catch", "eff_clash", "eff_dmg_hand", "eff_hit",
    "eff_homing", "eff_impact_big", "eff_impact_pr", "eff_impact_sl", "eff_impact_small", "eff_impact_st",
    "eff_jump", "eff_land", "eff_laser_fin_b", "eff_launch", "eff_parts", "eff_pick", "eff_pop", "eff_produce",
    "eff_shoot_bomb", "eff_strike_big", "eff_strike_fin", "eff_strike_hit", "eff_suction", "eff_suction2",
    "eff_tackle", "eff_pebble",
    "eff_splash_s", "eff_splash_b", "eff_ripple_s", "eff_ripple_m", "eff_ripple_b"
};

static const AddrChunk kBossExChunks[] = {
    {0x0231670Cu, 0x02316FE4u - 0x0231670Cu},
    {0x0231D3E0u, 0x0231DF78u - 0x0231D3E0u},
    {0x020748BCu, 0x02074A04u - 0x020748BCu},
    {0x02074BA4u, 16u},
};

typedef struct { uint8_t model; const char *node; } ExJoint;
static const ExJoint kExJoints[] = {
    {0, "p_body"}, {0, "core"}, {0, "weapon_l"}, {0, "weapon_r"},
    {2, "p_body"}, {2, "l_hand0a"}, {2, "body_hand"}, {2, "core"},
    {3, "hand_catch"},
};

static void append_fixstr(DsBuf *b, const char *s, uint32_t n) {
    uint8_t tmp[128];
    if (n > sizeof(tmp)) n = sizeof(tmp);
    memset(tmp, 0, n);
    if (s) {
        size_t l = strlen(s);
        if (l > n) l = n;
        memcpy(tmp, s, l);
    }
    ds_buf_append(b, tmp, n);
}

static const char *mat_ext_for(const char *member) {
    const char *dot = strrchr(member, '.');
    if (!dot) return "";
    if (strcmp(dot, ".nsbma") == 0) return ".dcc";
    if (strcmp(dot, ".nsbtp") == 0) return ".dcp";
    if (strcmp(dot, ".nsbta") == 0) return ".dct";
    return "";
}

static int read_narc_member_decomp(const SrdcNdsRom *rom, const char *arc, const char *member,
                                   uint8_t **out, uint32_t *out_len) {
    DsNarc narc;
    int rc = ds_narc_open_rom(rom, arc, 1, &narc);
    if (rc != SRDC_OK) return rc;
    int idx = ds_narc_find(&narc, member);
    if (idx < 0) { ds_narc_free(&narc); return SRDC_ERR_NOT_FOUND; }
    rc = ds_maybe_decompress(narc.buf + narc.entries[idx].offset, narc.entries[idx].size, out, out_len);
    ds_narc_free(&narc);
    return rc;
}

/* boss7bac.bin ("B7BC" v1) */
static int write_boss7_bac(const SrdcNdsRom *rom, const char *boss_dir) {
    uint8_t *raw = NULL;
    uint32_t raw_len = 0;
    int rc = read_narc_member_decomp(rom, "narc/player_lz7.narc", "act/son.bac", &raw, &raw_len);
    if (rc != SRDC_OK) return rc;
    DsBac bac;
    rc = ds_bac_parse(raw, raw_len, &bac);
    if (rc != SRDC_OK) { free(raw); return rc; }

    uint32_t nfr = 0, nev = 0;
    for (uint32_t a = 0; a < bac.num_anims; a++) {
        nfr += bac.anims[a].num_frames;
        for (uint32_t f = 0; f < bac.anims[a].num_frames; f++)
            nev += bac.anims[a].frames[f].num_hitboxes;
    }

    DsBuf b = {0};
    ds_buf_append(&b, "B7BC", 4);
    ds_buf_u16(&b, 1);
    ds_buf_u16(&b, (uint16_t)bac.num_anims);
    ds_buf_u16(&b, (uint16_t)nfr);
    ds_buf_u16(&b, (uint16_t)nev);
    ds_buf_u32(&b, 0);

    uint32_t ff = 0;
    for (uint32_t a = 0; a < bac.num_anims; a++) {
        ds_buf_u16(&b, (uint16_t)ff);
        ds_buf_u16(&b, (uint16_t)bac.anims[a].num_frames);
        ds_buf_u16(&b, (uint16_t)(int16_t)bac.anims[a].loop_frame);
        ds_buf_u16(&b, 0);
        ff += bac.anims[a].num_frames;
    }
    uint32_t fe = 0;
    for (uint32_t a = 0; a < bac.num_anims; a++) {
        for (uint32_t f = 0; f < bac.anims[a].num_frames; f++) {
            uint32_t nh = bac.anims[a].frames[f].num_hitboxes;
            ds_buf_u16(&b, bac.anims[a].frames[f].duration);
            ds_buf_u16(&b, (uint16_t)fe);
            ds_buf_u16(&b, (uint16_t)nh);
            ds_buf_u16(&b, 0);
            fe += nh;
        }
    }
    for (uint32_t a = 0; a < bac.num_anims; a++) {
        for (uint32_t f = 0; f < bac.anims[a].num_frames; f++) {
            const DsBacFrame *fr = &bac.anims[a].frames[f];
            for (uint32_t h = 0; h < fr->num_hitboxes; h++) {
                const DsBacHitbox *hb = &fr->hitboxes[h];
                ds_buf_u16(&b, 7);
                ds_buf_u16(&b, 16);
                ds_buf_u16(&b, hb->slot);
                ds_buf_u16(&b, hb->flags);
                ds_buf_u16(&b, (uint16_t)hb->rect[0]);
                ds_buf_u16(&b, (uint16_t)hb->rect[1]);
                ds_buf_u16(&b, (uint16_t)hb->rect[2]);
                ds_buf_u16(&b, (uint16_t)hb->rect[3]);
            }
        }
    }

    char fpath[1024];
    ds_path_join(fpath, sizeof(fpath), boss_dir, "boss7bac.bin");
    rc = ds_write_file(fpath, b.data, b.len);
    ds_buf_free(&b);
    ds_bac_free(&bac);
    free(raw);
    return rc;
}

/* models/boss_cl.dct: concentrated_line_01.bbg -> DCTX VQ ARGB4444 256x256 */
static uint32_t vq_twiddle1(uint32_t v) {
    uint32_t r = 0;
    for (uint32_t k = 0; k < 8; k++) r |= ((v >> k) & 1u) << (2u * k);
    return r;
}

static int write_defeat_bg(const SrdcNdsRom *rom, const char *out_dir) {
    uint8_t *bbg = NULL;
    uint32_t bbg_len = 0;
    int rc = read_narc_member_decomp(rom, "narc/z13_act_lz7.narc", "concentrated_line_01.bbg", &bbg, &bbg_len);
    if (rc != SRDC_OK) return rc;

    /* Find min(e & 0x3FF) in screen to determine tile base */
    uint32_t oscr = ds_rd32(bbg + 12);
    uint8_t *scr = NULL;
    uint32_t scr_len = 0;
    rc = ds_decompress(bbg + oscr, bbg_len - oscr, &scr, &scr_len);
    if (rc != SRDC_OK) { free(bbg); return rc; }
    int base = 0x3FF;
    for (uint32_t i = 0; i + 2 <= scr_len; i += 2) {
        int t = ds_rd16(scr + i) & 0x3FF;
        if (t < base) base = t;
    }
    free(scr);

    DsBbgEx b;
    rc = ds_bbg_load_ex(bbg, bbg_len, base, 1, &b);
    free(bbg);
    if (rc != SRDC_OK) return rc;

    uint16_t *rows = (uint16_t *)calloc(256u * 256u, sizeof(uint16_t));
    if (!rows) { ds_bbg_ex_free(&b); return SRDC_ERR_NOMEM; }
    for (uint32_t y = 0; y < b.h && y < 256u; y++) {
        for (uint32_t x = 0; x < b.w && x < 256u; x++) {
            uint8_t idx = b.px[y * b.w + x];
            if (idx && idx < b.npal) {
                uint16_t c = b.pal[idx];
                uint16_t r = c & 31u, g = (c >> 5) & 31u, bl = (c >> 10) & 31u;
                rows[y * 256u + x] = (uint16_t)(0xF000u | ((r >> 1) << 8) | ((g >> 1) << 4) | (bl >> 1));
            }
        }
    }
    ds_bbg_ex_free(&b);

    uint16_t book[256][4];
    uint32_t nbook = 0;
    uint8_t index[128 * 128];
    memset(book, 0, sizeof(book));
    for (uint32_t y = 0; y < 128; y++) {
        for (uint32_t x = 0; x < 128; x++) {
            uint16_t blk[4] = {
                rows[(2u * y + 0u) * 256u + (2u * x + 0u)],
                rows[(2u * y + 1u) * 256u + (2u * x + 0u)],
                rows[(2u * y + 0u) * 256u + (2u * x + 1u)],
                rows[(2u * y + 1u) * 256u + (2u * x + 1u)]
            };
            uint32_t found = nbook;
            for (uint32_t k = 0; k < nbook; k++) {
                if (memcmp(book[k], blk, sizeof(blk)) == 0) { found = k; break; }
            }
            if (found == nbook) {
                if (nbook >= 256u) { free(rows); return SRDC_ERR_FORMAT; }
                memcpy(book[nbook], blk, sizeof(blk));
                nbook++;
            }
            index[vq_twiddle1(y) | (vq_twiddle1(x) << 1)] = (uint8_t)found;
        }
    }
    free(rows);

    DsBuf out = {0};
    ds_buf_append(&out, "DCTX", 4);
    ds_buf_u16(&out, 256);
    ds_buf_u16(&out, 256);
    ds_buf_u16(&out, 3);
    ds_buf_u16(&out, 0);
    for (uint32_t k = 0; k < 256; k++)
        for (int j = 0; j < 4; j++) ds_buf_u16(&out, book[k][j]);
    ds_buf_append(&out, index, sizeof(index));

    char mdir[1024], fpath[1024];
    ds_path_join(mdir, sizeof(mdir), out_dir, "models");
    rc = ds_mkdir_p(mdir);
    if (rc == SRDC_OK) {
        ds_path_join(fpath, sizeof(fpath), mdir, "boss_cl.dct");
        rc = ds_write_file(fpath, out.data, out.len);
    }
    ds_buf_free(&out);
    return rc;
}

static int build_bossdata(const SrdcNdsRom *rom, const uint8_t *arm9, uint32_t a9len,
                          const uint8_t *ov0, uint32_t ov0len, const DsModelMap *mmap,
                          const char *boss_dir) {
    const uint32_t nrom = (uint32_t)(sizeof(kBossChunks) / sizeof(kBossChunks[0]));
    const uint32_t narc_c = (uint32_t)(sizeof(kBossArcChunks) / sizeof(kBossArcChunks[0]));
    uint8_t *arc_buf[2] = {NULL, NULL};
    uint32_t arc_len[2] = {0, 0};
    int rc = SRDC_OK;

    for (uint32_t i = 0; i < narc_c; i++) {
        rc = read_narc_member_decomp(rom, kBossArcChunks[i].arc, kBossArcChunks[i].member,
                                     &arc_buf[i], &arc_len[i]);
        if (rc != SRDC_OK) goto cleanup;
    }

    uint32_t nall = nrom + narc_c;
    uint32_t hdr_size = 8u + 12u * nall;
    DsBuf data = {0}, out = {0};
    uint32_t t_addr[32], t_size[32], t_off[32];

    for (uint32_t i = 0; i < nall; i++) {
        uint32_t addr = (i < nrom) ? kBossChunks[i].addr : kBossArcChunks[i - nrom].addr;
        uint32_t sz   = (i < nrom) ? kBossChunks[i].size : arc_len[i - nrom];
        const uint8_t *src = (i < nrom)
            ? ds_rom_mem(arm9, a9len, ov0, ov0len, addr, sz)
            : arc_buf[i - nrom];
        if (!src) { ds_buf_free(&data); rc = SRDC_ERR_FORMAT; goto cleanup; }
        while (((hdr_size + data.len) & 3u) != (addr & 3u)) ds_buf_u8(&data, 0);
        t_addr[i] = addr;
        t_size[i] = sz;
        t_off[i]  = hdr_size + data.len;
        ds_buf_append(&data, src, sz);
    }

    ds_buf_append(&out, "BOSD", 4);
    ds_buf_u16(&out, 1);
    ds_buf_u16(&out, (uint16_t)nall);
    for (uint32_t i = 0; i < nall; i++) {
        ds_buf_u32(&out, t_addr[i]);
        ds_buf_u32(&out, t_size[i]);
        ds_buf_u32(&out, t_off[i]);
    }
    ds_buf_append(&out, data.data, data.len);
    ds_buf_free(&data);
    ds_buf_align(&out, 4);

    /* Joints */
    uint32_t nj = (uint32_t)(sizeof(kBossJoints) / sizeof(kBossJoints[0]));
    ds_buf_u32(&out, nj);
    for (uint32_t i = 0; i < nj; i++) {
        char mpath[128];
        snprintf(mpath, sizeof(mpath), "mod/%s.nsbmd", kBossJoints[i].model);
        uint8_t *raw = NULL; uint32_t rlen = 0;
        rc = srdc_nds_read_file(rom, mpath, &raw, &rlen);
        if (rc != SRDC_OK) { ds_buf_free(&out); goto cleanup; }
        DsG3dModelMeta *mm = NULL; uint32_t nm = 0;
        rc = ds_g3d_bmd_meta(raw, rlen, &mm, &nm);
        free(raw);
        if (rc != SRDC_OK || nm == 0) { ds_g3d_bmd_meta_free(mm, nm); ds_buf_free(&out); goto cleanup; }
        uint32_t jidx = 0xFFFFFFFFu;
        for (uint32_t k = 0; k < mm[0].num_nodes; k++) {
            if (strcmp(mm[0].nodes[k], kBossJoints[i].node) == 0) { jidx = k; break; }
        }
        ds_g3d_bmd_meta_free(mm, nm);
        append_fixstr(&out, kBossJoints[i].model, 16);
        append_fixstr(&out, kBossJoints[i].node, 16);
        ds_buf_u32(&out, jidx);
    }

    /* Effects table */
    {
        typedef struct { uint8_t stage; const char *name; const char *mfile; const char *afile; } EffEnt;
        EffEnt effs[512];
        uint32_t neff = 0;
        static const char *const kArcs[8] = {
            "narc/z13_act_lz7.narc", "narc/z23_act_lz7.narc", "narc/z33_act_lz7.narc",
            "narc/z43_act_lz7.narc", "narc/z53_act_lz7.narc", "narc/z63_act_lz7.narc",
            "narc/z73_act_lz7.narc", "narc/zf3_act_lz7.narc"
        };
        static const uint8_t kStages[8] = {2, 5, 8, 11, 14, 17, 20, 23};
        for (int ai = 0; ai < 8; ai++) {
            for (size_t ei = 0; ei < sizeof(kEffects) / sizeof(kEffects[0]); ei++) {
                char key[256];
                snprintf(key, sizeof(key), "%s:%s.nsbmd", kArcs[ai], kEffects[ei]);
                const DsModelMapEnt *me = ds_model_map_find(mmap, key);
                if (!me || me->noutputs == 0) continue;
                snprintf(key, sizeof(key), "%s:%s.nsbca", kArcs[ai], kEffects[ei]);
                const DsModelMapEnt *ae = ds_model_map_find(mmap, key);
                effs[neff].stage = kStages[ai];
                effs[neff].name  = kEffects[ei];
                effs[neff].mfile = me->outputs[0];
                effs[neff].afile = (ae && ae->noutputs > 0) ? ae->outputs[0] : "";
                neff++;
            }
        }
        ds_buf_u32(&out, neff);
        for (uint32_t i = 0; i < neff; i++) {
            ds_buf_u8(&out, effs[i].stage);
            ds_buf_zeros(&out, 3);
            append_fixstr(&out, effs[i].name, 24);
            append_fixstr(&out, effs[i].mfile, 96);
            append_fixstr(&out, effs[i].afile, 96);
        }
    }

    /* Section 4: ANIM_LENGTHS frame counts */
    uint32_t nal = (uint32_t)(sizeof(kAnimLengths) / sizeof(kAnimLengths[0]));
    ds_buf_u32(&out, nal);
    for (uint32_t i = 0; i < nal; i++) {
        uint8_t *raw = NULL; uint32_t rlen = 0;
        rc = read_narc_member_decomp(rom, kAnimLengths[i].arc, kAnimLengths[i].member, &raw, &rlen);
        if (rc != SRDC_OK) { ds_buf_free(&out); goto cleanup; }
        uint16_t *frames = NULL; uint32_t nf = 0;
        rc = ds_g3d_anim_frame_counts(raw, rlen, &frames, &nf);
        free(raw);
        if (rc != SRDC_OK) { ds_buf_free(&out); goto cleanup; }
        append_fixstr(&out, kAnimLengths[i].member, 24);
        ds_buf_u32(&out, nf);
        for (uint32_t k = 0; k < nf; k++) ds_buf_u16(&out, frames[k]);
        ds_buf_align(&out, 4);
        free(frames);
    }

    /* Section 5: ANIM_LENGTHS converted material animation packages */
    ds_buf_u32(&out, nal);
    for (uint32_t i = 0; i < nal; i++) {
        char key[256];
        snprintf(key, sizeof(key), "%s:%s", kAnimLengths[i].arc, kAnimLengths[i].member);
        const char *f = ds_model_map_first_ext(mmap, key, mat_ext_for(kAnimLengths[i].member));
        append_fixstr(&out, kAnimLengths[i].member, 24);
        append_fixstr(&out, f ? f : "", 96);
    }

    /* Section 6: effect material animations (.nsbma/.nsbtp/.nsbta) */
    {
        typedef struct { uint8_t stage; const char *name; const char *f[3]; } EffMat;
        EffMat em[512];
        uint32_t nem = 0;
        static const char *const kArcs[8] = {
            "narc/z13_act_lz7.narc", "narc/z23_act_lz7.narc", "narc/z33_act_lz7.narc",
            "narc/z43_act_lz7.narc", "narc/z53_act_lz7.narc", "narc/z63_act_lz7.narc",
            "narc/z73_act_lz7.narc", "narc/zf3_act_lz7.narc"
        };
        static const uint8_t kStages[8] = {2, 5, 8, 11, 14, 17, 20, 23};
        static const char *const kSrcExt[3] = {".nsbma", ".nsbtp", ".nsbta"};
        static const char *const kOutExt[3] = {".dcc", ".dcp", ".dct"};
        for (int ai = 0; ai < 8; ai++) {
            for (size_t ei = 0; ei < sizeof(kEffects) / sizeof(kEffects[0]); ei++) {
                char key[256];
                snprintf(key, sizeof(key), "%s:%s.nsbmd", kArcs[ai], kEffects[ei]);
                if (!ds_model_map_first_ext(mmap, key, ".dcm")) continue;
                const char *fs[3] = {"", "", ""};
                int any = 0;
                for (int k = 0; k < 3; k++) {
                    snprintf(key, sizeof(key), "%s:%s%s", kArcs[ai], kEffects[ei], kSrcExt[k]);
                    const char *found = ds_model_map_first_ext(mmap, key, kOutExt[k]);
                    if (found) { fs[k] = found; any = 1; }
                }
                if (any) {
                    em[nem].stage = kStages[ai];
                    em[nem].name  = kEffects[ei];
                    em[nem].f[0] = fs[0]; em[nem].f[1] = fs[1]; em[nem].f[2] = fs[2];
                    nem++;
                }
            }
        }
        ds_buf_u32(&out, nem);
        for (uint32_t i = 0; i < nem; i++) {
            ds_buf_u8(&out, em[i].stage);
            ds_buf_zeros(&out, 3);
            append_fixstr(&out, em[i].name, 24);
            append_fixstr(&out, em[i].f[0], 96);
            append_fixstr(&out, em[i].f[1], 96);
            append_fixstr(&out, em[i].f[2], 96);
        }
    }

    char fpath[1024];
    ds_path_join(fpath, sizeof(fpath), boss_dir, "bossdata.bin");
    rc = ds_write_file(fpath, out.data, out.len);
    ds_buf_free(&out);

cleanup:
    for (uint32_t i = 0; i < narc_c; i++) free(arc_buf[i]);
    return rc;
}

static int build_bossex(const SrdcNdsRom *rom, const uint8_t *arm9, uint32_t a9len,
                        const uint8_t *ov1, uint32_t ov1len, const DsModelMap *mmap,
                        const char *out_dir) {
    char ex_dir[1024], fpath[1024];
    ds_path_join3(ex_dir, sizeof(ex_dir), out_dir, "boss", "extra");
    int rc = ds_mkdir_p(ex_dir);
    if (rc != SRDC_OK) return rc;

    const uint32_t nchunks = (uint32_t)(sizeof(kBossExChunks) / sizeof(kBossExChunks[0]));
    uint32_t hdr_size = 8u + 12u * nchunks;
    DsBuf data = {0}, out = {0};
    uint32_t t_addr[8], t_size[8], t_off[8];

    for (uint32_t i = 0; i < nchunks; i++) {
        uint32_t addr = kBossExChunks[i].addr, sz = kBossExChunks[i].size;
        const uint8_t *src = ds_rom_mem(arm9, a9len, ov1, ov1len, addr, sz);
        if (!src) { ds_buf_free(&data); return SRDC_ERR_FORMAT; }
        while (((hdr_size + data.len) & 3u) != (addr & 3u)) ds_buf_u8(&data, 0);
        t_addr[i] = addr; t_size[i] = sz; t_off[i] = hdr_size + data.len;
        ds_buf_append(&data, src, sz);
    }

    ds_buf_append(&out, "BXDT", 4);
    ds_buf_u16(&out, 1);
    ds_buf_u16(&out, (uint16_t)nchunks);
    for (uint32_t i = 0; i < nchunks; i++) {
        ds_buf_u32(&out, t_addr[i]);
        ds_buf_u32(&out, t_size[i]);
        ds_buf_u32(&out, t_off[i]);
    }
    ds_buf_append(&out, data.data, data.len);
    ds_buf_free(&data);
    ds_buf_align(&out, 4);

    /* bsex_md.nsbmd models + e_son/e_blz/son_easy/blz_easy */
    uint8_t *bsex_raw = NULL; uint32_t bsex_len = 0;
    rc = srdc_nds_read_file(rom, "mod/bsex_md.nsbmd", &bsex_raw, &bsex_len);
    if (rc != SRDC_OK) { ds_buf_free(&out); return rc; }
    DsG3dModelMeta *bsex_m = NULL; uint32_t nbsex = 0;
    rc = ds_g3d_bmd_meta(bsex_raw, bsex_len, &bsex_m, &nbsex);
    free(bsex_raw);
    if (rc != SRDC_OK) { ds_buf_free(&out); return rc; }

    const DsModelMapEnt *bsex_e = ds_model_map_find(mmap, "mod/bsex_md.nsbmd");
    ds_buf_u32(&out, nbsex + 4u);
    for (uint32_t i = 0; i < nbsex; i++) {
        char suf[48];
        snprintf(suf, sizeof(suf), "__%s.dcm", bsex_m[i].name);
        const char *found = "";
        if (bsex_e) {
            size_t sl = strlen(suf);
            for (uint32_t k = 0; k < bsex_e->noutputs; k++) {
                size_t ol = strlen(bsex_e->outputs[k]);
                if (ol >= sl && strcmp(bsex_e->outputs[k] + ol - sl, suf) == 0) {
                    found = bsex_e->outputs[k];
                    break;
                }
            }
        }
        append_fixstr(&out, found, 96);
    }
    static const char *const kExMods[4] = {"mod/e_son.nsbmd", "mod/e_blz.nsbmd", "mod/son_easy.nsbmd", "mod/blz_easy.nsbmd"};
    for (int i = 0; i < 4; i++) {
        const char *f = ds_model_map_first_ext(mmap, kExMods[i], ".dcm");
        append_fixstr(&out, f ? f : "", 96);
    }

    /* Anims */
    static const char *const kExAnims[4][2] = {
        {"narc/extra_act_lz7.narc:bsex_ca.nsbca", ".dca"},
        {"narc/extra_act_lz7.narc:bsex_va.nsbva", ".dcv"},
        {"narc/extra_act_lz7.narc:ex_ply_ca.nsbca", ".dca"},
        {"narc/extra_act_lz7.narc:ex_ply_va.nsbva", ".dcv"}
    };
    ds_buf_u32(&out, 4);
    for (int i = 0; i < 4; i++) {
        const char *f = ds_model_map_first_ext(mmap, kExAnims[i][0], kExAnims[i][1]);
        append_fixstr(&out, f ? f : "", 96);
    }

    /* Joints */
    uint32_t nj = (uint32_t)(sizeof(kExJoints) / sizeof(kExJoints[0]));
    ds_buf_u32(&out, nj);
    for (uint32_t i = 0; i < nj; i++) {
        uint8_t mi = kExJoints[i].model;
        uint16_t idx = 0xFFFFu;
        if (mi < nbsex) {
            for (uint32_t k = 0; k < bsex_m[mi].num_nodes; k++) {
                if (strcmp(bsex_m[mi].nodes[k], kExJoints[i].node) == 0) { idx = (uint16_t)k; break; }
            }
        }
        ds_buf_u8(&out, mi);
        ds_buf_u8(&out, 0);
        ds_buf_u16(&out, idx);
        append_fixstr(&out, kExJoints[i].node, 16);
    }
    ds_g3d_bmd_meta_free(bsex_m, nbsex);

    /* FX resources from extra_act_lz7.narc */
    DsNarc ex_narc;
    rc = ds_narc_open_rom(rom, "narc/extra_act_lz7.narc", 1, &ex_narc);
    if (rc != SRDC_OK) { ds_buf_free(&out); return rc; }

    static const char *const kFxExts[5] = {".dca", ".dcc", ".dcp", ".dct", ".dcv"};
    const uint32_t fx_count = 0x1Bu;
    ds_buf_u32(&out, fx_count);
    for (uint32_t k = 0; k < fx_count; k++) {
        const uint8_t *rec = ds_rom_mem(arm9, a9len, ov1, ov1len, 0x0231D6B4u + 0x1Cu * k, 0x1Cu);
        if (!rec) { ds_narc_free(&ex_narc); ds_buf_free(&out); return SRDC_ERR_FORMAT; }
        uint32_t flags = ds_rd32(rec);
        int32_t ids[6];
        for (int j = 0; j < 6; j++) ids[j] = (int32_t)ds_rd32(rec + 4 + 4 * j);
        char key[256];
        snprintf(key, sizeof(key), "narc/extra_act_lz7.narc:%s", ex_narc.entries[ids[0]].name);
        const char *mfile = ds_model_map_first_ext(mmap, key, ".dcm");
        ds_buf_u32(&out, flags);
        append_fixstr(&out, mfile ? mfile : "", 96);

        uint16_t counts[5] = {0};
        uint16_t frames[5][8];
        memset(frames, 0, sizeof(frames));
        for (int s = 0; s < 5; s++) {
            const char *af = "";
            int32_t fid = ids[s + 1];
            if (fid >= 0 && (uint32_t)fid < ex_narc.count) {
                uint8_t *dec = NULL; uint32_t dlen = 0;
                if (ds_maybe_decompress(ex_narc.buf + ex_narc.entries[fid].offset,
                                        ex_narc.entries[fid].size, &dec, &dlen) == SRDC_OK) {
                    uint16_t *fr = NULL; uint32_t nfr = 0;
                    if (ds_g3d_anim_frame_counts(dec, dlen, &fr, &nfr) == SRDC_OK) {
                        counts[s] = (uint16_t)nfr;
                        for (uint32_t c = 0; c < nfr && c < 8u; c++) frames[s][c] = fr[c];
                        free(fr);
                    }
                    free(dec);
                }
                snprintf(key, sizeof(key), "narc/extra_act_lz7.narc:%s", ex_narc.entries[fid].name);
                const char *found = ds_model_map_first_ext(mmap, key, kFxExts[s]);
                if (found) af = found;
            }
            append_fixstr(&out, af, 96);
        }
        for (int s = 0; s < 5; s++) ds_buf_u16(&out, counts[s]);
        for (int s = 0; s < 5; s++)
            for (int c = 0; c < 8; c++) ds_buf_u16(&out, frames[s][c]);
        ds_buf_zeros(&out, 2);
    }

    ds_path_join(fpath, sizeof(fpath), ex_dir, "bossex.bin");
    rc = ds_write_file(fpath, out.data, out.len);
    ds_buf_free(&out);
    if (rc != SRDC_OK) { ds_narc_free(&ex_narc); return rc; }

    /* Extra boss sprites (standalone direct BAC convert with SINGLE_PAGE rules) */
    {
        static const char *const kExSprs[3][3] = {
            {"ac_ex_fix_moji.bac", "ex_fix_moji", "narc__extra_act_lz7__ac_ex_fix_moji"},
            {"ac_itm_ring.bac",    "itm_ring",    "narc__extra_act_lz7__ac_itm_ring"},
            {"ac_ex_vs.bac",       "ex_vs",       "narc__extra_act_lz7__ac_ex_vs"}
        };
        for (int i = 0; i < 3; i++) {
            int idx = ds_narc_find(&ex_narc, kExSprs[i][0]);
            if (idx < 0) { ds_narc_free(&ex_narc); return SRDC_ERR_NOT_FOUND; }
            uint8_t *braw = NULL; uint32_t blen = 0;
            const uint8_t *ptr = ex_narc.buf + ex_narc.entries[idx].offset;
            uint32_t len = ex_narc.entries[idx].size;
            if (len >= 4 && memcmp(ptr, "BAC\n", 4) == 0) {
                braw = (uint8_t *)malloc(len);
                if (!braw) { ds_narc_free(&ex_narc); return SRDC_ERR_NOMEM; }
                memcpy(braw, ptr, len); blen = len;
            } else {
                rc = ds_maybe_decompress(ptr, len, &braw, &blen);
                if (rc != SRDC_OK) { ds_narc_free(&ex_narc); return rc; }
            }
            char sdir[1024];
            ds_path_join3(sdir, sizeof(sdir), ex_dir, "sprites", kExSprs[i][1]);
            rc = ds_bac_convert_mem(braw, blen, kExSprs[i][2], sdir, 1, 1, NULL);
            free(braw);
            if (rc != SRDC_OK) { ds_narc_free(&ex_narc); return rc; }
        }
    }

    /* zex.bin ("EXBG") */
    {
        uint8_t *zraw = NULL; uint32_t zlen = 0;
        rc = ds_maybe_decompress(ex_narc.buf + ex_narc.entries[0xB].offset, ex_narc.entries[0xB].size, &zraw, &zlen);
        if (rc != SRDC_OK) { ds_narc_free(&ex_narc); return rc; }
        DsBbgEx zex;
        rc = ds_bbg_load_ex(zraw, zlen, 0, 1, &zex);
        free(zraw);
        if (rc != SRDC_OK) { ds_narc_free(&ex_narc); return rc; }

        DsBuf zb = {0};
        ds_buf_append(&zb, "EXBG", 4);
        ds_buf_u16(&zb, zex.w);
        ds_buf_u16(&zb, zex.h);
        ds_buf_u16(&zb, 0x21u - 0xCu); /* 21 palettes */
        ds_buf_u16(&zb, 0);
        for (uint32_t i = 0; i < 256u; i++)
            ds_buf_u16(&zb, (i < zex.npal) ? zex.pal[i] : 0u);
        for (uint32_t fid = 0xCu; fid < 0x21u; fid++) {
            uint8_t *praw = NULL; uint32_t plen = 0;
            rc = ds_maybe_decompress(ex_narc.buf + ex_narc.entries[fid].offset, ex_narc.entries[fid].size, &praw, &plen);
            if (rc != SRDC_OK) { ds_buf_free(&zb); ds_bbg_ex_free(&zex); ds_narc_free(&ex_narc); return rc; }
            uint8_t *palb = NULL; uint32_t palblen = 0;
            rc = ds_bbg_palette(praw, plen, &palb, &palblen);
            free(praw);
            if (rc != SRDC_OK) { ds_buf_free(&zb); ds_bbg_ex_free(&zex); ds_narc_free(&ex_narc); return rc; }
            for (uint32_t i = 0; i < 192u; i++)
                ds_buf_u16(&zb, (2u * i + 1u < palblen) ? ds_rd16(palb + 2u * i) : 0u);
            free(palb);
        }
        ds_buf_append(&zb, zex.px, (uint32_t)zex.w * (uint32_t)zex.h);
        ds_bbg_ex_free(&zex);
        ds_path_join(fpath, sizeof(fpath), ex_dir, "zex.bin");
        rc = ds_write_file(fpath, zb.data, zb.len);
        ds_buf_free(&zb);
        if (rc != SRDC_OK) { ds_narc_free(&ex_narc); return rc; }
    }

    /* vs_son.bin & vs_blz.bin */
    {
        static const struct { uint32_t fid; const char *name; } kVs[2] = {
            {0x22u, "vs_son.bin"}, {0x23u, "vs_blz.bin"}
        };
        for (int i = 0; i < 2; i++) {
            uint8_t *vraw = NULL; uint32_t vlen = 0;
            rc = ds_maybe_decompress(ex_narc.buf + ex_narc.entries[kVs[i].fid].offset,
                                     ex_narc.entries[kVs[i].fid].size, &vraw, &vlen);
            if (rc != SRDC_OK) { ds_narc_free(&ex_narc); return rc; }
            DsBbgEx vb;
            rc = ds_bbg_load_ex(vraw, vlen, 1, 1, &vb);
            free(vraw);
            if (rc != SRDC_OK) { ds_narc_free(&ex_narc); return rc; }
            DsBuf outv = {0};
            ds_buf_append(&outv, "EXBG", 4);
            ds_buf_u16(&outv, vb.w);
            ds_buf_u16(&outv, vb.h);
            ds_buf_u16(&outv, 0);
            ds_buf_u16(&outv, 0);
            for (uint32_t k = 0; k < 256u; k++)
                ds_buf_u16(&outv, (k < vb.npal) ? vb.pal[k] : 0u);
            ds_buf_append(&outv, vb.px, (uint32_t)vb.w * (uint32_t)vb.h);
            ds_bbg_ex_free(&vb);
            ds_path_join(fpath, sizeof(fpath), ex_dir, kVs[i].name);
            rc = ds_write_file(fpath, outv.data, outv.len);
            ds_buf_free(&outv);
            if (rc != SRDC_OK) { ds_narc_free(&ex_narc); return rc; }
        }
    }

    ds_narc_free(&ex_narc);
    return SRDC_OK;
}

int srdc_convert_boss(const SrdcNdsRom *rom, const char *out_dir) {
    if (!rom || !out_dir) return SRDC_ERR_ARG;

    uint8_t *arm9 = NULL, *ov0 = NULL, *ov1 = NULL;
    uint32_t a9len = 0, ov0len = 0, ov1len = 0;
    DsModelMap mmap = {0};
    int rc = srdc_nds_read_arm9(rom, &arm9, &a9len);
    if (rc != SRDC_OK) return rc;
    rc = srdc_nds_read_overlay(rom, 0, &ov0, &ov0len);
    if (rc != SRDC_OK) { free(arm9); return rc; }
    rc = srdc_nds_read_overlay(rom, 1, &ov1, &ov1len);
    if (rc != SRDC_OK) { free(arm9); free(ov0); return rc; }
    rc = ds_model_map_build(rom, &mmap);
    if (rc != SRDC_OK) { free(arm9); free(ov0); free(ov1); return rc; }

    char boss_dir[1024];
    ds_path_join(boss_dir, sizeof(boss_dir), out_dir, "boss");
    rc = ds_mkdir_p(boss_dir);
    if (rc == SRDC_OK) rc = build_bossdata(rom, arm9, a9len, ov0, ov0len, &mmap, boss_dir);
    if (rc == SRDC_OK) rc = write_boss7_bac(rom, boss_dir);
    if (rc == SRDC_OK) rc = write_defeat_bg(rom, out_dir);
    if (rc == SRDC_OK) rc = build_bossex(rom, arm9, a9len, ov1, ov1len, &mmap, out_dir);

    ds_model_map_free(&mmap);
    free(arm9); free(ov0); free(ov1);
    return rc;
}
