/* Unified end-to-end Sonic Rush ROM importer (PC CLI/launcher + Android JNI/SAF).
 * Pure C11, zero Python/Pillow/numpy/external executables. */
#include "ds_prim.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#define imp_rmdir(p) _rmdir(p)
#else
#include <sys/statvfs.h>
#include <unistd.h>
#define imp_rmdir(p) rmdir(p)
#endif

/* Minimum free space required before starting full import (bytes).
 * Final disc is ~465 MB; peak temporary overhead before data.pak DROP_PACKED is ~70 MB. */
#define SRDC_MIN_FREE_BYTES (650ULL * 1024ULL * 1024ULL)

/* Per-stage sprite preload lists (sprite folder names only, zero ROM data).
 * Used by srdc_pak_pack_stages() to build objects/stage00.pak .. stage25.pak. */
static const char *const kStagePreloadLines[26] = {
    "res z11 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_gmk_dash_c act__ac_gmk_dash_ct act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_ene_eggpawn act__ac_ene_eggpawn_m act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_trampoline act__ac_gmk_bend_stick act__ac_gmk_rock_break act__ac_gmk_rope act__ac_gmk_rope_c_land act__ac_gmk_rope_c_spring act__ac_gmk_rope_c act__ac_gmk_jump_pedestal act__ac_gmk_floor_braek01 act__ac_gmk_land act__ac_gmk_wall_braek01 act__ac_gmk_special act__ac_gmk_cargo act__ac_ene_flapper act__ac_dec_flower act__ac_dec_vine act__ac_dec_bird_nest act__ac_dec_bird act__ac_dec_leaf act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal02 act__ac_dec_animal05 act__ac_dec_animal07 act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z12 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_gmk_dash_c act__ac_gmk_dash_ct act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_ene_eggpawn act__ac_ene_eggpawn_m act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_trampoline act__ac_gmk_bend_stick act__ac_gmk_rock_break act__ac_gmk_rope act__ac_gmk_rope_c_land act__ac_gmk_rope_c_spring act__ac_gmk_rope_c act__ac_gmk_jump_pedestal act__ac_gmk_land act__ac_gmk_wall_braek01 act__ac_gmk_iron_ball act__ac_gmk_special act__ac_gmk_cargo act__ac_ene_flapper act__ac_dec_flower act__ac_dec_vine act__ac_dec_bird_nest act__ac_dec_bird act__ac_dec_leaf act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal02 act__ac_dec_animal05 act__ac_dec_animal07 act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z13 preload act__ac_itm_ring act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_eff_found act__ac_dec_animal02 act__ac_dec_animal05 act__ac_dec_animal07\n",
    "res z21 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_itm_box act__ac_gmk_goalring act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_jump_pedestal narc__z21_act_lz7__act__ac_gmk_land act__ac_gmk_special act__ac_gmk_cargo act__ac_ene_egg_diver act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal01 act__ac_dec_animal08 act__ac_dec_animal09 act__ac_gmk_land_unrest act__ac_gmk_wheel2d act__ac_gmk_mine act__ac_gmk_bubble act__ac_gmk_water_jet act__ac_ene_kuragen_bomb act__ac_ene_kuragen_blitz act__ac_ene_egg_lancer act__ac_eff_water act__ac_eff_water_gmk act__ac_fix_moji act__ac_dec_fountain act__ac_gmk_water_fall act__ac_gmk_wheel act__ac_dec_algae act__ac_dec_fish act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z22 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic narc__z21_act_lz7__act__ac_gmk_land act__ac_gmk_special act__ac_gmk_cargo act__ac_ene_flapper act__ac_ene_egg_diver act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal01 act__ac_dec_animal08 act__ac_dec_animal09 act__ac_gmk_land_unrest act__ac_gmk_wheel2d act__ac_gmk_mine act__ac_gmk_bubble act__ac_gmk_water_jet act__ac_ene_kuragen_bomb act__ac_ene_kuragen_blitz act__ac_ene_egg_lancer act__ac_eff_water act__ac_eff_water_gmk act__ac_fix_moji act__ac_dec_fountain act__ac_gmk_water_fall act__ac_gmk_wheel act__ac_dec_algae act__ac_dec_fish act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z23 preload act__ac_itm_ring act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_eff_found act__ac_dec_animal01 act__ac_dec_animal08 act__ac_dec_animal09 act__ac_gmk_bubble act__ac_eff_water\n",
    "res z31 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_gmk_dash_c act__ac_gmk_dash_ct act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_ene_eggpawn act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_jump_pedestal narc__z31_act_lz7__act__ac_gmk_floor_braek01 narc__z31_act_lz7__act__ac_gmk_land narc__z31_act_lz7__act__ac_gmk_wall_braek01 act__ac_gmk_special act__ac_gmk_cargo act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal06 act__ac_dec_animal14 act__ac_dec_animal15 act__ac_ene_egg_bishop act__ac_ene_egg_hammer act__ac_gmk_hand2d act__ac_gmk_rock act__ac_gmk_sand_slider act__ac_eff_sand act__ac_eff_shadow act__ac_gmk_rail act__ac_gmk_wall act__ac_gmk_hand act__ac_dec_sand act__ac_dec_decora act__ac_dec_relief act__ac_dec_statue act__ac_dec_torch act__ac_dec_canops act__ac_dec_bed act__ac_dec_box act__ac_eff_entrance act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z32 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_gmk_dash_c act__ac_gmk_dash_ct act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_ene_eggpawn act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_jump_pedestal narc__z31_act_lz7__act__ac_gmk_floor_braek01 narc__z31_act_lz7__act__ac_gmk_land narc__z31_act_lz7__act__ac_gmk_wall_braek01 act__ac_gmk_special act__ac_gmk_cargo act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal06 act__ac_dec_animal14 act__ac_dec_animal15 act__ac_ene_egg_bishop act__ac_ene_egg_hammer act__ac_gmk_hand2d act__ac_gmk_rock act__ac_gmk_sand_slider act__ac_eff_sand act__ac_eff_shadow act__ac_gmk_rail act__ac_gmk_wall act__ac_gmk_hand act__ac_dec_sand act__ac_dec_decora act__ac_dec_relief act__ac_dec_statue act__ac_dec_torch act__ac_dec_canops act__ac_dec_bed act__ac_dec_box act__ac_dec_table_water act__ac_eff_entrance act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z33 preload act__ac_itm_ring act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_eff_found act__ac_dec_animal06 act__ac_dec_animal14 act__ac_dec_animal15\n",
    "res z41 preload act__ac_itm_ring narc__z41_act_lz7__act__ac_gmk_spring act__ac_gmk_dash_p act__ac_gmk_dash_c act__ac_gmk_dash_ct act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_jump_pedestal narc__z41_act_lz7__act__ac_gmk_land narc__z41_act_lz7__act__ac_gmk_wall_braek01 narc__z41_act_lz7__act__ac_gmk_iron_ball act__ac_gmk_special act__ac_gmk_cargo act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal07 act__ac_dec_animal10 act__ac_dec_animal11 act__ac_gmk_crane_slide act__ac_gmk_neon_route act__ac_gmk_shooter act__ac_gmk_swing_sky act__ac_gmk_switch act__ac_fix_information act__ac_dec_sonic_neon act__ac_dec_neon_floor act__ac_dec_swing_sky_hang act__ac_dec_neon_ball act__ac_dec_neon_pillar act__ac_dec_light4 act__ac_dec_neon_ball2 act__ac_dec_neon_star act__ac_ene_egg_bunny act__ac_ene_flapper_bat act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z42 preload act__ac_itm_ring narc__z41_act_lz7__act__ac_gmk_spring act__ac_gmk_dash_p act__ac_gmk_dash_c act__ac_gmk_dash_ct act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_jump_pedestal narc__z41_act_lz7__act__ac_gmk_land narc__z41_act_lz7__act__ac_gmk_wall_braek01 narc__z41_act_lz7__act__ac_gmk_iron_ball act__ac_gmk_special act__ac_gmk_cargo act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal07 act__ac_dec_animal10 act__ac_dec_animal11 act__ac_gmk_crane_slide act__ac_gmk_neon_route act__ac_gmk_shooter act__ac_gmk_swing_sky act__ac_gmk_switch act__ac_fix_information act__ac_dec_sonic_neon act__ac_dec_neon_floor act__ac_dec_neon_land act__ac_dec_swing_sky_hang act__ac_dec_neon_ball act__ac_dec_neon_pillar act__ac_dec_light4 act__ac_dec_neon_ball2 act__ac_dec_neon_star act__ac_ene_egg_bunny act__ac_ene_flapper_bat act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z43 preload act__ac_itm_ring act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_eff_found act__ac_dec_animal07 act__ac_dec_animal10 act__ac_dec_animal11\n",
    "res z51 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_gmk_dash_c act__ac_gmk_dash_ct act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_ene_eggpawn act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_jump_pedestal narc__z51_act_lz7__act__ac_gmk_land narc__z51_act_lz7__act__ac_gmk_wall_braek01 act__ac_gmk_special act__ac_gmk_cargo act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal01 act__ac_dec_animal08 act__ac_dec_animal10 act__ac_ene_egg_hammer narc__z51_act_lz7__act__ac_gmk_wall act__ac_eff_entrance act__ac_gmk_crane act__ac_gmk_pipe act__ac_gmk_piston act__ac_gmk_valve act__ac_gmk_jet_catapult act__ac_eff_jet act__ac_eff_steam act__ac_dec_pipe act__ac_dec_plane act__ac_ene_gun_hunter act__ac_ene_rhino act__ac_ene_bomb_hawk act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z52 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_gmk_dash_c act__ac_gmk_dash_ct act__ac_itm_box act__ac_gmk_goalring act__ac_gmk_marker act__ac_ene_eggpawn act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic narc__z51_act_lz7__act__ac_gmk_land narc__z51_act_lz7__act__ac_gmk_wall_braek01 act__ac_gmk_special act__ac_gmk_cargo act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal01 act__ac_dec_animal08 act__ac_dec_animal10 act__ac_ene_egg_hammer narc__z51_act_lz7__act__ac_gmk_wall act__ac_eff_entrance act__ac_gmk_crane act__ac_gmk_pipe act__ac_gmk_piston act__ac_gmk_valve act__ac_gmk_jet_catapult act__ac_eff_jet act__ac_eff_steam act__ac_dec_pipe act__ac_dec_plane act__ac_ene_gun_hunter act__ac_ene_rhino act__ac_ene_bomb_hawk act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z53 preload act__ac_itm_ring act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_eff_found act__ac_dec_animal01 act__ac_dec_animal08 act__ac_dec_animal10\n",
    "res z61 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_rope act__ac_gmk_jump_pedestal narc__z61_act_lz7__act__ac_gmk_land narc__z61_act_lz7__act__ac_gmk_wall_braek01 act__ac_gmk_special act__ac_gmk_cargo act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal04 act__ac_dec_animal07 act__ac_dec_animal13 act__ac_gmk_rail6 act__ac_gmk_glider act__ac_gmk_parachute act__ac_gmk_saucer act__ac_gmk_cloud_3 act__ac_itm_ring_graider act__ac_ene_flapper3d act__ac_dec_cloud act__ac_dec_cloud_w act__ac_dec_inner_pillar act__ac_dec_propeller act__ac_dec_jet act__ac_dec_light act__ac_dec_laser act__ac_ene_flapper_cannon act__ac_ene_falco act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z62 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_rope act__ac_gmk_jump_pedestal narc__z61_act_lz7__act__ac_gmk_land narc__z61_act_lz7__act__ac_gmk_wall_braek01 act__ac_gmk_special act__ac_gmk_cargo act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal04 act__ac_dec_animal07 act__ac_dec_animal13 act__ac_gmk_rail6 act__ac_gmk_glider act__ac_gmk_needle_g act__ac_gmk_parachute act__ac_gmk_saucer act__ac_gmk_cloud_3 act__ac_itm_ring_graider act__ac_ene_flapper3d act__ac_dec_cloud act__ac_dec_cloud_w act__ac_dec_inner_pillar act__ac_dec_propeller act__ac_dec_jet act__ac_dec_light act__ac_dec_laser act__ac_ene_flapper_cannon act__ac_ene_falco act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z63 preload act__ac_itm_ring act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_eff_found act__ac_dec_animal04 act__ac_dec_animal07 act__ac_dec_animal13\n",
    "res z71 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_gmk_dash_c act__ac_gmk_dash_ct act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_jump_pedestal narc__z71_act_lz7__act__ac_gmk_land act__ac_gmk_special act__ac_gmk_cargo act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal03 act__ac_dec_animal12 act__ac_fix_information act__ac_dec_laser act__ac_gmk_air act__ac_gmk_cannon act__ac_gmk_duct act__ac_gmk_rocket act__ac_gmk_swing act__ac_dec_arrow act__ac_ene_egg_sf act__ac_ene_egg_solid act__ac_ene_egg_flapper_laser act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z72 preload act__ac_itm_ring act__ac_gmk_spring act__ac_gmk_dash_p act__ac_gmk_dash_c act__ac_gmk_dash_ct act__ac_itm_box act__ac_gmk_needle act__ac_gmk_goalring act__ac_gmk_marker act__ac_ene_eggpawn act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic narc__z71_act_lz7__act__ac_gmk_land narc__z71_act_lz7__act__ac_gmk_wall_braek01 act__ac_gmk_special act__ac_gmk_cargo act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal03 act__ac_dec_animal12 act__ac_ene_egg_hammer narc__z71_act_lz7__act__ac_gmk_wall act__ac_eff_entrance act__ac_fix_information act__ac_gmk_air act__ac_gmk_cannon act__ac_gmk_duct act__ac_gmk_rocket act__ac_gmk_swing act__ac_dec_arrow act__ac_ene_egg_sf act__ac_ene_egg_solid act__ac_ene_egg_flapper_laser act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z73 preload act__ac_itm_ring act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_eff_found act__ac_dec_animal03 act__ac_dec_animal12\n",
    "res z81 preload act__ac_itm_ring act__ac_gmk_spring act__ac_itm_box act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_gmk_trampoline act__ac_gmk_bend_stick act__ac_dec_flower act__ac_dec_vine act__ac_dec_bird act__ac_dec_leaf act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal01 act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z82 preload act__ac_itm_ring act__ac_gmk_spring act__ac_itm_box act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic narc__z31_act_lz7__act__ac_gmk_floor_braek01 narc__z31_act_lz7__act__ac_gmk_land act__ac_eff_found act__ac_eff_kemuri_brake act__ac_dec_animal01 act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z91 preload act__ac_itm_ring narc__z41_act_lz7__act__ac_gmk_spring act__ac_gmk_dash_p act__ac_itm_box act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic narc__z41_act_lz7__act__ac_gmk_land act__ac_eff_found act__ac_eff_kemuri_brake act__ac_gmk_neon_route act__ac_gmk_shooter act__ac_gmk_switch act__ac_dec_neon_floor act__ac_dec_neon_land act__ac_dec_neon_star act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res z92 preload act__ac_itm_ring act__ac_gmk_spring act__ac_itm_box act__ac_gmk_marker act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic narc__z51_act_lz7__act__ac_gmk_wall_braek01 act__ac_eff_found act__ac_eff_kemuri_brake act__ac_gmk_pipe act__ac_gmk_piston act__ac_dec_pipe act__ac_dec_plane act__ac_eff_boost act__ac_eff_kemuri_spin01 act__ac_eff_kemuri_spin02 act__ac_eff_trick\n",
    "res zf3 preload act__ac_itm_ring act__ac_eff_zako_bomb act__ac_eff_hahen_zako act__ac_sonic act__ac_eff_found act__ac_dec_animal01\n"
};

/* ============================================================================
 * Helpers: free space, recursive delete, file copy, directory flatten
 * ============================================================================ */
static int check_free_space(const char *dir, uint64_t need_bytes) {
#ifdef _WIN32
    ULARGE_INTEGER avail;
    if (!GetDiskFreeSpaceExA(dir, &avail, NULL, NULL))
        return SRDC_OK; /* non-fatal if filesystem cannot report */
    return (avail.QuadPart >= need_bytes) ? SRDC_OK : SRDC_ERR_NO_SPACE;
#else
    struct statvfs st;
    if (statvfs(dir, &st) != 0)
        return SRDC_OK;
    uint64_t avail = (uint64_t)st.f_bavail * (uint64_t)st.f_frsize;
    return (avail >= need_bytes) ? SRDC_OK : SRDC_ERR_NO_SPACE;
#endif
}

static int is_dir_path(const char *p) {
    struct stat st;
    return (stat(p, &st) == 0 && S_ISDIR(st.st_mode));
}

static void remove_tree_rec(const char *path) {
    if (!is_dir_path(path)) {
        remove(path);
        return;
    }
    DIR *d = opendir(path);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            char sub[1024];
            ds_path_join(sub, sizeof(sub), path, de->d_name);
            remove_tree_rec(sub);
        }
        closedir(d);
    }
    imp_rmdir(path);
}

static int copy_file_exact(const char *src, const char *dst) {
    uint8_t *buf = NULL;
    uint32_t sz = 0;
    int rc = ds_read_file(src, &buf, &sz);
    if (rc != SRDC_OK) return rc;
    rc = ds_write_file(dst, buf, sz);
    free(buf);
    return rc;
}

static int move_dir_contents(const char *src_dir, const char *dst_dir) {
    DIR *d = opendir(src_dir);
    if (!d) return SRDC_OK;
    struct dirent *de;
    int rc = SRDC_OK;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char sp[1024], dp[1024];
        ds_path_join(sp, sizeof(sp), src_dir, de->d_name);
        ds_path_join(dp, sizeof(dp), dst_dir, de->d_name);
        remove_tree_rec(dp);
        if (rename(sp, dp) != 0) {
            /* Cross-device fallback (unlikely inside same out_disc_dir) */
            if (is_dir_path(sp)) {
                rc = ds_mkdir_p(dp);
                if (rc == SRDC_OK) rc = move_dir_contents(sp, dp);
                remove_tree_rec(sp);
            } else {
                rc = copy_file_exact(sp, dp);
                remove(sp);
            }
            if (rc != SRDC_OK) break;
        }
    }
    closedir(d);
    return rc;
}

static int copy_routes_dir(const char *routes_dir, const char *out_disc_dir) {
    if (!routes_dir || !routes_dir[0]) return SRDC_OK;
    DIR *d = opendir(routes_dir);
    if (!d) return SRDC_ERR_IO;
    char vs_dir[1024];
    ds_path_join(vs_dir, sizeof(vs_dir), out_disc_dir, "vs");
    int rc = ds_mkdir_p(vs_dir);
    if (rc != SRDC_OK) { closedir(d); return rc; }

    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        size_t nl = strlen(de->d_name);
        if (nl < 5u || strcmp(de->d_name + nl - 4u, ".rte") != 0) continue;
        char sp[1024], dp[1024];
        ds_path_join(sp, sizeof(sp), routes_dir, de->d_name);
        ds_path_join(dp, sizeof(dp), vs_dir, de->d_name);
        rc = copy_file_exact(sp, dp);
        if (rc != SRDC_OK) break;
    }
    closedir(d);
    return rc;
}

/* ============================================================================
 * Weighted global progress mapper (0..1000 permille)
 * ============================================================================ */
typedef struct {
    SrdcProgressFn user_cb;
    void          *userdata;
    const char    *label;
    uint32_t       lo;
    uint32_t       hi;
} StageProg;

static int report_point(const StageProg *sp, uint32_t pm, const char *item) {
    if (!sp->user_cb) return 0;
    return sp->user_cb(sp->label, pm, 1000u, item, sp->userdata);
}

static int stage_sub_cb(const char *stage, uint32_t cur, uint32_t total,
                        const char *item, void *userdata) {
    const StageProg *sp = (const StageProg *)userdata;
    (void)stage;
    if (!sp->user_cb) return 0;
    uint32_t pm = sp->lo;
    if (total > 0u) {
        uint64_t frac = (uint64_t)(cur > total ? total : cur) * (uint64_t)(sp->hi - sp->lo) / (uint64_t)total;
        pm = sp->lo + (uint32_t)frac;
    }
    return sp->user_cb(sp->label, pm, 1000u, item, sp->userdata);
}

/* ============================================================================
 * Public entry point: srdc_import_rom
 * ============================================================================ */
int srdc_import_rom(const SrdcImportOptions *opts) {
    if (!opts || !opts->out_disc_dir || !opts->out_disc_dir[0])
        return SRDC_ERR_ARG;
    if (!opts->rom_source && (!opts->rom_path || !opts->rom_path[0]))
        return SRDC_ERR_ARG;

    const char *out_dir = opts->out_disc_dir;
    int rc = ds_mkdir_p(out_dir);
    if (rc != SRDC_OK) return rc;

    /* Remove any stale completion marker before starting */
    char marker_path[1024];
    ds_path_join(marker_path, sizeof(marker_path), out_dir, ".import_ok");
    remove(marker_path);

    /* Free space pre-flight check */
    rc = check_free_space(out_dir, SRDC_MIN_FREE_BYTES);
    if (rc != SRDC_OK) return rc;

    StageProg sp = { opts->progress, opts->userdata, "Validating ROM", 0, 30 };
    if (report_point(&sp, 0, "Opening .nds ROM")) return SRDC_ERR_CANCELLED;

    SrdcNdsRom *rom = NULL;
    if (opts->rom_source) {
        rc = srdc_nds_open(opts->rom_source, 0, &rom);
    } else {
        rc = srdc_nds_open_path(opts->rom_path, &rom);
    }
    if (rc != SRDC_OK) return rc;

    char sha1_hex[41] = "";
    rc = srdc_nds_validate_sonic_rush(rom, opts->verify_sha1 ? 1 : 0, sha1_hex,
                                      opts->progress ? stage_sub_cb : NULL, &sp);
    if (rc != SRDC_OK) goto cleanup;

    /* 1. Core tables: player, zonefx, demo (30..50) */
    sp.label = "Game tables"; sp.lo = 30; sp.hi = 50;
    if (report_point(&sp, 32, "player")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    if ((rc = srdc_convert_player(rom, out_dir)) != SRDC_OK) goto cleanup;
    if (report_point(&sp, 40, "zonefx")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    if ((rc = srdc_convert_zonefx(rom, out_dir)) != SRDC_OK) goto cleanup;
    if (report_point(&sp, 46, "demo")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    if ((rc = srdc_convert_demo(rom, out_dir)) != SRDC_OK) goto cleanup;

    /* 2. Stages (50..130) */
    sp.label = "Stages (26)"; sp.lo = 50; sp.hi = 130;
    rc = srdc_convert_stages(rom, out_dir, opts->progress ? stage_sub_cb : NULL, &sp);
    if (rc != SRDC_OK) goto cleanup;

    /* 3. 2D Sprites (130..260) — skip unused ARGB1555 for PAL4 sprites directly */
    sp.label = "2D Sprites"; sp.lo = 130; sp.hi = 260;
    rc = srdc_convert_sprites(rom, out_dir, 0, NULL, NULL,
                              opts->progress ? stage_sub_cb : NULL, &sp);
    if (rc != SRDC_OK) goto cleanup;

    /* 4. Objects, UI, Menus, Special, Cutscene, Boss (260..340) */
    sp.label = "Objects & UI"; sp.lo = 260; sp.hi = 340;
    if (report_point(&sp, 265, "objects")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    if ((rc = srdc_convert_objects(rom, out_dir)) != SRDC_OK) goto cleanup;
    if (report_point(&sp, 278, "ui")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    if ((rc = srdc_convert_ui(rom, out_dir)) != SRDC_OK) goto cleanup;
    if (report_point(&sp, 290, "menus")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    if ((rc = srdc_convert_menus(rom, out_dir)) != SRDC_OK) goto cleanup;
    if (report_point(&sp, 305, "special")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    if ((rc = srdc_convert_special(rom, out_dir)) != SRDC_OK) goto cleanup;
    if (report_point(&sp, 320, "cutscene")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    if ((rc = srdc_convert_cutscene(rom, out_dir)) != SRDC_OK) goto cleanup;
    if (report_point(&sp, 332, "boss")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    if ((rc = srdc_convert_boss(rom, out_dir)) != SRDC_OK) goto cleanup;

    /* Flatten sprites/bac/<sp> -> sprites/<sp> (includes act__mnu_opti_dc from menus) */
    {
        char spr_dir[1024], bac_dir[1024];
        ds_path_join(spr_dir, sizeof(spr_dir), out_dir, "sprites");
        ds_path_join(bac_dir, sizeof(bac_dir), spr_dir, "bac");
        rc = move_dir_contents(bac_dir, spr_dir);
        remove_tree_rec(bac_dir);
        if (rc != SRDC_OK) goto cleanup;
    }

    /* 5. 3D Models & Animations (340..400) */
    sp.label = "3D Models"; sp.lo = 340; sp.hi = 400;
    rc = srdc_convert_models(rom, out_dir, opts->progress ? stage_sub_cb : NULL, &sp);
    if (rc != SRDC_OK) goto cleanup;

    /* Copy the 6 player models from models/ -> player/ (matches assemble_disc.py) */
    {
        static const struct { const char *src; const char *dst; } kPlModels[6] = {
            { "mod__son__son.dcm",          "son.dcm"      },
            { "mod__blz__blz.dcm",          "blz.dcm"      },
            { "narc__player_lz7__son.dca",  "son.dca"      },
            { "narc__player_lz7__son.dcv",  "son.dcv"      },
            { "mod__son__son_ball.dcm",     "son_ball.dcm" },
            { "mod__blz__blz_spin.dcm",     "blz_spin.dcm" }
        };
        char mdir[1024], pdir[1024];
        ds_path_join(mdir, sizeof(mdir), out_dir, "models");
        ds_path_join(pdir, sizeof(pdir), out_dir, "player");
        for (int i = 0; i < 6; i++) {
            char spath[1024], dpath[1024];
            ds_path_join(spath, sizeof(spath), mdir, kPlModels[i].src);
            ds_path_join(dpath, sizeof(dpath), pdir, kPlModels[i].dst);
            if ((rc = copy_file_exact(spath, dpath)) != SRDC_OK) goto cleanup;
        }
    }

    /* Remove helper list file not needed inside data.pak */
    {
        char obj_spr_txt[1024];
        ds_path_join(obj_spr_txt, sizeof(obj_spr_txt), out_dir, "objects/sprites.txt");
        remove(obj_spr_txt);
    }

    /* 6. Pack 26 per-stage preload packs: objects/stage00.pak .. stage25.pak (400..430) */
    sp.label = "Stage packs"; sp.lo = 400; sp.hi = 430;
    if (report_point(&sp, 405, "stage00..25.pak")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    {
        char preload_tmp[1024], stages_dir[1024], objects_dir[1024];
        ds_path_join(preload_tmp, sizeof(preload_tmp), out_dir, ".preload.tmp");
        ds_path_join(stages_dir,  sizeof(stages_dir),  out_dir, "stages");
        ds_path_join(objects_dir, sizeof(objects_dir), out_dir, "objects");

        DsBuf pb = {0};
        for (int i = 0; i < 26; i++)
            ds_buf_append(&pb, kStagePreloadLines[i], (uint32_t)strlen(kStagePreloadLines[i]));
        rc = ds_write_file(preload_tmp, pb.data, pb.len);
        ds_buf_free(&pb);
        if (rc == SRDC_OK) {
            uint32_t npacks = 0;
            rc = srdc_pak_pack_stages(out_dir, preload_tmp, stages_dir, objects_dir, &npacks,
                                      opts->progress ? stage_sub_cb : NULL, &sp);
        }
        remove(preload_tmp);
        if (rc != SRDC_OK) goto cleanup;
    }

    /* 7. Audio: 47 sound .srb banks + 130 music files (430..920) */
    sp.label = "Audio & Music"; sp.lo = 430; sp.hi = 920;
    rc = srdc_convert_audio(rom, out_dir, opts->progress ? stage_sub_cb : NULL, &sp);
    if (rc != SRDC_OK) goto cleanup;

    /* Done reading from the ROM — close handle before packing data.pak */
    srdc_nds_close(rom);
    rom = NULL;

    /* 8. Pack data.pak and drop all packed/temporary files immediately (920..985) */
    sp.label = "Packing data.pak"; sp.lo = 920; sp.hi = 985;
    if (report_point(&sp, 922, "data.pak")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
    {
        static const char *const kPakDirs[8] = {
            "sprites", "objects", "ui/res", "special/sprites",
            "boss/extra/sprites", "models", "sound", "cutscene"
        };
        char pak_path[1024];
        ds_path_join(pak_path, sizeof(pak_path), out_dir, "data.pak");
        SrdcPakStats st;
        rc = srdc_pak_pack_dirs(out_dir, pak_path, kPakDirs, 8u,
                                SRDC_PAK_SKIP_ARGB_WITH_PT4 | SRDC_PAK_DROP_PACKED,
                                ".csp", &st,
                                opts->progress ? stage_sub_cb : NULL, &sp);
        if (rc != SRDC_OK) goto cleanup;
    }

    /* 9. Copy 28 Battle Play .rte routes if provided (985..995) */
    sp.label = "Battle Play routes"; sp.lo = 985; sp.hi = 995;
    if (opts->routes_dir && opts->routes_dir[0]) {
        if (report_point(&sp, 988, "vs/*.rte")) { rc = SRDC_ERR_CANCELLED; goto cleanup; }
        rc = copy_routes_dir(opts->routes_dir, out_dir);
        if (rc != SRDC_OK) goto cleanup;
    }

    /* 10. Write completion marker .import_ok (995..1000) */
    sp.label = "Finalizing"; sp.lo = 995; sp.hi = 1000;
    {
        char marker[256];
        int n = snprintf(marker, sizeof(marker),
                         "version=%d\ngame_code=%s\nrom_version=%d\nsha1=%s\n",
                         SRDC_IMPORT_FORMAT_VERSION,
                         SRDC_EXPECTED_GAME_CODE,
                         SRDC_EXPECTED_ROM_VERSION,
                         sha1_hex[0] ? sha1_hex : SRDC_EXPECTED_SHA1_HEX);
        rc = ds_write_file(marker_path, marker, (size_t)n);
        if (rc != SRDC_OK) goto cleanup;
    }
    report_point(&sp, 1000, "Done");

cleanup:
    if (rom) srdc_nds_close(rom);
    return rc;
}
