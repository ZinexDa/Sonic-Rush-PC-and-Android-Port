/* Pure-C Sonic Rush objects-module data converter.
 * Exact port of dreamcast/game/objects/tools/objdata.py. */
#include "ds_prim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *name; uint32_t addr; uint32_t size; } ObjTable;

static const ObjTable kTables[] = {
    {"margin",          0x023686E0u, 0xF2u},
    {"ring_gravity",    0x023690E4u, 2u},
    {"itembox_rings",   0x02366B44u, 8u},
    {"itembox_vs",      0x02366B3Cu, 8u},
    {"player_spr_anim", 0x02368D14u, 0x68u},
    {"solid",           0x023661C0u, 48u * 8u},
    {"animal",          0x023661A8u, 24u},
    {"shake",           0x02077944u, 16u},
    {"col_attr",        0x023661A4u, 4u},
    {"bend_wobble",     0x023643D4u, 28u},
    {"pedestal",        0x02364400u, 48u},
    {"dec_margin",      0x023685ECu, 0xF2u},
    {"valve_ofs",       0x02364444u, 16u},
    {"valve_box",       0x02364454u, 32u},
    {"valve_puff",      0x02364474u, 32u},
    {"valve_anim",      0x02364494u, 48u},
};

static const char *const kDfFiles[] = {
    "gmk_jump30.df", "gmk_jump45.df", "gmk_jump60.df", "gmk_cargo.df",
    "gmk_jet.df", "gmk_switch.df", "gmk_switch_tate.df"
};

typedef struct {
    const char *arc;   /* "zone", "act_com", "player" */
    const char *name;
    const char *loose; /* may be NULL */
} ObjSlot;

static const ObjSlot kSlots[] = {
    {"act_com", "ac_itm_ring.bac", NULL},
    {"zone", "act/ac_gmk_spring.bac", "act/ac_gmk_spring.bac"},
    {"zone", "act/ac_gmk_dash_p.bac", "act/ac_gmk_dash_p.bac"},
    {"zone", "act/ac_gmk_dash_c.bac", "act/ac_gmk_dash_c.bac"},
    {"zone", "act/ac_gmk_dash_ct.bac", "act/ac_gmk_dash_ct.bac"},
    {"zone", "act/ac_itm_box.bac", "act/ac_itm_box.bac"},
    {"zone", "act/ac_gmk_needle.bac", "act/ac_gmk_needle.bac"},
    {"zone", "act/ac_gmk_goalring.bac", "act/ac_gmk_goalring.bac"},
    {"zone", "act/ac_gmk_marker.bac", "act/ac_gmk_marker.bac"},
    {"zone", "act/ac_ene_eggpawn.bac", "act/ac_ene_eggpawn.bac"},
    {"zone", "act/ac_ene_eggpawn_m.bac", "act/ac_ene_eggpawn_m.bac"},
    {"act_com", "act/ac_eff_zako_bomb.bac", "act/ac_eff_zako_bomb.bac"},
    {"act_com", "act/ac_eff_hahen_zako.bac", "act/ac_eff_hahen_zako.bac"},
    {"player", "act/son.bac", NULL},
    {"zone", "act/ac_gmk_trampoline.bac", "act/ac_gmk_trampoline.bac"},
    {"zone", "act/ac_gmk_bend_stick.bac", "act/ac_gmk_bend_stick.bac"},
    {"zone", "act/ac_gmk_rock_break.bac", "act/ac_gmk_rock_break.bac"},
    {"zone", "act/ac_gmk_rope.bac", "act/ac_gmk_rope.bac"},
    {"zone", "act/ac_gmk_rope_c_land.bac", "act/ac_gmk_rope_c_land.bac"},
    {"zone", "act/ac_gmk_rope_c_spring.bac", "act/ac_gmk_rope_c_spring.bac"},
    {"zone", "act/ac_gmk_rope_c.bac", "act/ac_gmk_rope_c.bac"},
    {"zone", "act/ac_gmk_jump_pedestal.bac", "act/ac_gmk_jump_pedestal.bac"},
    {"zone", "act/ac_gmk_floor_braek01.bac", "act/ac_gmk_floor_braek01.bac"},
    {"zone", "act/ac_gmk_land.bac", "act/ac_gmk_land.bac"},
    {"zone", "act/ac_gmk_wall_braek01.bac", "act/ac_gmk_wall_braek01.bac"},
    {"zone", "act/ac_gmk_iron_ball.bac", "act/ac_gmk_iron_ball.bac"},
    {"zone", "act/ac_gmk_special.bac", "act/ac_gmk_special.bac"},
    {"zone", "act/ac_gmk_cargo.bac", "act/ac_gmk_cargo.bac"},
    {"zone", "act/ac_ene_flapper.bac", "act/ac_ene_flapper.bac"},
    {"zone", "act/ac_ene_egg_diver.bac", "act/ac_ene_egg_diver.bac"},
    {"zone", "act/ac_dec_flower.bac", "act/ac_dec_flower.bac"},
    {"zone", "act/ac_dec_vine.bac", "act/ac_dec_vine.bac"},
    {"zone", "act/ac_dec_bird_nest.bac", "act/ac_dec_bird_nest.bac"},
    {"zone", "act/ac_dec_bird.bac", "act/ac_dec_bird.bac"},
    {"zone", "act/ac_dec_leaf.bac", "act/ac_dec_leaf.bac"},
    {"act_com", "act/ac_eff_found.bac", "act/ac_eff_found.bac"},
    {"act_com", "act/ac_eff_kemuri_brake.bac", "act/ac_eff_kemuri_brake.bac"},
    /* ANIMAL01..16 */
    {"zone", "act/ac_dec_animal01.bac", "act/ac_dec_animal01.bac"},
    {"zone", "act/ac_dec_animal02.bac", "act/ac_dec_animal02.bac"},
    {"zone", "act/ac_dec_animal03.bac", "act/ac_dec_animal03.bac"},
    {"zone", "act/ac_dec_animal04.bac", "act/ac_dec_animal04.bac"},
    {"zone", "act/ac_dec_animal05.bac", "act/ac_dec_animal05.bac"},
    {"zone", "act/ac_dec_animal06.bac", "act/ac_dec_animal06.bac"},
    {"zone", "act/ac_dec_animal07.bac", "act/ac_dec_animal07.bac"},
    {"zone", "act/ac_dec_animal08.bac", "act/ac_dec_animal08.bac"},
    {"zone", "act/ac_dec_animal09.bac", "act/ac_dec_animal09.bac"},
    {"zone", "act/ac_dec_animal10.bac", "act/ac_dec_animal10.bac"},
    {"zone", "act/ac_dec_animal11.bac", "act/ac_dec_animal11.bac"},
    {"zone", "act/ac_dec_animal12.bac", "act/ac_dec_animal12.bac"},
    {"zone", "act/ac_dec_animal13.bac", "act/ac_dec_animal13.bac"},
    {"zone", "act/ac_dec_animal14.bac", "act/ac_dec_animal14.bac"},
    {"zone", "act/ac_dec_animal15.bac", "act/ac_dec_animal15.bac"},
    {"zone", "act/ac_dec_animal16.bac", "act/ac_dec_animal16.bac"},
    /* v3 */
    {"zone", "act/ac_gmk_land_unrest.bac", "act/ac_gmk_land_unrest.bac"},
    {"zone", "act/ac_gmk_wheel2d.bac", "act/ac_gmk_wheel2d.bac"},
    {"zone", "act/ac_gmk_mine.bac", "act/ac_gmk_mine.bac"},
    {"zone", "act/ac_gmk_bubble.bac", "act/ac_gmk_bubble.bac"},
    {"zone", "act/ac_gmk_water_jet.bac", "act/ac_gmk_water_jet.bac"},
    {"zone", "act/ac_ene_kuragen_bomb.bac", "act/ac_ene_kuragen_bomb.bac"},
    {"zone", "act/ac_ene_kuragen_blitz.bac", "act/ac_ene_kuragen_blitz.bac"},
    {"zone", "act/ac_ene_egg_lancer.bac", "act/ac_ene_egg_lancer.bac"},
    {"zone", "act/ac_eff_water.bac", "act/ac_eff_water.bac"},
    {"zone", "act/ac_eff_water_gmk.bac", "act/ac_eff_water_gmk.bac"},
    {"act_com", "ac_fix_moji.bac", "act/ac_fix_moji.bac"},
    {"zone", "act/ac_dec_fountain.bac", "act/ac_dec_fountain.bac"},
    {"zone", "act/ac_gmk_water_fall.bac", "act/ac_gmk_water_fall.bac"},
    {"zone", "act/ac_gmk_wheel.bac", "act/ac_gmk_wheel.bac"},
    {"zone", "act/ac_dec_algae.bac", "act/ac_dec_algae.bac"},
    {"zone", "act/ac_dec_coral.bac", "act/ac_dec_coral.bac"},
    {"zone", "act/ac_dec_fish.bac", "act/ac_dec_fish.bac"},
    {"zone", "act/ac_ene_egg_bishop.bac", "act/ac_ene_egg_bishop.bac"},
    {"zone", "act/ac_ene_egg_hammer.bac", "act/ac_ene_egg_hammer.bac"},
    {"zone", "act/ac_gmk_hand2d.bac", "act/ac_gmk_hand2d.bac"},
    {"zone", "act/ac_gmk_rock.bac", "act/ac_gmk_rock.bac"},
    {"zone", "act/ac_gmk_sand_slider.bac", "act/ac_gmk_sand_slider.bac"},
    {"zone", "act/ac_eff_sand.bac", "act/ac_eff_sand.bac"},
    {"zone", "act/ac_eff_shadow.bac", "act/ac_eff_shadow.bac"},
    {"zone", "act/ac_gmk_rail.bac", "act/ac_gmk_rail.bac"},
    {"zone", "act/ac_gmk_wall.bac", "act/ac_gmk_wall.bac"},
    {"zone", "act/ac_gmk_hand.bac", "act/ac_gmk_hand.bac"},
    {"zone", "act/ac_dec_sand.bac", "act/ac_dec_sand.bac"},
    {"zone", "act/ac_dec_decora.bac", "act/ac_dec_decora.bac"},
    {"zone", "act/ac_dec_relief.bac", "act/ac_dec_relief.bac"},
    {"zone", "act/ac_dec_statue.bac", "act/ac_dec_statue.bac"},
    {"zone", "act/ac_dec_torch.bac", "act/ac_dec_torch.bac"},
    {"zone", "act/ac_dec_canops.bac", "act/ac_dec_canops.bac"},
    {"zone", "act/ac_dec_bed.bac", "act/ac_dec_bed.bac"},
    {"zone", "act/ac_dec_box.bac", "act/ac_dec_box.bac"},
    {"zone", "act/ac_dec_table_water.bac", "act/ac_dec_table_water.bac"},
    {"zone", "act/ac_eff_entrance.bac", "act/ac_eff_entrance.bac"},
    {"zone", "act/ac_gmk_rail6.bac", "act/ac_gmk_rail6.bac"},
    /* v4 */
    {"zone", "act/ac_gmk_crane_slide.bac", "act/ac_gmk_crane_slide.bac"},
    {"zone", "act/ac_gmk_neon_route.bac", "act/ac_gmk_neon_route.bac"},
    {"zone", "act/ac_gmk_shooter.bac", "act/ac_gmk_shooter.bac"},
    {"zone", "act/ac_gmk_swing_sky.bac", "act/ac_gmk_swing_sky.bac"},
    {"zone", "act/ac_gmk_switch.bac", "act/ac_gmk_switch.bac"},
    {"zone", "act/ac_fix_information.bac", "act/ac_fix_information.bac"},
    {"zone", "act/ac_dec_sonic_neon.bac", "act/ac_dec_sonic_neon.bac"},
    {"zone", "act/ac_dec_neon_floor.bac", "act/ac_dec_neon_floor.bac"},
    {"zone", "act/ac_dec_neon_land.bac", "act/ac_dec_neon_land.bac"},
    {"zone", "act/ac_dec_swing_sky_hang.bac", "act/ac_dec_swing_sky_hang.bac"},
    {"zone", "act/ac_dec_neon_ball.bac", "act/ac_dec_neon_ball.bac"},
    {"zone", "act/ac_dec_neon_pillar.bac", "act/ac_dec_neon_pillar.bac"},
    {"zone", "act/ac_dec_light4.bac", "act/ac_dec_light4.bac"},
    {"zone", "act/ac_dec_neon_ball2.bac", "act/ac_dec_neon_ball2.bac"},
    {"zone", "act/ac_dec_neon_star.bac", "act/ac_dec_neon_star.bac"},
    {"zone", "act/ac_gmk_glider.bac", "act/ac_gmk_glider.bac"},
    {"zone", "act/ac_gmk_needle_g.bac", "act/ac_gmk_needle_g.bac"},
    {"zone", "act/ac_gmk_parachute.bac", "act/ac_gmk_parachute.bac"},
    {"zone", "act/ac_gmk_saucer.bac", "act/ac_gmk_saucer.bac"},
    {"zone", "act/ac_gmk_cloud_3.bac", "act/ac_gmk_cloud_3.bac"},
    {"zone", "act/ac_itm_ring_graider.bac", "act/ac_itm_ring_graider.bac"},
    {"zone", "act/ac_ene_flapper3d.bac", "act/ac_ene_flapper3d.bac"},
    {"zone", "act/ac_dec_cloud.bac", "act/ac_dec_cloud.bac"},
    {"zone", "act/ac_dec_cloud_w.bac", "act/ac_dec_cloud_w.bac"},
    {"zone", "act/ac_dec_inner_pillar.bac", "act/ac_dec_inner_pillar.bac"},
    {"zone", "act/ac_dec_propeller.bac", "act/ac_dec_propeller.bac"},
    {"zone", "act/ac_dec_jet.bac", "act/ac_dec_jet.bac"},
    {"zone", "act/ac_dec_light.bac", "act/ac_dec_light.bac"},
    {"zone", "act/ac_dec_laser.bac", "act/ac_dec_laser.bac"},
    {"zone", "act/ac_gmk_crane.bac", "act/ac_gmk_crane.bac"},
    {"zone", "act/ac_gmk_pipe.bac", "act/ac_gmk_pipe.bac"},
    {"zone", "act/ac_gmk_piston.bac", "act/ac_gmk_piston.bac"},
    {"zone", "act/ac_gmk_valve.bac", "act/ac_gmk_valve.bac"},
    {"zone", "act/ac_gmk_jet_catapult.bac", "act/ac_gmk_jet_catapult.bac"},
    {"zone", "act/ac_eff_jet.bac", "act/ac_eff_jet.bac"},
    {"zone", "act/ac_eff_steam.bac", "act/ac_eff_steam.bac"},
    {"zone", "act/ac_dec_pipe.bac", "act/ac_dec_pipe.bac"},
    {"zone", "act/ac_dec_plane.bac", "act/ac_dec_plane.bac"},
    {"zone", "act/ac_gmk_air.bac", "act/ac_gmk_air.bac"},
    {"zone", "act/ac_gmk_cannon.bac", "act/ac_gmk_cannon.bac"},
    {"zone", "act/ac_gmk_duct.bac", "act/ac_gmk_duct.bac"},
    {"zone", "act/ac_gmk_rocket.bac", "act/ac_gmk_rocket.bac"},
    {"zone", "act/ac_gmk_swing.bac", "act/ac_gmk_swing.bac"},
    {"zone", "act/ac_dec_arrow.bac", "act/ac_dec_arrow.bac"},
    {"zone", "act/ac_ene_egg_sf.bac", "act/ac_ene_egg_sf.bac"},
    {"zone", "act/ac_ene_egg_solid.bac", "act/ac_ene_egg_solid.bac"},
    {"zone", "act/ac_ene_gun_hunter.bac", "act/ac_ene_gun_hunter.bac"},
    {"zone", "act/ac_ene_rhino.bac", "act/ac_ene_rhino.bac"},
    {"zone", "act/ac_ene_egg_bunny.bac", "act/ac_ene_egg_bunny.bac"},
    {"zone", "act/ac_ene_egg_flapper_laser.bac", "act/ac_ene_egg_flapper_laser.bac"},
    {"zone", "act/ac_ene_bomb_hawk.bac", "act/ac_ene_bomb_hawk.bac"},
    {"zone", "act/ac_ene_flapper_bat.bac", "act/ac_ene_flapper_bat.bac"},
    {"zone", "act/ac_ene_flapper_cannon.bac", "act/ac_ene_flapper_cannon.bac"},
    {"zone", "act/ac_ene_falco.bac", "act/ac_ene_falco.bac"},
    /* player & VS effects */
    {"act_com", "act/ac_eff_boost.bac", "act/ac_eff_boost.bac"},
    {"act_com", "act/ac_eff_kemuri_spin01.bac", "act/ac_eff_kemuri_spin01.bac"},
    {"act_com", "act/ac_eff_kemuri_spin02.bac", "act/ac_eff_kemuri_spin02.bac"},
    {"act_com", "act/ac_eff_trick.bac", "act/ac_eff_trick.bac"},
    {"act_com", "act/ac_eff_vs.bac", "act/ac_eff_vs.bac"},
    {"act_com", "act/ac_fix_vs.bac", "act/ac_fix_vs.bac"},
    {"act_com", "act/ac_eff_special.bac", "act/ac_eff_special.bac"},
};

static const uint32_t kPalanimTables[] = {
    0x02364568u, 0x0236454Cu, 0x02364558u, 0x0236457Cu, 0x0236459Cu
};

static const char *stage_name_for(int idx, char buf[8]) {
    if (idx == 23) return "zf3";
    if (idx == 26) return NULL;
    snprintf(buf, 8, "z%d%d", idx / 3 + 1, idx % 3 + 1);
    return buf;
}

static const char *act_archive_for(const char *st) {
    if (strcmp(st, "z42") == 0) return "z41";
    if (strcmp(st, "z52") == 0) return "z51";
    if (strcmp(st, "z62") == 0) return "z61";
    if (strcmp(st, "z72") == 0) return "z71";
    if (strcmp(st, "z81") == 0) return "z11";
    if (strcmp(st, "z91") == 0) return "z41";
    if (strcmp(st, "z92") == 0) return "z51";
    return st;
}

static int load_bac_from_source(const SrdcNdsRom *rom, const char *source, uint8_t **out, uint32_t *out_len) {
    const char *colon = strchr(source, ':');
    if (!colon) {
        return srdc_nds_read_file(rom, source, out, out_len);
    }
    char narc_path[256];
    size_t nl = (size_t)(colon - source);
    if (nl >= sizeof(narc_path)) return SRDC_ERR_FORMAT;
    memcpy(narc_path, source, nl);
    narc_path[nl] = '\0';
    const char *member = colon + 1;

    DsNarc narc;
    int rc = ds_narc_open_rom(rom, narc_path, 1, &narc);
    if (rc != SRDC_OK) return rc;
    int idx = ds_narc_find(&narc, member);
    if (idx < 0) { ds_narc_free(&narc); return SRDC_ERR_NOT_FOUND; }
    const uint8_t *ptr = narc.buf + narc.entries[idx].offset;
    uint32_t len = narc.entries[idx].size;
    if (len >= 4 && memcmp(ptr, "BAC\n", 4) == 0) {
        uint8_t *cp = (uint8_t *)malloc(len);
        if (!cp) { ds_narc_free(&narc); return SRDC_ERR_NOMEM; }
        memcpy(cp, ptr, len);
        *out = cp; *out_len = len;
        rc = SRDC_OK;
    } else {
        rc = ds_maybe_decompress(ptr, len, out, out_len);
    }
    ds_narc_free(&narc);
    return rc;
}

static int write_hbx_from_bac(const DsBac *bac, const char *out_path) {
    uint32_t total_frames = 0, total_events = 0;
    for (uint32_t a = 0; a < bac->num_anims; a++) {
        total_frames += bac->anims[a].num_frames;
        for (uint32_t f = 0; f < bac->anims[a].num_frames; f++)
            total_events += bac->anims[a].frames[f].num_hitboxes;
    }
    DsBuf b = {0};
    ds_buf_append(&b, "HBOX", 4);
    ds_buf_u16(&b, 1);
    ds_buf_u16(&b, (uint16_t)bac->num_anims);
    ds_buf_u16(&b, (uint16_t)total_frames);
    ds_buf_u16(&b, (uint16_t)total_events);
    ds_buf_u32(&b, 0);

    uint32_t ff = 0;
    for (uint32_t a = 0; a < bac->num_anims; a++) {
        ds_buf_u16(&b, (uint16_t)ff);
        ds_buf_u16(&b, (uint16_t)bac->anims[a].num_frames);
        ff += bac->anims[a].num_frames;
    }
    uint32_t fe = 0;
    for (uint32_t a = 0; a < bac->num_anims; a++) {
        for (uint32_t f = 0; f < bac->anims[a].num_frames; f++) {
            uint32_t nh = bac->anims[a].frames[f].num_hitboxes;
            ds_buf_u16(&b, (uint16_t)fe);
            ds_buf_u16(&b, (uint16_t)nh);
            fe += nh;
        }
    }
    for (uint32_t a = 0; a < bac->num_anims; a++) {
        for (uint32_t f = 0; f < bac->anims[a].num_frames; f++) {
            const DsBacFrame *fr = &bac->anims[a].frames[f];
            for (uint32_t h = 0; h < fr->num_hitboxes; h++) {
                const DsBacHitbox *hb = &fr->hitboxes[h];
                ds_buf_u8(&b, (uint8_t)hb->slot);
                ds_buf_u8(&b, 0);
                ds_buf_u16(&b, hb->flags);
                ds_buf_u16(&b, (uint16_t)hb->rect[0]);
                ds_buf_u16(&b, (uint16_t)hb->rect[1]);
                ds_buf_u16(&b, (uint16_t)hb->rect[2]);
                ds_buf_u16(&b, (uint16_t)hb->rect[3]);
            }
        }
    }
    int rc = ds_write_file(out_path, b.data, b.len);
    ds_buf_free(&b);
    return rc;
}

typedef struct {
    char sid[48];
    char source[256];
    uint32_t stage_mask;
} NeededSpr;

static int cmp_needed_spr(const void *a, const void *b) {
    return strcmp(((const NeededSpr *)a)->sid, ((const NeededSpr *)b)->sid);
}

int srdc_convert_objects(const SrdcNdsRom *rom, const char *out_dir) {
    if (!rom || !out_dir) return SRDC_ERR_ARG;

    uint8_t *arm9 = NULL, *ov0 = NULL;
    uint32_t arm9_len = 0, ov0_len = 0;
    DsSpriteMap smap = {0};
    int rc = srdc_nds_read_arm9(rom, &arm9, &arm9_len);
    if (rc != SRDC_OK) return rc;
    rc = srdc_nds_read_overlay(rom, 0, &ov0, &ov0_len);
    if (rc != SRDC_OK) { free(arm9); return rc; }
    rc = ds_sprite_map_build(rom, &smap);
    if (rc != SRDC_OK) { free(arm9); free(ov0); return rc; }

    char obj_dir[1024], hbx_dir[1024], fpath[1024];
    ds_path_join(obj_dir, sizeof(obj_dir), out_dir, "objects");
    ds_path_join(hbx_dir, sizeof(hbx_dir), obj_dir, "hbx");
    rc = ds_mkdir_p(hbx_dir);
    if (rc != SRDC_OK) goto cleanup;

    const uint32_t nslots = (uint32_t)(sizeof(kSlots) / sizeof(kSlots[0]));
    const uint32_t nstages = 27u;
    const uint32_t id_len = 48u;

    DsBuf blob = {0};
    ds_buf_append(&blob, "ROBJ", 4);
    ds_buf_u16(&blob, 4);
    ds_buf_u16(&blob, (uint16_t)nslots);
    ds_buf_u16(&blob, (uint16_t)nstages);
    ds_buf_u16(&blob, (uint16_t)id_len);

    for (size_t i = 0; i < sizeof(kTables) / sizeof(kTables[0]); i++) {
        const uint8_t *p = ds_rom_mem(arm9, arm9_len, ov0, ov0_len, kTables[i].addr, kTables[i].size);
        if (!p) { rc = SRDC_ERR_FORMAT; ds_buf_free(&blob); goto cleanup; }
        ds_buf_append(&blob, p, kTables[i].size);
        ds_buf_align(&blob, 4);
    }

    NeededSpr *needed = (NeededSpr *)calloc(512, sizeof(NeededSpr));
    uint32_t nneeded = 0;
    if (!needed) { rc = SRDC_ERR_NOMEM; ds_buf_free(&blob); goto cleanup; }

    for (int s = 0; s < (int)nstages; s++) {
        char sbuf[8];
        const char *st = stage_name_for(s, sbuf);
        for (uint32_t sl = 0; sl < nslots; sl++) {
            const char *sid = NULL;
            const char *src_found = NULL;
            char key[256];
            if (st) {
                if (strcmp(kSlots[sl].arc, "zone") == 0)
                    snprintf(key, sizeof(key), "narc/%s_act_lz7.narc:%s", act_archive_for(st), kSlots[sl].name);
                else if (strcmp(kSlots[sl].arc, "act_com") == 0)
                    snprintf(key, sizeof(key), "narc/act_com_lz7.narc:%s", kSlots[sl].name);
                else
                    snprintf(key, sizeof(key), "narc/player_lz7.narc:%s", kSlots[sl].name);
                sid = ds_sprite_map_find(&smap, key);
                if (sid) {
                    src_found = key;
                } else if (kSlots[sl].loose) {
                    sid = ds_sprite_map_find(&smap, kSlots[sl].loose);
                    if (sid) src_found = kSlots[sl].loose;
                }
            }
            if (sid) {
                int found = 0;
                for (uint32_t k = 0; k < nneeded; k++) {
                    if (strcmp(needed[k].sid, sid) == 0) {
                        needed[k].stage_mask |= (1u << s);
                        found = 1;
                        break;
                    }
                }
                if (!found && nneeded < 512) {
                    snprintf(needed[nneeded].sid, sizeof(needed[nneeded].sid), "%s", sid);
                    snprintf(needed[nneeded].source, sizeof(needed[nneeded].source), "%s", src_found);
                    needed[nneeded].stage_mask = (1u << s);
                    nneeded++;
                }
            }
            uint8_t slot_buf[48];
            memset(slot_buf, 0, sizeof(slot_buf));
            if (sid) {
                size_t l = strlen(sid);
                if (l >= id_len) l = id_len - 1;
                memcpy(slot_buf, sid, l);
            }
            ds_buf_append(&blob, slot_buf, id_len);
        }
    }

    /* Per-stage .df collision blobs */
    uint32_t dir_off = blob.len;
    ds_buf_zeros(&blob, 4u * (nstages + 1u));
    for (int s = 0; s < (int)nstages; s++) {
        ds_wr32(blob.data + dir_off + 4u * (uint32_t)s, blob.len);
        char sbuf[8];
        const char *st = stage_name_for(s, sbuf);
        if (!st) continue;

        DsNarc narc;
        int has_narc = 0;
        char npath[128];
        snprintf(npath, sizeof(npath), "narc/%s_act_lz7.narc", act_archive_for(st));
        if (ds_narc_open_rom(rom, npath, 1, &narc) == SRDC_OK) has_narc = 1;

        for (size_t di = 0; di < sizeof(kDfFiles) / sizeof(kDfFiles[0]); di++) {
            const uint8_t *dptr = NULL;
            uint32_t dlen = 0;
            uint8_t *owned = NULL;
            if (has_narc) {
                char mkey[128];
                snprintf(mkey, sizeof(mkey), "dat/gmk/%s", kDfFiles[di]);
                int idx = ds_narc_find(&narc, mkey);
                if (idx >= 0) {
                    dptr = narc.buf + narc.entries[idx].offset;
                    dlen = narc.entries[idx].size;
                }
            }
            if (!dptr) {
                char lkey[128];
                snprintf(lkey, sizeof(lkey), "dat/gmk/%s", kDfFiles[di]);
                if (srdc_nds_read_file(rom, lkey, &owned, &dlen) == SRDC_OK)
                    dptr = owned;
            }
            if (dptr) {
                uint8_t nbuf[24];
                memset(nbuf, 0, sizeof(nbuf));
                size_t nl = strlen(kDfFiles[di]);
                if (nl > 24) nl = 24;
                memcpy(nbuf, kDfFiles[di], nl);
                ds_buf_append(&blob, nbuf, 24);
                ds_buf_u32(&blob, dlen);
                ds_buf_append(&blob, dptr, dlen);
                ds_buf_align(&blob, 4);
            }
            free(owned);
        }
        if (has_narc) ds_narc_free(&narc);
    }
    ds_wr32(blob.data + dir_off + 4u * nstages, blob.len);

    ds_path_join(fpath, sizeof(fpath), obj_dir, "objdata.bin");
    rc = ds_write_file(fpath, blob.data, blob.len);
    ds_buf_free(&blob);
    if (rc != SRDC_OK) { free(needed); goto cleanup; }

    /* Write hbx/<sid>.hbx directly from ROM BACs */
    qsort(needed, nneeded, sizeof(NeededSpr), cmp_needed_spr);
    for (uint32_t i = 0; i < nneeded; i++) {
        uint8_t *braw = NULL;
        uint32_t blen = 0;
        rc = load_bac_from_source(rom, needed[i].source, &braw, &blen);
        if (rc != SRDC_OK) { free(needed); goto cleanup; }
        DsBac bac;
        rc = ds_bac_parse(braw, blen, &bac);
        if (rc != SRDC_OK) { free(braw); free(needed); goto cleanup; }
        char hname[64];
        snprintf(hname, sizeof(hname), "%s.hbx", needed[i].sid);
        ds_path_join(fpath, sizeof(fpath), hbx_dir, hname);
        rc = write_hbx_from_bac(&bac, fpath);
        ds_bac_free(&bac);
        free(braw);
        if (rc != SRDC_OK) { free(needed); goto cleanup; }
    }

    /* palanim.bin ("RPAL" v1) */
    {
        DsBuf pb = {0};
        uint32_t nt = (uint32_t)(sizeof(kPalanimTables) / sizeof(kPalanimTables[0]));
        ds_buf_append(&pb, "RPAL", 4);
        ds_buf_u16(&pb, 1);
        ds_buf_u16(&pb, (uint16_t)nt);
        for (uint32_t i = 0; i < nt; i++) {
            uint32_t addr = kPalanimTables[i];
            uint8_t ents[64][4];
            uint32_t n = 0;
            while (n < 64) {
                const uint8_t *p = ds_vmem_ptr(ov0, ov0_len, SRDC_OV_BASE, addr + 4u * n, 4);
                if (!p) { ds_buf_free(&pb); free(needed); rc = SRDC_ERR_FORMAT; goto cleanup; }
                memcpy(ents[n], p, 4);
                uint8_t t = p[2], fl = p[3];
                n++;
                if ((fl & 1u) || t == 0) break;
            }
            ds_buf_u32(&pb, addr);
            ds_buf_u16(&pb, (uint16_t)n);
            ds_buf_u16(&pb, 0);
            for (uint32_t k = 0; k < n; k++) ds_buf_append(&pb, ents[k], 4);
        }
        ds_path_join(fpath, sizeof(fpath), obj_dir, "palanim.bin");
        rc = ds_write_file(fpath, pb.data, pb.len);
        ds_buf_free(&pb);
        if (rc != SRDC_OK) { free(needed); goto cleanup; }
    }

    /* sprites.txt */
    {
        DsBuf stxt = {0};
        const char *hdr =
            "# sprite directories (build/dreamcast/sprites/bac/<id>/) used by the object module\n"
            "# disc: /cd/sprites/<id>/{frames.bin,atlas0.argb1555}  /cd/objects/{objdata.bin,hbx/<id>.hbx}\n";
        ds_buf_append(&stxt, hdr, (uint32_t)strlen(hdr));
        for (uint32_t i = 0; i < nneeded; i++) {
            const char *snames[27];
            uint32_t ns = 0;
            char sbufs[27][8];
            for (int s = 0; s < 27; s++) {
                if (needed[i].stage_mask & (1u << s)) {
                    const char *sn = stage_name_for(s, sbufs[s]);
                    if (sn) snames[ns++] = sn;
                }
            }
            /* Sort stage names lexicographically to match Python sorted() */
            for (uint32_t a = 0; a < ns; a++)
                for (uint32_t b = a + 1; b < ns; b++)
                    if (strcmp(snames[a], snames[b]) > 0) {
                        const char *t = snames[a]; snames[a] = snames[b]; snames[b] = t;
                    }
            ds_buf_append(&stxt, needed[i].sid, (uint32_t)strlen(needed[i].sid));
            ds_buf_u8(&stxt, '\t');
            for (uint32_t a = 0; a < ns; a++) {
                if (a > 0) ds_buf_u8(&stxt, ' ');
                ds_buf_append(&stxt, snames[a], (uint32_t)strlen(snames[a]));
            }
            ds_buf_u8(&stxt, '\n');
        }
        ds_path_join(fpath, sizeof(fpath), obj_dir, "sprites.txt");
        rc = ds_write_file(fpath, stxt.data, stxt.len);
        ds_buf_free(&stxt);
    }

    free(needed);
cleanup:
    ds_sprite_map_free(&smap);
    free(arm9);
    free(ov0);
    return rc;
}
